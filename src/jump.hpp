// The way into the kernel of the chosen system.
#pragma once

#include <string>

#include "systems.hpp"

#include "secret.hpp"

namespace boot {

// Puts the kernel, its initramfs and the arguments into memory; the disks are not needed after that.
[[nodiscard]] Status load_kernel(const Tree& boot, const Kernel& kernel, const std::string& arguments,
                                 const Secret& more);
// Leaves this Linux for the kernel that was loaded. Comes back only when that failed.
[[nodiscard]] Status jump();

}  // namespace boot
