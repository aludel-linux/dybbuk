#include "disks.hpp"

#include <fcntl.h>
#include <linux/btrfs.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <utility>

#include "copying.hpp"
#include "settings.hpp"
#include "text.hpp"

namespace boot {
namespace {

bool is_uninteresting(std::string_view name) {
    constexpr std::array<std::string_view, 5> prefixes = {"loop", "ram", "zram", "sr", "fd"};
    return std::ranges::any_of(prefixes, [&](std::string_view prefix) { return name.starts_with(prefix); });
}

// Tells the kernel about a device, so that it can put together a file system of several.
void announce(const std::string& device) {
    const Result<File> control = open_file("/dev/btrfs-control", O_RDWR);
    btrfs_ioctl_vol_args arguments{};
    if (!control || device.size() >= sizeof arguments.name) {
        return;  // mounting will say what is missing
    }
    copy_into(arguments.name, device);
    static_cast<void>(::ioctl(control->get(), BTRFS_IOC_SCAN_DEV, &arguments));
}

Status make_directory(const std::string& path) {
    if (::mkdir(path.c_str(), 0755) != 0 && errno != EEXIST) {
        return system_error(path);
    }
    return {};
}

Status mount_top(Filesystem& filesystem, const std::string& directory, unsigned long access,
                 const char* options) {
    std::string target = directory + "/" + filesystem.uuid;
    const Status made = make_directory(directory).and_then([&] { return make_directory(target); });
    if (!made) {
        return made;
    }
    const unsigned long flags = access | MS_NOATIME | MS_NOSUID | MS_NODEV | MS_NOEXEC;
    if (::mount(filesystem.devices.front().c_str(), target.c_str(), "btrfs", flags, options) != 0) {
        return system_error("it cannot be mounted");
    }
    filesystem.mounted_at = std::move(target);  // takes no memory, so it is known in any case
    return {};
}

}  // namespace

std::vector<Device> find_devices() {
    std::vector<Device> devices;
    // From /sys on, as what is in this directory are links to other places in it.
    const std::string directory = "/class/block/";
    const Result<Tree> kernel = Tree::at("/sys");
    if (!kernel) {
        return devices;
    }
    for (const std::string& name : kernel->names(directory)) {
        if (is_uninteresting(name)) {
            continue;
        }
        const std::string path = "/dev/" + name;
        const Result<File> file = open_file(path, O_RDONLY | O_NONBLOCK);
        const Result<std::string> head = file ? read_at(*file, 0, probe_size) : std::unexpected(file.error());
        if (head) {
            Device device{.path = path, .content = recognize(*head), .lies_on = {}, .is_in_use = false};
            for (const std::string& below : kernel->names(directory + name + "/slaves")) {
                device.lies_on.push_back("/dev/" + below);
            }
            device.is_in_use = !kernel->names(directory + name + "/holders").empty();
            devices.push_back(std::move(device));
        }
    }
    return devices;
}

std::vector<Filesystem> group_filesystems(const std::vector<Device>& devices) {
    std::vector<Filesystem> filesystems;
    for (const Device& device : devices) {
        const Content& content = device.content;
        if (content.kind != ContentKind::Btrfs || content.uuid.empty()) {
            continue;
        }
        auto known = std::ranges::find(filesystems, content.uuid, &Filesystem::uuid);
        if (known == filesystems.end()) {
            Filesystem filesystem;
            filesystem.uuid = content.uuid;
            filesystem.label = content.label;
            filesystem.device_count = content.device_count;
            known = filesystems.insert(filesystems.end(), std::move(filesystem));
        }
        known->devices.push_back(device.path);
    }
    return filesystems;
}

bool Filesystem::is_source(const std::string& source) const {
    const bool is_named = std::ranges::any_of(
        mapping_names, [&](const std::string& name) { return source == "/dev/mapper/" + name; });
    return means_uuid(source, uuid) || (!label.empty() && source == "LABEL=" + label) || is_named ||
           std::ranges::contains(devices, source);
}

bool Filesystem::has_subvolume(const std::string& path) const {
    return std::ranges::contains(subvolumes, path, &Subvolume::path);
}

void mount_filesystem(Filesystem& filesystem, const std::string& directory, LogReplay replay) {
    if (filesystem.devices.size() < filesystem.device_count) {
        filesystem.problem = std::to_string(filesystem.devices.size()) + " of its " +
                             std::to_string(filesystem.device_count) + " disks are here";
        return;
    }
    std::ranges::for_each(filesystem.devices, announce);
    // Even a read-only mount writes when there is a log to replay.
    // One that is mounted already has no log to replay, and does not take the option.
    const bool is_in_use =
        replay == LogReplay::Pointless && ::access(("/sys/fs/btrfs/" + filesystem.uuid).c_str(), F_OK) == 0;
    const char* const options = is_in_use ? "subvolid=5" : "subvolid=5,rescue=nologreplay";
    if (const Status mounted = mount_top(filesystem, directory, MS_RDONLY, options); !mounted) {
        filesystem.problem = mounted.error();
        return;
    }
    Result<std::vector<Subvolume>> subvolumes = list_subvolumes(filesystem.mounted_at);
    if (subvolumes) {
        filesystem.subvolumes = std::move(*subvolumes);
    } else {
        filesystem.problem = subvolumes.error();
    }
}

Status mount_for_writing(Filesystem& filesystem, const std::string& directory) {
    return mount_top(filesystem, directory, 0, "subvolid=5");
}

void unmount_filesystem(Filesystem& filesystem) {
    if (!filesystem.mounted_at.empty()) {
        if (::umount2(filesystem.mounted_at.c_str(), 0) != 0) {  // in use, which should not be
            static_cast<void>(::umount2(filesystem.mounted_at.c_str(), MNT_DETACH));
        }
        filesystem.mounted_at.clear();
    }
}

}  // namespace boot
