#include "init.hpp"

#include <sched.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <thread>
#include <utility>

#include "actions.hpp"
#include "console.hpp"
#include "guard.hpp"
#include "handover.hpp"
#include "jump.hpp"
#include "memory.hpp"
#include "survey.hpp"
#include "vault.hpp"

namespace boot {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

void mount_kernel_directories() {
    struct Entry {
        const char* type;
        const char* target;
    };
    constexpr std::array<Entry, 5> entries = {{{.type = "devtmpfs", .target = "/dev"},
                                               {.type = "proc", .target = "/proc"},
                                               {.type = "sysfs", .target = "/sys"},
                                               {.type = "tmpfs", .target = "/run"},
                                               {.type = "efivarfs", .target = "/sys/firmware/efi/efivars"}}};
    for (const Entry& entry : entries) {
        // What is missing shows itself: no disks, or on a computer without UEFI no memory for choices.
        static_cast<void>(::mount(entry.type, entry.target, entry.type, MS_NOSUID | MS_NOEXEC, nullptr));
    }
}

// The file system of what is to start by itself; empty when nothing is.
std::string wanted_filesystem(const FirmwareMemory& memory) {
    const std::optional<Choice> once = memory.get_once();
    const std::optional<Choice> choice = once ? once : memory.get_default();
    return choice ? choice->system.substr(0, choice->system.find(':')) : std::string();
}

// How many looks in a row have to see the same disks? Few when the file system is there; any will do when
// none is wanted. More when it can only be in what is locked. Nothing: it is not there.
std::optional<int> looks_needed(const std::vector<Device>& devices, const std::string& wanted) {
    constexpr int few = 3;
    constexpr int more = 20;
    const auto is_wanted = [&](const Content& content) {
        return content.kind == ContentKind::Btrfs && (wanted.empty() || content.uuid == wanted);
    };
    if (std::ranges::any_of(devices, is_wanted, &Device::content)) {
        return few;
    }
    const bool is_locked = std::ranges::any_of(devices, [](const Device& device) {
        return device.content.kind == ContentKind::Luks && !device.is_in_use;
    });
    return is_locked && !wanted.empty() ? std::optional(more) : std::nullopt;
}

// Disks appear one after another while the kernel already runs, those on USB after seconds. Waits until
// there is what is wanted, and nothing new came for a moment.
std::vector<Device> wait_for_devices(const std::string& wanted) {
    constexpr int usual_rounds = 50;
    const int most_rounds = wanted.empty() ? usual_rounds : 2 * usual_rounds;
    std::vector<Device> devices;
    int quiet = 0;
    bool is_ready = false;
    for (int round = 0; round < most_rounds && !is_ready; ++round) {
        std::vector<Device> now = find_devices();
        quiet = now == devices ? quiet + 1 : 0;
        devices = std::move(now);
        const std::optional<int> needed = looks_needed(devices, wanted);
        is_ready = needed && quiet >= *needed;
        std::this_thread::sleep_for(50ms);
    }
    return devices;
}

// From the start of the menu to the jump. A look at the disks is only a part of it.
struct Session {
    FirmwareMemory memory{"/sys/firmware/efi/efivars"};
    Vault vault;
    // Until the human did anything else than to give a password.
    bool may_start_by_itself = true;
    bool may_ask_password = true;
    bool looks_at_disks = true;
};

// Is what is to start by itself still locked, or everything? Otherwise a password can wait until it is
// wanted. And whoever has opened another disk than that one has seen the question already.
bool needs_password(const Session& session, const Survey& survey) {
    const std::optional<Choice> once = session.memory.get_once();
    const std::optional<Choice> choice = once ? once : session.memory.get_default();
    const bool is_missing = choice && session.vault.disks().empty()
                                ? find_by_id(survey.installations, choice->system) == nullptr
                                : survey.installations.empty();
    return is_missing && !survey.locked.empty();
}

// With one system it is that one that sleeps: never a snapshot of it. With several nobody knows which.
std::optional<Choice> choice_to_wake(const FirmwareMemory& memory, const Survey& survey) {
    if (survey.installations.size() != 1) {
        return std::nullopt;
    }
    const Choice wake{.system = survey.installations.front().current.id(), .release = {}};
    const std::optional<Choice> standard = memory.get_default();
    return standard && standard->system == wake.system ? *standard : wake;
}

// What starts when nobody presses a key; nothing: a human has to say.
std::optional<Choice> automatic_choice(const FirmwareMemory& memory, const Survey& survey) {
    if (survey.hibernated) {
        return choice_to_wake(memory, survey);
    }
    if (const std::optional<Choice> once = memory.take_once()) {
        return once;
    }
    if (const std::optional<Choice> standard = memory.get_default()) {
        return standard;
    }
    if (survey.installations.size() == 1) {
        return Choice{.system = survey.installations.front().current.id(), .release = {}};
    }
    return std::nullopt;
}

void fill_menu(Menu& menu, const Survey& survey, const FirmwareMemory& memory) {
    menu.set_installations(survey.installations);
    menu.set_notes(survey.notes);
    menu.set_hibernated(survey.hibernated);
    menu.set_default(memory.get_default());
    menu.set_locked(survey.locked.size());
}

// Shows the menu. Only what is pressed after a question was there to be read can answer it.
void show_question(Console& console, const Menu& menu) {
    console.show(menu);
    if (menu.question()) {
        console.forget_keys();
    }
}

// Shows the menu until something has to be done.
Action ask(Console& console, Menu& menu, std::optional<int> wait_seconds) {
    // Never without a moment for a key, or a default that does not start could not be stopped.
    constexpr Clock::duration shortest = 700ms;
    const Clock::time_point end =
        Clock::now() + std::max<Clock::duration>(std::chrono::seconds(wait_seconds.value_or(0)), shortest);
    menu.set_countdown(wait_seconds);
    show_question(console, menu);
    while (true) {  // for as long as the human needs
        const auto left = std::max(end - Clock::now(), Clock::duration::zero());
        const bool counts = menu.countdown().has_value();
        const auto pause =
            counts ? std::min(std::chrono::ceil<std::chrono::milliseconds>(left), 250ms) : 1000ms;
        const std::vector<KeyPress> keys = console.read_keys(pause);
        if (keys.empty() && counts && Clock::now() >= end) {
            return Action::Start;
        }
        const std::optional<int> shown = menu.countdown();
        if (keys.empty() && counts) {
            menu.set_countdown(static_cast<int>(std::chrono::ceil<std::chrono::seconds>(left).count()));
        }
        for (const KeyPress& key : keys) {
            const Action action = menu.press(key);
            if (action != Action::None) {
                return action;
            }
            if (menu.question()) {
                break;  // a key that came together with the one before is no answer
            }
        }
        if (!keys.empty() || shown != menu.countdown()) {
            show_question(console, menu);
        }
    }
}

// Comes back only when it failed, and then the file systems may be gone already.
Status start_chosen(Console& console, const Menu& menu, Survey& survey, Vault& vault) {
    const System* const system = menu.chosen_system();
    const Kernel* const kernel = menu.chosen_kernel();
    const Filesystem* const filesystem = system == nullptr ? nullptr : filesystem_of(survey, *system);
    if (kernel == nullptr || filesystem == nullptr) {
        return std::unexpected("This one cannot be started.");
    }
    console.show(menu, "Starting " + system->name + ", Linux " + kernel->release + " ...");
    {
        const Result<Tree> boot = open_boot(*filesystem, *system);
        const Result<Tree> root = open_root(*filesystem, *system);
        if (!boot || !root) {
            return std::unexpected(boot ? root.error() : boot.error());
        }
        const Secret passwords = make_handover(vault, filesystem->luks_disks, *root, menu.arguments());
        const Status loaded = load_kernel(*boot, *kernel, menu.arguments(), passwords);
        if (!loaded) {
            return loaded;
        }
    }
    release(survey);
    const Status closed = vault.close_all();
    console.leave_as_it_is();
    const Status jumped = jump();
    return closed ? jumped : closed;
}

void set_default(Menu& menu, const FirmwareMemory& memory) {
    const System* const system = menu.chosen_system();
    const Kernel* const kernel = menu.chosen_kernel();
    if (system == nullptr || kernel == nullptr) {
        return;
    }
    // The newest kernel stays the newest one after an update; another one is meant by its name.
    const bool is_newest = kernel == system->find_kernel("");
    const Choice choice{.system = system->id(), .release = is_newest ? "" : kernel->release};
    const Status saved = memory.set_default(choice);
    menu.set_default(memory.get_default());
    menu.set_message(saved ? "This one starts by itself from now on." : "Not remembered: " + saved.error());
}

// The question, or why there is none.
std::optional<Proposal> ask_about(Action action, Menu& menu, const Survey& survey) {
    Result<Proposal> proposal = propose(action, menu, survey);
    if (!proposal) {
        menu.set_message(proposal.error());
        return std::nullopt;
    }
    menu.ask(proposal->question);
    return std::move(*proposal);
}

// Restart and SwitchOff do not come back.
std::string finish(Action action, Console& console, const Menu& menu, Survey& survey, Vault& vault) {
    if (action == Action::Restart || action == Action::SwitchOff) {
        release(survey);
        const Status closed = vault.close_all();  // their keys go
        if (!closed) {
            console.show(menu, "An encrypted disk could not be closed: " + closed.error());
        }
        console.restore();
        static_cast<void>(::reboot(action == Action::Restart ? RB_AUTOBOOT : RB_POWER_OFF));
    }
    const Status started = action == Action::Start ? start_chosen(console, menu, survey, vault) : Status{};
    release(survey);
    return started ? std::string() : "It did not start: " + started.error();
}

// True: something is open that was locked before, so the disks have to be looked at again.
bool unlock(Console& console, Menu& menu, const Survey& survey, Vault& vault) {
    const Secret password = menu.take_password();
    console.show(menu, "Opening ...");
    const Vault::Attempt attempt = vault.open(survey.locked, password);
    if (attempt.opened > 0) {
        return true;
    }
    menu.set_message(attempt.problem.empty() ? "This password opens nothing." : attempt.problem + ".");
    menu.ask_password();
    return false;
}

// Begins with a password, with counting down, or waits. Gives how long to count.
std::optional<int> begin(Menu& menu, const Session& session, const Survey& survey) {
    if (session.may_ask_password && needs_password(session, survey)) {
        menu.ask_password();
        return std::nullopt;
    }
    if (!session.may_start_by_itself) {
        return std::nullopt;
    }
    const std::optional<Choice> choice = automatic_choice(session.memory, survey);
    if (choice && menu.choose(*choice)) {
        return session.memory.wait_seconds();
    }
    if (choice) {
        menu.set_message("What should start by itself is not here.");
    }
    return std::nullopt;
}

Survey look_at_disks(const FirmwareMemory& memory) {
    Survey survey = take_survey(wait_for_devices(wanted_filesystem(memory)), LogReplay::Forbidden);
    if (!survey.hibernated && memory.knows_of_hibernation()) {
        survey.hibernated = true;
        survey.notes.emplace_back("A system is hibernated, says systemd.");
    }
    return survey;
}

// One look at the disks, and the menu with it. Comes back when it should look again; the text says why.
std::string run_menu(Session& session, const std::string& message) {
    const bool looks = std::exchange(session.looks_at_disks, true);  // later a human has asked for it
    Survey survey = looks ? look_at_disks(session.memory) : Survey();
    Console console = Console::open();
    Menu menu;
    fill_menu(menu, survey, session.memory);
    menu.set_looked(looks);
    menu.set_message(message);
    std::optional<int> wait_seconds = begin(menu, session, survey);
    std::optional<Proposal> proposal;
    while (true) {  // until the human wants something that ends it
        const Action action = ask(console, menu, std::exchange(wait_seconds, std::nullopt));
        if (action == Action::Unlock) {
            if (!unlock(console, menu, survey, session.vault)) {
                continue;
            }
            release(survey);
            return {};
        }
        session.may_start_by_itself = false;
        session.may_ask_password = false;
        if (action == Action::SetDefault) {
            set_default(menu, session.memory);
            continue;
        }
        if (action == Action::GoBack || action == Action::Copy || action == Action::Shell) {
            proposal = ask_about(action, menu, survey);
            continue;
        }
        const bool only_look = action == Action::ConfirmedOnlyLook;
        if (proposal && (only_look || action == Action::Confirmed)) {
            release(survey);
            console.restore();
            return carry_out(*proposal, only_look ? Access::ReadOnly : Access::Writing, console.last_used());
        }
        return finish(action, console, menu, survey, session.vault);
    }
}

// With mounts of its own: when this process ends, Linux unmounts them all.
bool enter_own_mounts() {
    if (::unshare(CLONE_NEWNS) != 0 || ::mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr) != 0) {
        return false;
    }
    mount_kernel_directories();
    return true;
}

}  // namespace

void run_menus(int ended) {
    if (!enter_own_mounts()) {
        return;
    }
    limit_memory();
    Session session;
    std::string message;
    if (ended > 0) {
        session.may_start_by_itself = false;
        message = "The menu had ended by a mistake, and began anew.";
        if (ended >= 2) {  // perhaps it is something on a disk that breaks it each time
            session.looks_at_disks = false;
            message =
                "The menu had ended by a mistake more than once, so it did not look at the disks. u looks.";
        }
        if (const Status closed = Vault::close_forgotten(); !closed) {
            message += " An encrypted disk is still open: " + closed.error();
        }
    }
    while (true) {  // it ends with a jump, a restart or an error
        message = run_menu(session, message);
    }
}

void run_as_init() {
    keep_running(run_menus);
}

}  // namespace boot
