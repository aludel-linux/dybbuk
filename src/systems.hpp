// From subvolumes to what can be started. Needs only a directory, no real btrfs.
#pragma once

#include <ctime>
#include <optional>
#include <string>
#include <vector>

#include "disks.hpp"
#include "kernels.hpp"

namespace boot {

struct System {
    std::string filesystem_uuid;
    Subvolume subvolume;
    std::string boot_subvolume;  // the one that is its /boot; empty: a directory of the system
    std::string name;            // "Gentoo Linux"
    std::string host;
    std::string about;              // of a snapshot: when and why it was made
    std::time_t made = 0;           // of a snapshot: the time that is told there
    std::string arguments;          // of the kernel, with the root
    std::vector<Kernel> kernels;    // newest first
    std::string problem;            // why it cannot be started
    std::string resume_device;      // where it hibernates to, as it is written in the arguments
    std::uint64_t resume_page = 0;  // of a swap file

    [[nodiscard]] std::string id() const { return filesystem_uuid + ":" + subvolume.path; }
    // The kernel with this release; without one, the newest that may be started by itself.
    [[nodiscard]] const Kernel* find_kernel(const std::string& release) const;
};

// A system, and what was kept of it.
struct Installation {
    System current;
    std::vector<System> snapshots;  // newest first
};

// The arguments of the kernel, as the system itself has written them down.
[[nodiscard]] std::string own_arguments(const Tree& root);
[[nodiscard]] std::vector<Installation> find_installations(const Filesystem& filesystem);
[[nodiscard]] Result<Tree> open_root(const Filesystem& filesystem, const System& system);
// The directory that is /boot for the system.
[[nodiscard]] Result<Tree> open_boot(const Filesystem& filesystem, const System& system);
// The system or the snapshot with this id; null when it is not there.
[[nodiscard]] const System* find_by_id(const std::vector<Installation>& installations, const std::string& id);

}  // namespace boot
