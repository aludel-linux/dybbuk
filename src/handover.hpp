// Gives the passwords to the next kernel, so that nobody has to type them twice. They go through memory only:
// as files in one more initramfs, at the places where programs look for them by themselves.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "secret.hpp"
#include "vault.hpp"

namespace boot {

// How the system calls the opened disk: from its crypttab and the arguments of its kernel.
[[nodiscard]] std::vector<std::string> mapping_names(const Tree& root, std::string_view arguments,
                                                     const std::string& uuid);

// An initramfs with the passwords of the disks that this system is on, or that it names itself: no system
// gets the password of another one. Empty when there is none.
[[nodiscard]] Secret make_handover(const Vault& vault, const std::vector<std::string>& disks,
                                   const Tree& root, std::string_view arguments);

}  // namespace boot
