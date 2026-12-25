#include "commands.hpp"

#include <sched.h>
#include <sys/mount.h>

#include <algorithm>
#include <cstdio>
#include <print>

#include "choice.hpp"
#include "survey.hpp"
#include "text.hpp"

namespace boot {
namespace {

constexpr const char* usage =
    "dybbuk list                      systems, snapshots and kernels that the menu would show\n"
    "dybbuk default SYSTEM [KERNEL]   starts by itself; without KERNEL always the newest\n"
    "dybbuk once SYSTEM [KERNEL]      starts at the next start only\n"
    "dybbuk forget default|once       takes that back\n"
    "dybbuk wait SECONDS              how long the menu waits before it starts something\n"
    "SYSTEM is the name of its subvolume, like @gentoo, or UUID:SUBVOLUME.\n";

int report(const Status& status) {
    if (!status) {
        std::println(stderr, "dybbuk: {}", status.error());
        return 1;
    }
    return 0;
}

// Our mounts are seen by nobody else, and gone when the program ends.
Status hide_mounts() {
    if (::unshare(CLONE_NEWNS) != 0 || ::mount("none", "/", nullptr, MS_REC | MS_PRIVATE, nullptr) != 0) {
        return system_error("this needs root");
    }
    return {};
}

void print_kernels(const System& system, const std::string& indent) {
    for (const Kernel& kernel : system.kernels) {
        std::println("{}    kernel {}{}{}", indent, kernel.release,
                     kernel.is_backup ? "  (the one before)" : "",
                     kernel.has_modules ? "" : "  (no modules)");
        std::println(
            "{}        {}", indent,
            kernel.initramfs.empty() ? "no initramfs in its /boot" : harmless(join(kernel.initramfs, " ")));
        if (kernel.loses_firmware) {
            std::println("{}        built without CONFIG_KEXEC_FILE: this command will not work in it",
                         indent);
        }
    }
}

void print_system(const System& system, const std::string& indent, const FirmwareMemory& memory) {
    const std::string id = system.id();
    const std::string& path = system.subvolume.path;
    const std::optional<Choice> standard = memory.get_default();
    const std::optional<Choice> once = memory.get_once();
    std::println("{}{}{}{}", indent, system.subvolume.path.empty() ? "(top)" : harmless(path, path.size()),
                 standard && standard->system == id ? "  (default)" : "",
                 once && once->system == id ? "  (once)" : "");
    std::println("{}    {}  {}", indent, system.name, system.about.empty() ? system.host : system.about);
    if (!system.problem.empty()) {
        std::println("{}    cannot be started: {}", indent, system.problem);
    }
}

int list(const Survey& survey, const FirmwareMemory& memory) {
    for (const auto& [system, snapshots] : survey.installations) {
        print_system(system, "", memory);
        if (system.problem.empty()) {
            std::println("    arguments {}", harmless(system.arguments, system.arguments.size()));
        }
        print_kernels(system, "");
        for (const System& snapshot : snapshots) {
            print_system(snapshot, "    ", memory);
            if (!std::ranges::equal(snapshot.kernels, system.kernels, {}, &Kernel::release,
                                    &Kernel::release)) {
                print_kernels(snapshot, "    ");
            }
        }
    }
    for (const std::string& note : survey.notes) {
        std::println("! {}", note);
    }
    return 0;
}

// By its whole id, or by its subvolume when only one has that name.
Result<const System*> find_named(const std::vector<Installation>& installations, const std::string& name) {
    if (const System* const exact = find_by_id(installations, name)) {
        return exact;
    }
    std::vector<const System*> found;
    for (const auto& [system, snapshots] : installations) {
        if (system.subvolume.path == name) {
            found.push_back(&system);
        }
        for (const System& snapshot : snapshots) {
            if (snapshot.subvolume.path == name) {
                found.push_back(&snapshot);
            }
        }
    }
    if (found.size() != 1) {
        return std::unexpected(found.empty() ? "there is no system " + name
                                             : name + " is there more than once");
    }
    return found.front();
}

Result<Choice> make_choice(const Survey& survey, const std::string& name, const std::string& release) {
    const Result<const System*> system = find_named(survey.installations, name);
    if (!system) {
        return std::unexpected(system.error());
    }
    if (!(*system)->problem.empty()) {
        return std::unexpected(name + ": " + (*system)->problem);
    }
    if ((*system)->find_kernel(release) == nullptr) {
        return std::unexpected(name + " has no kernel " +
                               (release.empty() ? "that can start by itself" : release));
    }
    return Choice{.system = (*system)->id(), .release = release};
}

int run_with_survey(const std::vector<std::string>& arguments, const FirmwareMemory& memory) {
    if (const Status hidden = hide_mounts(); !hidden) {
        return report(hidden);
    }
    const Survey survey = take_survey(find_devices(), LogReplay::Pointless);
    if (arguments[0] == "list") {
        return list(survey, memory);
    }
    const Result<Choice> choice = make_choice(survey, arguments[1], arguments.size() > 2 ? arguments[2] : "");
    if (!choice) {
        return report(std::unexpected(choice.error()));
    }
    return report(arguments[0] == "once" ? memory.set_once(*choice) : memory.set_default(*choice));
}

}  // namespace

int run_command(const std::vector<std::string>& arguments) {
    const FirmwareMemory memory("/sys/firmware/efi/efivars");
    const std::string command = arguments.empty() ? "" : arguments[0];
    const std::size_t count = arguments.size();
    const bool sets_choice = (command == "default" || command == "once") && (count == 2 || count == 3);
    if ((command == "list" && count == 1) || sets_choice) {
        return run_with_survey(arguments, memory);
    }
    if (command == "forget" && count == 2 && (arguments[1] == "once" || arguments[1] == "default")) {
        return report(arguments[1] == "once" ? memory.forget_once() : memory.forget_default());
    }
    if (command == "wait" && count == 2) {
        const auto seconds = to_number(arguments[1]);
        constexpr std::uint64_t too_long = 100000;  // the memory itself knows the real limit
        return report(
            memory.set_wait_seconds(static_cast<int>(std::min(seconds.value_or(too_long), too_long))));
    }
    std::print("{}", usage);
    return command == "help" || command == "--help" ? 0 : 2;
}

}  // namespace boot
