// The subvolumes of a btrfs file system.
#pragma once

#include <linux/btrfs.h>

#include <cstdint>
#include <ctime>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "files.hpp"

namespace boot {

struct Subvolume {
    std::uint64_t id = 0;
    std::string path;  // from the top of the file system, without a slash in front; empty: the top itself
    std::string uuid;  // empty when unknown
    std::string parent_uuid;  // what it was copied from
    bool read_only = false;
    std::time_t created = 0;
};

// One answer of the tree search. The data points into the buffer it was read from.
struct TreeItem {
    std::uint64_t object = 0;
    std::uint64_t offset = 0;
    std::uint32_t type = 0;
    std::string_view data;
};
// Takes the buffer of BTRFS_IOC_TREE_SEARCH apart. Fails when an item would lie behind its end.
[[nodiscard]] Result<std::vector<TreeItem>> parse_items(std::string_view buffer, std::uint32_t count);
// Moves the beginning of the search behind this item. False: there is nothing behind it.
[[nodiscard]] bool advance_key(btrfs_ioctl_search_key& key, const TreeItem& last);
// From the data of a root item; everything but the path.
[[nodiscard]] Subvolume parse_root(const TreeItem& item);

// From the data of the entry called "default" in the tree of trees; nothing when it is another one.
[[nodiscard]] std::optional<std::uint64_t> parse_default(const TreeItem& item);
// The subvolume that is mounted when nobody names one.
[[nodiscard]] Result<std::uint64_t> default_subvolume(const File& top);

[[nodiscard]] Result<std::vector<Subvolume>> list_subvolumes(const std::string& mounted_at);

}  // namespace boot
