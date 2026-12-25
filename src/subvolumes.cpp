#include "subvolumes.hpp"

#include <fcntl.h>
#include <linux/btrfs_tree.h>
#include <sys/ioctl.h>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <map>
#include <optional>

#include "text.hpp"

namespace boot {
namespace {

constexpr std::uint64_t no_limit = std::numeric_limits<std::uint64_t>::max();
constexpr std::uint32_t items_per_search = 4096;
constexpr int most_searches = 100000;
constexpr int deepest_nesting = 64;

// Where a subvolume hangs: in a directory of the subvolume above it.
struct Link {
    std::uint64_t parent = 0;
    std::uint64_t directory = 0;
    std::string name;
};

struct Roots {
    std::map<std::uint64_t, Subvolume> subvolumes;
    std::map<std::uint64_t, Link> links;
};

bool is_subvolume_id(std::uint64_t id) {
    // The highest ids belong to trees of btrfs itself; they are negative numbers.
    constexpr std::uint64_t last = no_limit - 255;
    return id == BTRFS_FS_TREE_OBJECTID || (id >= BTRFS_FIRST_FREE_OBJECTID && id <= last);
}

std::optional<Link> parse_link(const TreeItem& item) {
    const auto directory = read_little<std::uint64_t>(item.data, offsetof(btrfs_root_ref, dirid));
    const auto length = read_little<std::uint16_t>(item.data, offsetof(btrfs_root_ref, name_len));
    if (!directory || !length) {
        return std::nullopt;
    }
    const std::string_view name = slice(item.data, sizeof(btrfs_root_ref), *length);
    if (name.empty() || name.size() != *length) {
        return std::nullopt;
    }
    return Link{.parent = item.offset, .directory = *directory, .name = std::string(name)};
}

void take_item(Roots& roots, const TreeItem& item) {
    if (!is_subvolume_id(item.object)) {
        return;
    }
    if (item.type == BTRFS_ROOT_ITEM_KEY) {
        roots.subvolumes[item.object] = parse_root(item);
    } else if (item.type == BTRFS_ROOT_BACKREF_KEY) {
        if (std::optional<Link> link = parse_link(item)) {
            roots.links[item.object] = std::move(*link);
        }
    }
}

// Everything of these types in the tree of trees.
btrfs_ioctl_search_key key_for(std::uint32_t first_type, std::uint32_t last_type) {
    btrfs_ioctl_search_key key{};
    key.tree_id = BTRFS_ROOT_TREE_OBJECTID;
    key.min_type = first_type;
    key.max_type = last_type;
    key.max_objectid = no_limit;
    key.max_offset = no_limit;
    key.max_transid = no_limit;
    return key;
}

// Hands every item to `take`.
template <typename Take>
Status search_tree(const File& top, const btrfs_ioctl_search_key& key, Take take) {
    btrfs_ioctl_search_args search{};
    search.key = key;
    for (int i = 0; i < most_searches; ++i) {
        search.key.nr_items = items_per_search;
        if (::ioctl(top.get(), BTRFS_IOC_TREE_SEARCH, &search) != 0) {
            return system_error("the list of subvolumes");
        }
        const auto items = parse_items({search.buf, sizeof search.buf}, search.key.nr_items);
        if (!items) {
            return std::unexpected(items.error());
        }
        for (const TreeItem& item : *items) {
            take(item);
        }
        if (items->empty() || !advance_key(search.key, items->back())) {
            return {};
        }
    }
    return std::unexpected("the list of subvolumes has no end");
}

Result<Roots> read_roots(const File& top) {
    Roots roots;
    const Status read = search_tree(top, key_for(BTRFS_ROOT_ITEM_KEY, BTRFS_ROOT_BACKREF_KEY),
                                    [&](const TreeItem& item) { take_item(roots, item); });
    if (!read) {
        return std::unexpected(read.error());
    }
    return roots;
}

// The directory of a link, from the top of its subvolume, with a slash at the end; empty: the top.
std::optional<std::string> directory_path(const File& top, const Link& link) {
    if (link.directory == BTRFS_FIRST_FREE_OBJECTID) {
        return std::string();
    }
    btrfs_ioctl_ino_lookup_args lookup{};
    lookup.treeid = link.parent;
    lookup.objectid = link.directory;
    if (::ioctl(top.get(), BTRFS_IOC_INO_LOOKUP, &lookup) != 0) {
        return std::nullopt;
    }
    return until_zero({lookup.name, sizeof lookup.name});
}

// Nothing for one that is deleted and not cleaned up yet.
std::optional<std::string> full_path(const File& top, const Roots& roots, std::uint64_t id) {
    std::string path;
    for (int depth = 0; depth < deepest_nesting; ++depth) {
        if (id == BTRFS_FS_TREE_OBJECTID) {
            return path;
        }
        const auto link = roots.links.find(id);
        if (link == roots.links.end()) {
            return std::nullopt;
        }
        const std::optional<std::string> directory = directory_path(top, link->second);
        if (!directory) {
            return std::nullopt;
        }
        const std::string below = path.empty() ? "" : "/" + path;
        path = *directory;
        path += link->second.name;
        path += below;
        id = link->second.parent;
    }
    return std::nullopt;
}

}  // namespace

Result<std::vector<TreeItem>> parse_items(std::string_view buffer, std::uint32_t count) {
    std::vector<TreeItem> items;
    std::size_t at = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::string_view header = slice(buffer, at, sizeof(btrfs_ioctl_search_header));
        const auto object = read_little<std::uint64_t>(header, offsetof(btrfs_ioctl_search_header, objectid));
        const auto offset = read_little<std::uint64_t>(header, offsetof(btrfs_ioctl_search_header, offset));
        const auto type = read_little<std::uint32_t>(header, offsetof(btrfs_ioctl_search_header, type));
        const auto length = read_little<std::uint32_t>(header, offsetof(btrfs_ioctl_search_header, len));
        if (!object || !offset || !type || !length) {
            return std::unexpected("the list of subvolumes is damaged");
        }
        at += sizeof(btrfs_ioctl_search_header);
        const std::string_view data = slice(buffer, at, *length);
        if (data.size() != *length) {
            return std::unexpected("the list of subvolumes is damaged");
        }
        items.push_back({.object = *object, .offset = *offset, .type = *type, .data = data});
        at += *length;
    }
    return items;
}

