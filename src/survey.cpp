#include "survey.hpp"

#include <fcntl.h>

#include <algorithm>
#include <iterator>
#include <new>

#include "handover.hpp"
#include "settings.hpp"
#include "text.hpp"

namespace boot {
namespace {

constexpr const char* mount_directory = "/run/dybbuk";
constexpr const char* mapping_directory = "/dev/mapper/";

// The devices that resume= can mean. The names of opened encrypted disks are given by the system, so with
// such a name it may be each of them.
std::vector<const Device*> find_resume_devices(const std::vector<Device>& devices, const std::string& name) {
    const bool is_mapping = name.starts_with(mapping_directory);
    std::vector<const Device*> found;
    for (const Device& device : devices) {
        if (device.path == name || means_uuid(name, device.content.uuid) ||
            (is_mapping && !device.lies_on.empty())) {
            found.push_back(&device);
        }
    }
    return found;
}

// Swap partitions are told by their first bytes. This is for swap files: the system says where they are.
bool sleeps_in_file(const std::vector<Device>& devices, const System& system) {
    constexpr std::uint64_t last_page = std::uint64_t{1} << 50U;
    if (system.resume_page == 0 || system.resume_page > last_page) {
        return false;
    }
    const std::uint64_t offset = system.resume_page * swap_page_size;
    std::vector<const Device*> places = find_resume_devices(devices, system.resume_device);
    if (places.empty()) {  // named in a way that is not known here, so it may be each of them
        std::ranges::transform(devices, std::back_inserter(places),
                               [](const Device& device) { return &device; });
    }
    return std::ranges::any_of(places, [&](const Device* device) {
        const Result<File> file = open_file(device->path, O_RDONLY);
        return file && is_hibernated_page(read_at(*file, offset, swap_page_size).value_or(""));
    });
}

// Which encrypted disks the file system is on, and how the systems in it call them.
void find_encryption(Filesystem& filesystem, const std::vector<Device>& devices) {
    for (const Device& device : devices) {
        const bool is_below = std::ranges::any_of(devices, [&](const Device& upper) {
            return std::ranges::contains(filesystem.devices, upper.path) &&
                   std::ranges::contains(upper.lies_on, device.path);
        });
        if (is_below && device.content.kind == ContentKind::Luks) {
            filesystem.luks_disks.push_back(device.content.uuid);
        }
    }
    const Result<Tree> top = Tree::at(filesystem.mounted_at);
    if (!top || filesystem.luks_disks.empty()) {
        return;
    }
    for (const Subvolume& subvolume : filesystem.subvolumes) {
        const Result<Tree> root = top->below("/" + subvolume.path);
        for (const std::string& disk : filesystem.luks_disks) {
            if (root) {
                filesystem.mapping_names.append_range(mapping_names(*root, own_arguments(*root), disk));
            }
        }
    }
    std::ranges::sort(filesystem.mapping_names);
    const auto repeated = std::ranges::unique(filesystem.mapping_names);
    filesystem.mapping_names.erase(repeated.begin(), repeated.end());
}

std::string name_of(const Filesystem& filesystem) {
    return filesystem.label.empty() ? filesystem.devices.front() : filesystem.label;
}

// One that has more in it than there is memory is left out, and does not take the others along.
std::vector<Installation> look_into(Filesystem& filesystem, const std::vector<Device>& devices,
                                    LogReplay replay) {
    try {
        mount_filesystem(filesystem, mount_directory, replay);
        if (!filesystem.problem.empty()) {
            return {};
        }
        find_encryption(filesystem, devices);
        return find_installations(filesystem);
    } catch (const std::bad_alloc&) {
        filesystem.subvolumes.clear();
        filesystem.problem = "too much";  // so short that it takes no memory
        return {};
    }
}

}  // namespace

Survey take_survey(const std::vector<Device>& devices, LogReplay replay) {
    Survey survey;
    survey.filesystems = group_filesystems(devices);
    for (Filesystem& filesystem : survey.filesystems) {
        std::vector<Installation> found = look_into(filesystem, devices, replay);
        if (!filesystem.problem.empty()) {
            survey.notes.push_back(name_of(filesystem) + ": " + filesystem.problem);
        }
        std::ranges::move(found, std::back_inserter(survey.installations));
    }
    const bool in_partition = std::ranges::any_of(
        devices, [](const Device& device) { return device.content.kind == ContentKind::HibernatedSwap; });
    survey.hibernated =
        in_partition || std::ranges::any_of(survey.installations, [&](const Installation& installation) {
            return sleeps_in_file(devices, installation.current);
        });
    if (survey.hibernated) {
        survey.notes.emplace_back("A system is hibernated.");
    }
    std::ranges::copy_if(devices, std::back_inserter(survey.locked), [](const Device& device) {
        return device.content.kind == ContentKind::Luks && !device.is_in_use;
    });
    survey.has_hidden_swap = std::ranges::any_of(survey.installations, [&](const Installation& one) {
        const std::string& resume = one.current.resume_device;
        const bool may_be_locked = resume.starts_with(mapping_directory) && !survey.locked.empty();
        return !resume.empty() && (may_be_locked || find_resume_devices(devices, resume).empty());
    });
    if (!survey.locked.empty()) {
        const std::size_t count = survey.locked.size();
        survey.notes.push_back(std::to_string(count) +
                               (count == 1 ? " encrypted disk is" : " encrypted disks are") + " locked.");
    }
    const auto volumes = std::ranges::count(devices, ContentKind::Lvm,
                                            [](const Device& device) { return device.content.kind; });
    if (volumes > 0) {
        survey.notes.emplace_back("There is LVM, which is not looked into.");
    }
    return survey;
}

void release(Survey& survey) {
    std::ranges::for_each(survey.filesystems, unmount_filesystem);
}

const Filesystem* filesystem_of(const Survey& survey, const System& system) {
    const auto found = std::ranges::find(survey.filesystems, system.filesystem_uuid, &Filesystem::uuid);
    return found == survey.filesystems.end() ? nullptr : &*found;
}

}  // namespace boot
