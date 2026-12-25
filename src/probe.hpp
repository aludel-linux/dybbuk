// What is on a block device, told by its first bytes.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace boot {

enum class ContentKind : std::uint8_t { Other, Btrfs, Luks, Swap, HibernatedSwap, Lvm };

struct Content {
    ContentKind kind = ContentKind::Other;
    std::string uuid;
    std::string label;
    std::uint64_t device_count = 1;  // btrfs: how many devices belong to it
};

constexpr std::size_t probe_size = 68UL * 1024;  // bytes that recognize() wants to see
constexpr std::uint64_t swap_page_size = 4096;

[[nodiscard]] Content recognize(std::string_view head);
// The first page of swap space, also of a swap file: is a hibernated system in it?
[[nodiscard]] bool is_hibernated_page(std::string_view page);

}  // namespace boot
