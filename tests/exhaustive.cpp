// The parts of DOWOD.md that can be counted: not some cases, but every one up to a size. The kernel's own way
// to take arguments apart (next_arg in lib/cmdline.c) is repeated here, to see them as it does.
#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "check.hpp"
#include "memory_store.hpp"
#include "menu.hpp"
#include "rollback.hpp"
#include "scratch.hpp"
#include "settings.hpp"
#include "text.hpp"

namespace {

using boot::Action;
using boot::Key;
using samples::filesystem;
using samples::MemoryStore;
using samples::Scratch;
using samples::State;
using samples::subvolume;
using samples::uuid;
using test::check;

// Counts one check for many cases, and shows the first that is wrong.
class Every {
public:
    explicit Every(std::string what) : what_(std::move(what)) {}
    void one(bool is_right, const std::string& which) {
        ++cases_;
        if (!is_right && wrong_++ == 0) {
            first_ = which;
        }
    }
    void end(int fewest) const {
        check(wrong_ == 0, what_ + ": " + std::to_string(wrong_) + " of " + std::to_string(cases_) +
                               " are wrong, the first is " + first_);
        check(cases_ >= fewest, what_ + ": only " + std::to_string(cases_) + " cases");
    }

private:
    std::string what_;
    std::string first_;
    int cases_ = 0;
    int wrong_ = 0;
};

// Calls `use` with every row of up to `longest` numbers below `count`.
template <typename Use>
void for_every_row(std::size_t count, std::size_t longest, Use use) {
    std::vector<std::size_t> row;
    use(row);
    while (true) {
        if (row.size() < longest) {
            row.push_back(0);
        } else {
            while (!row.empty() && row.back() + 1 == count) {
                row.pop_back();
            }
            if (row.empty()) {
                return;
            }
            ++row.back();
        }
        use(row);
    }
}

// As in the kernel: these are blanks to it, the last one too.
bool is_blank(char c) {
    return std::string_view(" \t\n\v\f\r\xa0").contains(c);
}

struct Argument {
    std::string name;
    std::string value;
};

std::vector<Argument> as_the_kernel_does(std::string_view line) {
    std::vector<Argument> arguments;
    std::size_t at = 0;
    while (at < line.size()) {
        if (is_blank(line[at])) {
            ++at;
            continue;
        }
        bool is_quoted = line[at] == '"';
        const bool begins_quoted = is_quoted;
        at += is_quoted ? 1 : 0;
        std::string word;
        while (at < line.size() && (is_quoted || !is_blank(line[at]))) {
            is_quoted = line[at] == '"' ? !is_quoted : is_quoted;
            word += line[at++];
        }
        const std::size_t equals = word.find('=', 1);
        Argument one{.name = word.substr(0, equals), .value = {}};
        if (equals != std::string::npos) {
            one.value = word.substr(equals + 1);
        }
        std::string& last = equals == std::string::npos ? one.name : one.value;
        const bool value_quoted = one.value.starts_with('"');
        one.value.erase(0, value_quoted ? 1 : 0);
        if ((begins_quoted || value_quoted) && last.ends_with('"')) {
            last.pop_back();
        }
        arguments.push_back(std::move(one));
    }
    return arguments;
}

// Does the kernel take the root that is wanted, and no other?
bool names_root(const std::string& line, const boot::Subvolume& root) {
    std::map<std::string, std::vector<std::string>> values;
    for (const Argument& argument : as_the_kernel_does(line)) {
        values[argument.name].push_back(argument.value);
    }
    if (values["root"] != std::vector<std::string>{"UUID=" + uuid} ||
        values["rootfstype"] != std::vector<std::string>{"btrfs"} || values["rootflags"].size() != 1 ||
        values["rootflags"].front().contains('"') || values["ro"].size() + values["rw"].size() != 1) {
        return false;
    }
    std::vector<std::string> wanted;
    for (const std::string_view flag : boot::split(values["rootflags"].front(), ',')) {
        if (flag.starts_with("subvol")) {
            wanted.emplace_back(flag);
        }
    }
    return wanted.size() == 1 &&
           (wanted[0] == "subvol=/" + root.path || wanted[0] == "subvolid=" + std::to_string(root.id));
}

void test_arguments() {
    const std::array<std::string, 15> pieces = {"quiet",
                                                "ro",
                                                "rw",
                                                "root=/x",
                                                "\"root=/x\"",
                                                "rootflags=subvol=@x,noatime",
                                                "\"ro\"",
                                                "a=\"b c\"",
                                                "\"rootflags=subvolid=5\"",
                                                "root=\"/x\"",
                                                "\"rw\"",
                                                "rootfstype=ext4",
                                                "initrd=/x",
                                                "\"rootfstype=ext4\"",
                                                "rootflags=\"noatime,subvol=@x\""};
    Every every("the kernel gets the chosen root, whatever the system asks for");
    const boot::Subvolume root = subvolume(300, "@gentoo");
    for_every_row(pieces.size(), 4, [&](const std::vector<std::size_t>& row) {
        std::string given;
        for (const std::size_t i : row) {
            given += pieces.at(i) + " ";
        }
        every.one(names_root(boot::arguments_for_root(given, uuid, root), root), given);
    });
    every.end(40000);
    Every names("whatever the subvolume is called");
    for (int first = 1; first < 256; ++first) {
        for (int second = 1; second < 256; ++second) {
            const std::string path = {'@', static_cast<char>(first), static_cast<char>(second), 'x'};
            const boot::Subvolume odd = subvolume(300, path);
            names.one(names_root(boot::arguments_for_root("quiet", uuid, odd), odd),
                      std::to_string(first) + " " + std::to_string(second));
        }
    }
    names.end(65025);
}

boot::System system_named(const std::string& path) {
    boot::System system;
    system.filesystem_uuid = uuid;
    system.subvolume.path = path;
    system.name = path;
    system.kernels = {{.release = "2",
                       .image = "a",
                       .initramfs = {"i"},
                       .has_modules = true,
                       .is_backup = false,
                       .loses_firmware = false},
                      {.release = "1",
                       .image = "b",
                       .initramfs = {"j"},
                       .has_modules = true,
                       .is_backup = false,
                       .loses_firmware = false}};
    return system;
}

// Presses these keys as the program does, which puts a question for what is asked about first.
struct Pressed {
    Action action = Action::None;
    bool answered = false;  // there was a question before the last key
    bool counts = false;
    bool is_chosen = false;  // something that can be started
    bool is_first_system = false;
};
Pressed press_all(const std::vector<boot::Installation>& systems, const std::vector<boot::KeyPress>& keys) {
    boot::Menu menu;
    menu.set_installations(systems);
    menu.set_hibernated(true);
    menu.set_locked(1);
    menu.set_countdown(5);
    Pressed result;
    for (const boot::KeyPress& key : keys) {
        result.answered = menu.question().has_value();
        result.action = menu.press(key);
        if (result.action == Action::GoBack || result.action == Action::Copy ||
            result.action == Action::Shell) {
            menu.ask({.text = "?", .yes = Action::Confirmed, .only_look = Action::ConfirmedOnlyLook});
        }
    }
    result.counts = menu.countdown().has_value();
    result.is_chosen = menu.chosen_kernel() != nullptr;
    result.is_first_system = menu.chosen_system() == &menu.installations().front().current;
    return result;
}

void test_menu() {
    std::vector<boot::KeyPress> all = {{.key = Key::Enter}, {.key = Key::Right},  {.key = Key::Left},
                                       {.key = Key::Down},  {.key = Key::Escape}, {.key = Key::Tab}};
    for (const char letter : std::string("yrnbcsdkeo")) {
        all.push_back({.key = Key::Text, .letter = letter});
    }
    const boot::Installation one{.current = system_named("@a"),
                                 .snapshots = {system_named("@s"), system_named("@t")}};
    const boot::Installation two{.current = system_named("@b"), .snapshots = {}};
    for (const std::vector<boot::Installation>& systems : {std::vector{one}, std::vector{one, two}}) {
        Every every("no key does what was not asked for, with " + std::to_string(systems.size()));
        for_every_row(all.size(), 4, [&](const std::vector<std::size_t>& row) {
            std::vector<boot::KeyPress> keys;
            std::string text;
            for (const std::size_t i : row) {
                keys.push_back(all.at(i));
                text += std::to_string(i) + " ";
            }
            const Pressed end = press_all(systems, keys);
            const bool says_yes = !row.empty() && end.answered && keys.back().letter == 'y';
            const bool says_look = !row.empty() && end.answered && keys.back().letter == 'r';
            const bool wakes = systems.size() == 1 && end.is_first_system;
            const bool right = (end.action != Action::Confirmed || says_yes) &&
                               (end.action != Action::ConfirmedOnlyLook || says_look) &&
                               (end.action != Action::Start || (end.is_chosen && (says_yes || wakes))) &&
                               end.counts == row.empty();
            every.one(right, text);
        });
        every.end(60000);
    }
}

// Everything the description of a snapshot can say about up to three parts.
void test_going_back() {
    const Scratch scratch;
    const std::vector<std::string> names = {"root", "usr", "etc"};
    const std::vector<std::string> places = {"@gentoo",
                                             "@usr",
                                             "@etc",
                                             ".alm-snapshots/3/root",
                                             ".alm-snapshots/3/usr",
                                             "@gentoo/.snapshots",
                                             ".alm-snapshots"};
    for (const std::string& path : {std::string("@gentoo"), std::string(".alm-snapshots/3/root")}) {
        scratch.add_system(path, "Gentoo", "6.18.2");
    }
    scratch.write(".alm-snapshots/3/usr/x", "x");
    scratch.write(".alm-snapshots/3/etc/x", "x");
    const boot::Filesystem disk =
        filesystem(scratch, {subvolume(256, "@gentoo", "g"), subvolume(257, "@usr", "u"),
                             subvolume(255, ".alm-snapshots", "z"), subvolume(258, "@etc", "e"),
                             subvolume(259, "@gentoo/.snapshots", "i"),
                             subvolume(260, ".alm-snapshots/3/root", "r", "g", true, 10),
                             subvolume(261, ".alm-snapshots/3/usr", "v", "u", true, 10),
                             subvolume(262, ".alm-snapshots/3/etc", "w", "e", true, 10)});
    const std::vector<boot::Installation> systems = boot::find_installations(disk);
    State before{.subvolumes = {}, .directories = {".alm-snapshots"}, .files = {}, .standard = "@gentoo"};
    for (const boot::Subvolume& one : disk.subvolumes) {
        before.subvolumes[one.path] = one.path;
    }
    Every every("going back is right or refused");
    int accepted = 0;
    for_every_row(names.size() * places.size(), 3, [&](const std::vector<std::size_t>& row) {
        std::string info;
        for (const std::size_t i : row) {
            info += "part " + names.at(i / places.size()) + " " + places.at(i % places.size()) + "\n";
        }
        scratch.write(".alm-snapshots/3/info", info);
        const auto plan =
            boot::plan_going_back(disk, systems.front().current, systems.front().snapshots.front(), 1);
        if (!plan) {
            every.one(true, info);
            return;
        }
        ++accepted;
        MemoryStore store(before);
        const auto done = boot::go_back(store, *plan);
        const std::map<std::string, std::string>& after = store.state().subvolumes;
        const auto holds = [&](const std::string& path, const std::string& content) {
            const auto found = after.find(path);
            return found != after.end() && found->second == content;
        };
        const bool is_right = std::ranges::all_of(plan->parts, [&](const auto& part) {
            return holds(part.place, "copy of " + part.source) && holds(part.kept, part.place) &&
                   holds(part.source, part.source);
        });
        every.one(done.has_value() && is_right && holds("@gentoo", "copy of .alm-snapshots/3/root"), info);
    });
    every.end(9000);
    check(accepted > 0, "some are possible");
}

// A subvolume inside the system is not in its snapshots. Everything that has to be of one age must not be
// one.
void test_inner_directories() {
    const std::map<std::string, bool> directories = {{"usr", false},
                                                     {"etc", false},
                                                     {"opt", false},
                                                     {"var", false},
                                                     {"var/lib", false},
                                                     {"var/lib/pacman", false},
                                                     {"var/lib/pacman/local", false},
                                                     {"var/db/pkg", false},
                                                     {"var/log", true},
                                                     {"home", true},
                                                     {"srv", true},
                                                     {".snapshots", true},
                                                     {"usr/local", true},
                                                     {"var/lib/pacman/sync", true}};
    for (const auto& [directory, is_possible] : directories) {
        const Scratch scratch;
        for (const std::string& path : {std::string("@arch"), std::string("@old")}) {
            scratch.add_system(path, "Arch", "6.18.2");
        }
        scratch.write("@arch/" + directory + "/x", "x");
        const boot::Filesystem disk =
            filesystem(scratch, {subvolume(256, "@arch", "g"), subvolume(257, "@arch/" + directory, "i"),
                                 subvolume(258, "@old", "o", "g", true, 10)});
        const std::vector<boot::Installation> systems = boot::find_installations(disk);
        const boot::System& old = systems.front().snapshots.front();
        check(boot::plan_going_back(disk, systems.front().current, old, 1).has_value() == is_possible,
              "going back with /" + directory + " as a subvolume inside");
        check(boot::plan_copy(disk, old, "@arch").has_value() == is_possible,
              "a copy with /" + directory + " as a subvolume inside");
    }
}

}  // namespace

int main() {
    test_arguments();
    test_menu();
    test_going_back();
    test_inner_directories();
    return test::summary();
}