bool advance_key(btrfs_ioctl_search_key& key, const TreeItem& last) {
    constexpr std::uint32_t highest_type = 255;
    key.min_objectid = last.object;
    key.min_type = last.type;
    key.min_offset = last.offset;
    if (key.min_offset < no_limit) {
        ++key.min_offset;
        return true;
    }
    key.min_offset = 0;
    if (key.min_type < highest_type) {
        ++key.min_type;
        return true;
    }
    key.min_type = 0;
    if (key.min_objectid < no_limit) {
        ++key.min_objectid;
        return true;
    }
    return false;
}

Subvolume parse_root(const TreeItem& item) {
    Subvolume subvolume;
    subvolume.id = item.object;
    const auto flags = read_little<std::uint64_t>(item.data, offsetof(btrfs_root_item, flags));
    subvolume.read_only = (flags.value_or(0) & BTRFS_ROOT_SUBVOL_RDONLY) != 0;
    // Older kernels do not keep the second part up to date; then its generation differs.
    const auto generation = read_little<std::uint64_t>(item.data, offsetof(btrfs_root_item, generation));
    const auto generation_v2 =
        read_little<std::uint64_t>(item.data, offsetof(btrfs_root_item, generation_v2));
    if (generation && generation == generation_v2) {
        subvolume.uuid = uuid_text(slice(item.data, offsetof(btrfs_root_item, uuid), BTRFS_UUID_SIZE));
        subvolume.parent_uuid =
            uuid_text(slice(item.data, offsetof(btrfs_root_item, parent_uuid), BTRFS_UUID_SIZE));
        const auto created = read_little<std::uint64_t>(item.data, offsetof(btrfs_root_item, otime));
        subvolume.created = static_cast<std::time_t>(created.value_or(0));
    }
    return subvolume;
}

std::optional<std::uint64_t> parse_default(const TreeItem& item) {
    if (item.object != BTRFS_ROOT_TREE_DIR_OBJECTID || item.type != BTRFS_DIR_ITEM_KEY) {
        return std::nullopt;
    }
    const auto length = read_little<std::uint16_t>(item.data, offsetof(btrfs_dir_item, name_len));
    if (slice(item.data, sizeof(btrfs_dir_item), length.value_or(0)) != "default") {
        return std::nullopt;
    }
    constexpr std::size_t id_offset = offsetof(btrfs_dir_item, location) + offsetof(btrfs_disk_key, objectid);
    return read_little<std::uint64_t>(item.data, id_offset);
}

Result<std::uint64_t> default_subvolume(const File& top) {
    std::uint64_t id = BTRFS_FS_TREE_OBJECTID;  // when nobody chose one
    btrfs_ioctl_search_key key = key_for(BTRFS_DIR_ITEM_KEY, BTRFS_DIR_ITEM_KEY);
    key.min_objectid = BTRFS_ROOT_TREE_DIR_OBJECTID;
    key.max_objectid = BTRFS_ROOT_TREE_DIR_OBJECTID;
    const Status read =
        search_tree(top, key, [&](const TreeItem& item) { id = parse_default(item).value_or(id); });
    if (!read) {
        return std::unexpected(read.error());
    }
    return id;
}

Result<std::vector<Subvolume>> list_subvolumes(const std::string& mounted_at) {
    const Result<File> top = open_file(mounted_at, O_RDONLY | O_DIRECTORY);
    if (!top) {
        return std::unexpected(top.error());
    }
    Result<Roots> roots = read_roots(*top);
    if (!roots) {
        return std::unexpected(roots.error());
    }
    std::vector<Subvolume> found;
    for (auto& [id, subvolume] : roots->subvolumes) {
        std::optional<std::string> path = full_path(*top, *roots, id);
        if (path) {
            subvolume.path = std::move(*path);
            found.push_back(std::move(subvolume));
        }
    }
    return found;
}

}  // namespace boot
