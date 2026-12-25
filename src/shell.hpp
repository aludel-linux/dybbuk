// The shell of a system, with that system as "/". There are no tools of our own.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "disks.hpp"
#include "systems.hpp"

namespace boot {

struct ShellPlan {
    struct Mount {
        std::uint64_t subvolume = 0;  // its id
        std::string target;
    };
    std::string device;
    std::uint64_t root = 0;     // the id of the subvolume
    std::vector<Mount> mounts;  // the other subvolumes of the system, as its fstab says
    std::string name;
};
// The file system has to be mounted for this, and must not be any more when the shell runs.
[[nodiscard]] Result<ShellPlan> plan_shell(const Filesystem& filesystem, const System& system);

enum class Access : std::uint8_t { ReadOnly, Writing };
// Comes back when the shell has ended, and with it all that was started in it.
[[nodiscard]] Status run_shell(const ShellPlan& plan, Access access, const std::string& terminal);

}  // namespace boot
