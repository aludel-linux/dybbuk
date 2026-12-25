#include "probe.hpp"

#include <linux/btrfs.h>
#include <linux/btrfs_tree.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>

#include "text.hpp"

namespace boot {
namespace {

using namespace std::string_view_literals;

constexpr std::size_t btrfs_super_offset = 65536;
constexpr std::size_t btrfs_super_size = 4096;
constexpr std::size_t swap_magic_offset = swap_page_size - 10;
constexpr std::size_t swap_magic_size = 10;
constexpr std::size_t swap_uuid_offset = 1024 + 12;
constexpr std::size_t luks_uuid_offset = 168;
constexpr std::size_t luks_uuid_size = 40;

Content btrfs_content(std::string_view super) {
    Content content;
    content.kind = ContentKind::Btrfs;
    content.uuid = uuid_text(slice(super, offsetof(btrfs_super_block, fsid), BTRFS_FSID_SIZE));
    content.label = harmless(until_zero(slice(super, offsetof(btrfs_super_block, label), BTRFS_LABEL_SIZE)));
    content.device_count =
        read_little<std::uint64_t>(super, offsetof(btrfs_super_block, num_devices)).value_or(1);
    return content;
}

// Is something here that has written over an old encrypted disk? Its second header may be left then.
bool begins_with_something_else(std::string_view head) {
    constexpr std::size_t ext_magic_offset = 0x438;
    constexpr std::size_t boot_mark_offset = 510;
    return slice(head, ext_magic_offset, 2) == "\x53\xef"sv ||
           slice(head, boot_mark_offset, 2) == "\x55\xaa"sv || head.starts_with("XFSB"sv);
}

// Where a header of LUKS is. The second version has another one, for when the first is damaged.
std::optional<std::size_t> luks_offset(std::string_view head) {
    if (head.starts_with("LUKS\xba\xbe"sv)) {
        return 0;
    }
    if (begins_with_something_else(head)) {
        return std::nullopt;
    }
    constexpr std::array<std::size_t, 3> places = {0x4000, 0x8000, 0x10000};  // as far as is read here
    const auto* const found = std::ranges::find_if(
        places, [&](std::size_t place) { return slice(head, place, 6) == "SKUL\xba\xbe"sv; });
    return found == places.end() ? std::nullopt : std::optional(*found);
}

}  // namespace

bool is_hibernated_page(std::string_view page) {
    constexpr std::array marks = {"S1SUSPEND"sv, "S2SUSPEND"sv, "ULSUSPEND"sv, "LINHIB0001"sv};
    const std::string_view magic = slice(page, swap_magic_offset, swap_magic_size);
    return std::ranges::any_of(marks, [&](std::string_view mark) { return magic.starts_with(mark); });
}

Content recognize(std::string_view head) {
    const std::string_view super = slice(head, btrfs_super_offset, btrfs_super_size);
    if (slice(super, offsetof(btrfs_super_block, magic), 8) == "_BHRfS_M"sv) {
        return btrfs_content(super);
    }
    Content content;
    if (is_hibernated_page(head)) {
        content.kind = ContentKind::HibernatedSwap;
        content.uuid = uuid_text(slice(head, swap_uuid_offset, 16));
    } else if (slice(head, swap_magic_offset, swap_magic_size) == "SWAPSPACE2"sv) {
        content.kind = ContentKind::Swap;
        content.uuid = uuid_text(slice(head, swap_uuid_offset, 16));
    } else if (const std::optional<std::size_t> at = luks_offset(head)) {
        content.kind = ContentKind::Luks;
        content.uuid = harmless(until_zero(slice(head, *at + luks_uuid_offset, luks_uuid_size)));
    }
    constexpr std::size_t lvm_sector = 512;
    if (content.kind == ContentKind::Other && slice(head, lvm_sector, 8) == "LABELONE"sv &&
        slice(head, lvm_sector + 24, 8) == "LVM2 001"sv) {
        content.kind = ContentKind::Lvm;
    }
    return content;
}

}  // namespace boot
