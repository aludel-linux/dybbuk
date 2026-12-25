#include "systems.hpp"

#include <algorithm>
#include <array>
#include <ctime>
#include <iterator>
#include <utility>

#include "settings.hpp"
#include "snapshots.hpp"
#include "text.hpp"

namespace boot {
namespace {

using namespace std::string_view_literals;

constexpr int most_generations = 64;  // of snapshots made from snapshots

// alembique keeps a read-only snapshot "root" and a copy "boot-root" that can be started. One is enough.
bool has_startable_twin(const Filesystem& filesystem, const SnapshotPlace& place, const std::string& path) {
    const std::string twin = place.directory + "/boot-root";
    return place.keeper == Keeper::Alembique && path != twin && filesystem.has_subvolume(twin);
}

// Podman and docker keep every layer of a container as a subvolume with a whole system in it.
bool is_container(std::string_view path) {
    constexpr std::string_view place = "btrfs/subvolumes/";
    const std::size_t at = path.find(place);
    return at == 0 || (at != std::string_view::npos && path[at - 1] == '/');
}

std::string date_text(std::time_t time) {
    std::tm parts{};
    std::array<char, 32> text{};
    if (time <= 0 || ::gmtime_r(&time, &parts) == nullptr) {
        return "unknown date";
    }
    const std::size_t length = std::strftime(text.data(), text.size(), "%Y-%m-%d %H:%M", &parts);
    return {text.data(), length};
}

// When and why, from what the program that made the snapshot wrote beside it.
void describe_snapshot(const Tree& top, const std::optional<SnapshotPlace>& place, System& system) {
    const SnapshotInfo info = place ? read_snapshot_info(top, *place) : SnapshotInfo();
    system.made = info.time.value_or(system.subvolume.created);
    system.about = date_text(system.made) + "  " + harmless(place ? place->number : system.subvolume.path) +
                   (info.reason.empty() ? "" : "  " + harmless(info.reason));
}

// Finds out what is mounted on /boot; what cannot be read here is a problem.
void locate_boot(const Filesystem& filesystem, const Tree& root, System& system) {
    for (const MountEntry& entry : parse_fstab(root.text("/etc/fstab"))) {
        if (entry.target != "/boot") {
            continue;
        }
        const std::string subvolume = entry.subvolume();
        if (entry.type == "btrfs" && filesystem.is_source(entry.source) && !subvolume.empty()) {
            system.boot_subvolume = subvolume;
        } else {
            system.problem = "its /boot is on another partition, " + harmless(entry.source);
        }
    }
}

void take_arguments(const Tree& root, System& system) {
    const std::string own = own_arguments(root);
    system.arguments = arguments_for_root(own, system.filesystem_uuid, system.subvolume);
    system.resume_device = argument_value(own, "resume");
    system.resume_page = to_number(argument_value(own, "resume_offset")).value_or(0);
}

// Nothing when there is no system in the subvolume.
std::optional<System> read_system(const Filesystem& filesystem, const Tree& top, const Subvolume& subvolume) {
    const Result<Tree> root = top.below("/" + subvolume.path);
    if (!root) {
        return std::nullopt;
    }
    std::string release = root->text("/etc/os-release");
    if (release.empty()) {
        release = root->text("/usr/lib/os-release");
    }
    if (release.empty()) {
        return std::nullopt;
    }
    const ShellVariables about = ShellVariables::parse(release);
    System system;
    system.filesystem_uuid = filesystem.uuid;
    system.subvolume = subvolume;
    system.name = harmless(about.get("PRETTY_NAME").empty() ? about.get("NAME") : about.get("PRETTY_NAME"));
    system.host = harmless(trim(root->text("/etc/hostname")));
    take_arguments(*root, system);
    locate_boot(filesystem, *root, system);
    if (!system.problem.empty()) {
        return system;
    }
    const Result<Tree> boot = open_boot(filesystem, system);
    if (!boot) {
        system.problem = "its /boot is not there: " + harmless(boot.error());
        return system;
    }
    system.kernels = find_kernels(*root, *boot);
    if (system.kernels.empty()) {
        system.problem = "there is no kernel in its /boot";
    }
    return system;
}

bool is_similar(const System& left, const System& right) {
    return left.host == right.host && left.name == right.name;
}

// The system a snapshot was made from. It is the one around it, or the one that was written down beside it:
// after another program has gone back, the parent can be the former system under another name. Else the way
// there may lead over other snapshots; after going back to one the original is gone, and then the same name
// and host will do.
Installation* find_origin(std::vector<Installation>& installations, const Filesystem& filesystem,
                          const Tree& top, const System& snapshot) {
    const auto around = std::ranges::find_if(installations, [&](const Installation& one) {
        return snapshot.subvolume.path.starts_with(one.current.subvolume.path + "/") &&
               is_similar(one.current, snapshot);
    });
    if (around != installations.end()) {
        return &*around;
    }
    const auto recorded = [&](const std::string& path) {
        return std::ranges::find_if(installations, [&, origin = recorded_origin(top, path)](const auto& one) {
            return one.current.subvolume.path == origin && is_similar(one.current, snapshot);
        });
    };
    if (const auto origin = recorded(snapshot.subvolume.path); origin != installations.end()) {
        return &*origin;
    }
    std::string parent = snapshot.subvolume.parent_uuid;
    for (int generation = 0; generation < most_generations && !parent.empty(); ++generation) {
        const auto origin = std::ranges::find(
            installations, parent, [](const Installation& one) { return one.current.subvolume.uuid; });
        if (origin != installations.end()) {
            return &*origin;
        }
        const auto between = std::ranges::find(filesystem.subvolumes, parent, &Subvolume::uuid);
        if (between == filesystem.subvolumes.end()) {
            break;
        }
        if (const auto kept = recorded(between->path); kept != installations.end()) {
            return &*kept;  // the former system, after going back
        }
        parent = between->parent_uuid;
    }
    const auto similar = std::ranges::find_if(
        installations, [&](const Installation& one) { return is_similar(one.current, snapshot); });
    return similar == installations.end() ? nullptr : &*similar;
}

}  // namespace

const Kernel* System::find_kernel(const std::string& release) const {
    const auto find = [&](const auto& is_wanted) {
        const auto found = std::ranges::find_if(kernels, is_wanted);
        return found == kernels.end() ? nullptr : &*found;
    };
    if (!release.empty()) {
        return find([&](const Kernel& kernel) { return kernel.release == release; });
    }
    // An update that was interrupted leaves a new kernel without its initramfs; the one before still starts.
    const Kernel* const whole =
        find([](const Kernel& kernel) { return kernel.is_first_choice() && !kernel.initramfs.empty(); });
    return whole != nullptr ? whole : find(&Kernel::is_first_choice);
}

std::string own_arguments(const Tree& root) {
    std::string arguments;
    for (const std::string_view line : split(root.text("/etc/kernel/cmdline"), '\n')) {
        if (!trim(line).starts_with('#')) {
            (arguments += line) += ' ';
        }
    }
    if (!trim(arguments).empty()) {
        return arguments;
    }
    const ShellVariables grub = ShellVariables::parse(root.text("/etc/default/grub"));
    return grub.get("GRUB_CMDLINE_LINUX") + " " + grub.get("GRUB_CMDLINE_LINUX_DEFAULT");
}

std::vector<Installation> find_installations(const Filesystem& filesystem) {
    std::vector<Installation> installations;
    std::vector<System> snapshots;
    const Result<Tree> top = Tree::at(filesystem.mounted_at);
    if (!top) {
        return installations;
    }
    for (const Subvolume& subvolume : filesystem.subvolumes) {
        if (is_container(subvolume.path)) {
            continue;
        }
        const std::optional<SnapshotPlace> place = find_place(subvolume.path);
        if (place && has_startable_twin(filesystem, *place, subvolume.path)) {
            continue;
        }
        std::optional<System> system = read_system(filesystem, *top, subvolume);
        if (!system) {
            continue;
        }
        if (place || subvolume.read_only) {
            describe_snapshot(*top, place, *system);
            snapshots.push_back(std::move(*system));
        } else {
            installations.push_back({.current = std::move(*system), .snapshots = {}});
        }
    }
    // By name: the number of a subvolume is another one after going back, and the list must not jump then.
    std::ranges::sort(installations, {}, [](const Installation& one) { return one.current.subvolume.path; });
    // By the time that is shown, and those of the same second by their numbers.
    std::ranges::sort(snapshots, std::ranges::greater{},
                      [](const System& s) { return std::pair(s.made, s.subvolume.id); });
    std::vector<Installation> orphans;
    for (System& snapshot : snapshots) {
        Installation* const origin = find_origin(installations, filesystem, *top, snapshot);
        if (origin == nullptr) {
            orphans.push_back({.current = std::move(snapshot), .snapshots = {}});  // it stands for itself
        } else {
            origin->snapshots.push_back(std::move(snapshot));
        }
    }
    std::ranges::move(orphans, std::back_inserter(installations));
    return installations;
}

Result<Tree> open_root(const Filesystem& filesystem, const System& system) {
    return Tree::at(filesystem.mounted_at).and_then([&](const Tree& top) {
        return top.below("/" + system.subvolume.path);
    });
}

Result<Tree> open_boot(const Filesystem& filesystem, const System& system) {
    if (system.boot_subvolume.empty()) {
        return open_root(filesystem, system).and_then([](const Tree& root) { return root.below("/boot"); });
    }
    return Tree::at(filesystem.mounted_at).and_then([&](const Tree& top) {
        return top.below("/" + system.boot_subvolume);
    });
}

const System* find_by_id(const std::vector<Installation>& installations, const std::string& id) {
    for (const Installation& installation : installations) {
        if (installation.current.id() == id) {
            return &installation.current;
        }
        const auto snapshot =
            std::ranges::find_if(installation.snapshots, [&](const System& s) { return s.id() == id; });
        if (snapshot != installation.snapshots.end()) {
            return &*snapshot;
        }
    }
    return nullptr;
}

}  // namespace boot
