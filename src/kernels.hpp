// The kernels in a /boot, and which initramfs belongs to which.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "files.hpp"

namespace boot {

struct Kernel {
    std::string release;                 // what the image says of itself
    std::string image;                   // its name in /boot
    std::vector<std::string> initramfs;  // names in /boot, in the order the kernel wants: microcode first
    bool has_modules = false;
    bool is_backup = false;  // vmlinuz-6.18.old and the like
    // Built without CONFIG_KEXEC_CORE: after the jump it cannot use the memory of the firmware.
    bool loses_firmware = false;

    // Can it be started without a human who picked it?
    [[nodiscard]] bool is_first_choice() const { return has_modules && !is_backup; }
};

// Less than 0, 0 or more, like strcmp: 6.9 < 6.10, 6.10-rc1 < 6.10.
[[nodiscard]] int compare_releases(std::string_view left, std::string_view right);
// Empty when these are not the first bytes of a kernel for this processor. `image` has to hold them all
// up to the text of the version, which is in the first 64 KiB.
[[nodiscard]] std::string image_release(std::string_view image);
// Newest first, one for each release.
[[nodiscard]] std::vector<Kernel> find_kernels(const Tree& root, const Tree& boot);

}  // namespace boot
