// One look at everything: disks, file systems, systems.
#pragma once

#include <string>
#include <vector>

#include "disks.hpp"
#include "systems.hpp"

namespace boot {

struct Survey {
    std::vector<Filesystem> filesystems;  // they stay mounted until release()
    std::vector<Installation> installations;
    std::vector<std::string> notes;  // what could not be read, for the screen
    bool hibernated = false;         // somewhere a system waits to be woken
    std::vector<Device> locked;      // encrypted, and not open
    bool has_hidden_swap = false;    // a system may be hibernated in what cannot be looked into
};

[[nodiscard]] Survey take_survey(const std::vector<Device>& devices, LogReplay replay);
void release(Survey& survey);
// The file system that the system is on; null when it is not in the survey.
[[nodiscard]] const Filesystem* filesystem_of(const Survey& survey, const System& system);

}  // namespace boot
