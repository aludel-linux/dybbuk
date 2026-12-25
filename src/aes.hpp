// AES in XTS mode, only to take key slots of LUKS apart. The disk itself is read by the kernel.
#pragma once

#include <cstdint>
#include <span>
#include <string_view>

#include "files.hpp"

namespace boot {

// "aes-xts-plain64": whole sectors of 512 bytes, numbered from 0. The key is that of the data, then that of
// the tweaks.
[[nodiscard]] Status decrypt_sectors(std::string_view key, std::span<std::uint8_t> data);

}  // namespace boot
