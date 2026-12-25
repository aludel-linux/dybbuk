#include "store.hpp"

#include <fcntl.h>
#include <linux/btrfs.h>
#include <linux/btrfs_tree.h>
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <span>

#include "copying.hpp"
#include "subvolumes.hpp"

namespace boot {
namespace {

Status copy_name(const std::string& name, std::span<char> to) {
    if (name.empty() || name.size() >= to.size()) {
        return std::unexpected("the name " + name + " is too long");
    }
    copy_into(to, name);  // the rest is zeros already
    return {};
}

}  // namespace

Result<BtrfsStore::Place> BtrfsStore::place_of(const std::string& path) const {
    const std::size_t slash = path.rfind('/');
    const bool is_at_top = slash == std::string::npos;
    Result<File> directory = top_.open_directory(is_at_top ? "/" : "/" + path.substr(0, slash));
    if (!directory) {
        return std::unexpected(directory.error());
    }
    return Place{.directory = std::move(*directory), .name = is_at_top ? path : path.substr(slash + 1)};
}

Status BtrfsStore::make_new_directory(const std::string& path) {
    const Result<Place> place = place_of(path);
    if (!place) {
        return std::unexpected(place.error());
    }
    // Only for root: programs with holes that were closed long ago are in there.
    if (::mkdirat(place->directory.get(), place->name.c_str(), 0700) != 0) {
        return system_error(path);
    }
    return {};
}

Status BtrfsStore::make_directory(const std::string& path) {
    return top_.open_directory("/" + path) ? Status() : make_new_directory(path);
}

Status BtrfsStore::remove_directory(const std::string& path) {
    const Result<Place> place = place_of(path);
    if (!place) {
        return std::unexpected(place.error());
    }
    if (::unlinkat(place->directory.get(), place->name.c_str(), AT_REMOVEDIR) != 0) {
        return system_error(path);
    }
    return {};
}

Status BtrfsStore::write_text(const std::string& tree, const std::string& path, std::string_view text) {
    return top_.below("/" + tree).and_then([&](const Tree& inside) { return inside.write(path, text); });
}

Status BtrfsStore::remove_file(const std::string& path) {
    const Result<Place> place = place_of(path);
    if (!place) {
        return std::unexpected(place.error());
    }
    if (::unlinkat(place->directory.get(), place->name.c_str(), 0) != 0 && errno != ENOENT) {
        return system_error(path);
    }
    return {};
}

Status BtrfsStore::copy(const std::string& source, const std::string& target) {
    const Result<File> from = top_.open_directory("/" + source);
    const Result<Place> to = place_of(target);
    if (!from || !to) {
        return std::unexpected(from ? to.error() : from.error());
    }
    btrfs_ioctl_vol_args arguments{};
    arguments.fd = from->get();
    if (const Status named = copy_name(to->name, arguments.name); !named) {
        return named;
    }
    if (::ioctl(to->directory.get(), BTRFS_IOC_SNAP_CREATE, &arguments) != 0) {
        return system_error("copying " + source);
    }
    return {};
}

Status BtrfsStore::remove_subvolume(const std::string& path) {
    const Result<Place> place = place_of(path);
    if (!place) {
        return std::unexpected(place.error());
    }
    btrfs_ioctl_vol_args arguments{};
    if (const Status named = copy_name(place->name, arguments.name); !named) {
        return named;
    }
    if (::ioctl(place->directory.get(), BTRFS_IOC_SNAP_DESTROY, &arguments) != 0) {
        return system_error("removing " + path);
    }
    return {};
}

Status BtrfsStore::rename(const std::string& from, const std::string& to, unsigned int flags) const {
    const Result<Place> left = place_of(from);
    const Result<Place> right = place_of(to);
    if (!left || !right) {
        return std::unexpected(left ? right.error() : left.error());
    }
    if (::renameat2(left->directory.get(), left->name.c_str(), right->directory.get(), right->name.c_str(),
                    flags) != 0) {
        return system_error("moving " + from);
    }
    return {};
}

Status BtrfsStore::exchange(const std::string& left, const std::string& right) {
    return rename(left, right, RENAME_EXCHANGE);
}

Status BtrfsStore::move(const std::string& from, const std::string& to) {
    const Result<Place> place = place_of(to);
    if (!place) {
        return std::unexpected(place.error());
    }
    if (::unlinkat(place->directory.get(), place->name.c_str(), AT_REMOVEDIR) != 0 && errno != ENOENT) {
        return system_error(to);
    }
    return rename(from, to, RENAME_NOREPLACE);
}

Result<std::uint64_t> BtrfsStore::id_of(const std::string& path) const {
    const Result<File> directory = top_.open_directory("/" + path);
    if (!directory) {
        return std::unexpected(directory.error());
    }
    btrfs_ioctl_ino_lookup_args lookup{};
    lookup.objectid = BTRFS_FIRST_FREE_OBJECTID;
    if (::ioctl(directory->get(), BTRFS_IOC_INO_LOOKUP, &lookup) != 0) {
        return system_error(path);
    }
    return lookup.treeid;
}

Status BtrfsStore::hand_over_default(const std::string& before, const std::string& now) {
    const Result<File> top = top_.open_directory("/");
    const Result<std::uint64_t> standard = top ? default_subvolume(*top) : std::unexpected(top.error());
    const Result<std::uint64_t> old = id_of(before);
    const Result<std::uint64_t> next = id_of(now);
    if (!standard || !old || !next) {
        return std::unexpected("the default subvolume is not known");
    }
    if (*standard != *old) {
        return {};
    }
    __u64 id = *next;
    if (::ioctl(top->get(), BTRFS_IOC_DEFAULT_SUBVOL, &id) != 0) {
        return system_error("the default subvolume");
    }
    return {};
}

Status BtrfsStore::write_out() {
    const Result<File> top = top_.open_directory("/");
    if (!top) {
        return std::unexpected(top.error());
    }
    if (::syncfs(top->get()) != 0) {
        return system_error("writing to the disk");
    }
    return {};
}

}  // namespace boot
