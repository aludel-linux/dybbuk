// Block devices and the file systems on them. Nothing here writes to a disk.
#pragma once

#include <string>
#include <vector>

#include "files.hpp"
#include "probe.hpp"
#include "subvolumes.hpp"

namespace boot {

struct Device {
    std::string path;  // "/dev/nvme0n1p2"
    Content content;
    std::vector<std::string> lies_on;  // the devices behind an opened encrypted one
    bool is_in_use = false;            // another device lies on it: an encrypted one is open
    bool operator==(const Device& other) const { return path == other.path; }
};
[[nodiscard]] std::vector<Device> find_devices();

struct Filesystem {
    std::string uuid;
    std::string label;
    std::vector<std::string> devices;
    std::uint64_t device_count = 1;  // how many there should be
    std::string mounted_at;          // its top; empty: not mounted
    std::vector<Subvolume> subvolumes;
    std::vector<std::string> luks_disks;     // the UUIDs of the encrypted disks it is on
    std::vector<std::string> mapping_names;  // how systems call those when they are open
    std::string problem;                     // why nothing of it can be used

    // Does the first field of a line in fstab mean this file system?
    [[nodiscard]] bool is_source(const std::string& source) const;
    [[nodiscard]] bool has_subvolume(const std::string& path) const;
};
// The btrfs file systems on these devices, not mounted yet.
[[nodiscard]] std::vector<Filesystem> group_filesystems(const std::vector<Device>& devices);

enum class LogReplay : bool {
    Forbidden,  // nothing at all is written, as a hibernated system needs it
    Pointless,  // allowed where the file system is in use by the running system already, and only there
};
// Mounts the top read-only below `directory` and lists the subvolumes; a failure goes into `problem`.
void mount_filesystem(Filesystem& filesystem, const std::string& directory, LogReplay replay);
// The top once more, to change something. It must not be mounted when this is called.
[[nodiscard]] Status mount_for_writing(Filesystem& filesystem, const std::string& directory);
void unmount_filesystem(Filesystem& filesystem);

}  // namespace boot
