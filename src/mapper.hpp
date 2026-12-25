// Encrypted disks as the kernel shows them: a second device with the readable data ("device mapper").
#pragma once

#include <string>

#include "files.hpp"
#include "luks.hpp"

namespace boot {

// Gives the path of the new device, "/dev/dm-0".
[[nodiscard]] Result<std::string> open_mapping(const std::string& name, const std::string& device,
                                               const LuksHeader& header, const Secret& key);
// The kernel forgets the key.
[[nodiscard]] Status close_mapping(const std::string& name);

}  // namespace boot
