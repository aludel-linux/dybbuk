#include "rollback.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>

#include "memory.hpp"
#include "settings.hpp"
#include "snapshots.hpp"
#include "text.hpp"

namespace boot {
namespace {

using Part = GoingBack::Part;
using Inner = GoingBack::Inner;

constexpr std::string_view root_name = "root";

// Is this path the directory itself, or something in it?
bool is_in(std::string_view path, std::string_view directory) {
    return path == directory ||
           (path.starts_with(directory) && path.substr(directory.size()).starts_with('/'));
}

// The name comes from a file on the disk, and becomes the name of a subvolume.
bool is_plain_name(std::string_view name) {
    return !name.empty() && name != "." && name != ".." && name != "info" && !name.contains('/');
}

std::string number_of(const System& snapshot) {
    const std::string& path = snapshot.subvolume.path;
    const std::optional<SnapshotPlace> place = find_place(path);
    return place ? place->number : path.substr(path.rfind('/') + 1);
}

// What the snapshot consists of. `kept` is still empty.
Result<std::vector<Part>> parts_of(const Filesystem& filesystem, const Tree& top, const System& snapshot,
                                   const std::string& system_path) {
    const std::optional<SnapshotPlace> place = find_place(snapshot.subvolume.path);
    if (!place || place->keeper != Keeper::Alembique) {
        return std::vector<Part>{{.source = snapshot.subvolume.path, .place = system_path, .kept = {}}};
    }
    std::vector<SnapshotPart> written = read_snapshot_info(top, *place).parts;
    if (written.empty()) {
        written.push_back({.name = std::string(root_name), .subvolume = system_path});
    }
    std::ranges::stable_partition(written, [](const SnapshotPart& part) { return part.name == root_name; });
    if (written.front().name != root_name) {
        return std::unexpected("the snapshot is not complete: root is missing");
    }
    std::vector<Part> parts;
    for (const SnapshotPart& part : written) {
        const std::string source = place->directory + "/" + part.name;
        if (!is_plain_name(part.name) || !filesystem.has_subvolume(source)) {
            return std::unexpected("the snapshot is not complete: " + harmless(part.name) + " is missing");
        }
        parts.push_back({.source = source, .place = part.subvolume, .kept = {}});
    }
    return parts;
}

Status check_places(const Filesystem& filesystem, const std::vector<Part>& parts,
                    const std::string& system_path) {
    if (system_path.empty()) {
        return std::unexpected("the system is not in a subvolume of its own");
    }
    if (parts.front().place != system_path) {
        return std::unexpected("the snapshot was made of " + harmless(parts.front().place));
    }
    for (const Part& part : parts) {
        // Each part has to come from a place of its own and go to one of its own, or one would replace
        // another.
        if (std::ranges::count(parts, part.place, &Part::place) > 1 ||
            std::ranges::count(parts, part.source, &Part::source) > 1 ||
            std::ranges::contains(parts, part.place, &Part::source)) {
            return std::unexpected("what is written about the snapshot names " + harmless(part.place) +
                                   " twice");
        }
        if (!filesystem.has_subvolume(part.place)) {
            return std::unexpected("the subvolume " + harmless(part.place) + " is not there any more");
        }
        const bool is_nested = std::ranges::any_of(parts, [&](const Part& other) {
            return other.place != part.place && is_in(part.place, other.place);
        });
        if (is_nested) {
            return std::unexpected(harmless(part.place) + " is inside another part of the system");
        }
    }
    return {};
}

bool has_package_list(const Tree& root, const std::vector<std::string_view>& lists) {
    return std::ranges::any_of(lists,
                               [&](std::string_view list) { return !root.names(std::string(list)).empty(); });
}

// Does this directory hold something that has to be of the same age as the rest of the system? Then the
// snapshot `root` has to have it, or the system would not be whole.
bool holds_needed(const Tree& root, std::string_view directory) {
    constexpr std::array<std::string_view, 3> needed = {"/usr", "/etc", "/opt"};
    static const std::vector<std::string_view> lists = {"/var/db/pkg",           "/var/lib/pacman/local",
                                                        "/var/lib/dpkg",         "/var/lib/rpm",
                                                        "/usr/lib/sysimage/rpm", "/lib/apk/db"};
    const auto holds = [&](std::string_view path) { return is_in(path, directory); };
    return std::ranges::any_of(needed, holds) ||
           (std::ranges::any_of(lists, holds) && !has_package_list(root, lists));
}

// What is mounted in the system from elsewhere.
Status check_mounts(const Filesystem& filesystem, const Tree& root, const std::vector<Part>& parts) {
    for (const MountEntry& entry : parse_fstab(root.text("/etc/fstab"))) {
        const bool is_ours = entry.type == "btrfs" && filesystem.is_source(entry.source);
        const bool is_part = is_ours && std::ranges::contains(parts, entry.subvolume(), &Part::place);
        if (entry.is_by_number() && (entry.target == "/" || is_part)) {
            return std::unexpected("its /etc/fstab names a subvolume by its number (subvolid=); use subvol=");
        }
        if (entry.target == "/" || is_part) {
            continue;
        }
        if (holds_needed(root, entry.target)) {
            return std::unexpected("its " + harmless(entry.target) + " is not in the snapshot");
        }
    }
    return {};
}

// The subvolumes inside the system: a snapshot has only an empty directory in their place.
Status check_inside(const Filesystem& filesystem, const Tree& root, const std::string& system_path) {
    for (const Subvolume& subvolume : filesystem.subvolumes) {
        const bool is_inside = subvolume.path != system_path && is_in(subvolume.path, system_path);
        const std::string directory = is_inside ? subvolume.path.substr(system_path.size()) : "";
        if (is_inside && holds_needed(root, directory)) {
            return std::unexpected("its " + harmless(directory) + " is not in the snapshot");
        }
    }
    return {};
}

// The outermost subvolumes inside the parts.
std::vector<Inner> find_inner(const Filesystem& filesystem, const std::vector<Part>& parts) {
    std::vector<Inner> inner;
    for (const Part& part : parts) {
        std::vector<std::string> inside;
        for (const Subvolume& subvolume : filesystem.subvolumes) {
            if (subvolume.path != part.place && is_in(subvolume.path, part.place)) {
                inside.push_back(subvolume.path);
            }
        }
        std::ranges::sort(inside, {}, &std::string::size);  // what is around another one comes first
        std::vector<std::string> outermost;
        for (const std::string& path : inside) {
            const bool goes_along = std::ranges::any_of(
                outermost, [&](const std::string& around) { return is_in(path, around); });
            if (!goes_along) {
                outermost.push_back(path);
                inner.push_back({.from = part.kept + path.substr(part.place.size()), .to = path});
            }
        }
    }
    return inner;
}

// Where the present system is kept: where alembique looks for it in the system that comes back. That is in
// the subvolume that is mounted at /.snapshots, if there is one; else where this snapshot is; else at the
// top.
std::string keeping_place(const Filesystem& filesystem, const Tree& old_root,
                          const std::vector<Part>& parts) {
    // What is inside the system cannot change places with it.
    const auto is_outside = [&](const std::string& path) {
        return std::ranges::none_of(parts, [&](const Part& part) { return is_in(path, part.place); });
    };
    for (const MountEntry& entry : parse_fstab(old_root.text("/etc/fstab"))) {
        const std::string path = entry.subvolume();
        const bool is_ours =
            entry.target == "/.snapshots" && entry.type == "btrfs" && filesystem.is_source(entry.source);
        if (is_ours && !path.empty() && filesystem.has_subvolume(path) && is_outside(path)) {
            return path + "/" + alembique_directory;
        }
    }
    const std::optional<SnapshotPlace> place = find_place(parts.front().source);
    if (place && place->keeper == Keeper::Alembique && is_outside(place->directory)) {
        return place->directory.substr(0, place->directory.rfind('/'));
    }
    return alembique_directory;
}

std::string next_number(const Tree& top, const std::string& place) {
    constexpr std::uint64_t largest = 1'000'000'000;
    std::uint64_t last = 0;
    for (const std::string& name : top.names(place)) {
        const std::uint64_t number = to_number(name).value_or(0);
        last = number < largest ? std::max(last, number) : last;
    }
    return std::to_string(last + 1);
}

std::string info_text(const std::vector<SnapshotPart>& parts, const System& system, const std::string& why,
                      std::time_t now) {
    std::string text = "time " + std::to_string(now) + "\nwhy " + why + "\n";
    for (const SnapshotPart& part : parts) {
        text += "part " + part.name + " " + part.subvolume + "\n";
    }
    for (const Kernel& kernel : system.kernels) {
        text += kernel.has_modules ? "kernel " + kernel.release + "\n" : "";
    }
    return text;
}

// Are there files of users in the system itself, and not in a subvolume or a partition of their own?
bool has_home_inside(const Tree& root, const std::string& system_path, const std::vector<Inner>& inner) {
    const bool is_mounted =
        std::ranges::contains(parse_fstab(root.text("/etc/fstab")), "/home", &MountEntry::target);
    const bool moves_over = std::ranges::contains(inner, system_path + "/home", &Inner::to);
    return !is_mounted && !moves_over && !root.names("/home").empty();
}

constexpr std::size_t longest_path = 4096;

// A change must not end half way for want of memory. So before the first step there has to be more than all
// of them take: each keeps a few paths.
bool has_room_for(std::size_t subvolumes) {
    constexpr std::size_t in_any_case = 1024UL * 1024;
    constexpr std::size_t paths = 8;
    return has_room(in_any_case + (subvolumes * paths * longest_path));
}

// What has to be done to undo what was done.
class WayBack {
public:
    // `place` is where to look when not everything can be undone.
    explicit WayBack(std::string place) : place_(std::move(place)) {}
    void add(std::function<Status()> step) { steps_.push_back(std::move(step)); }

    // Undoes everything, the last thing first, up to a step that fails: the steps before it count on it. What
    // is removed as a copy would be the system itself, had it not come back to its place. Gives the error
    // with what became of it.
    [[nodiscard]] std::unexpected<std::string> go(const std::string& error) const {
        const bool is_undone =
            std::ranges::all_of(std::views::reverse(steps_),
                                [](const std::function<Status()>& step) { return step().has_value(); });
        return std::unexpected(error + (is_undone ? ". Everything is as it was."
                                                  : ". Not everything could be taken back: look into " +
                                                        harmless(place_) + "."));
    }

private:
    std::string place_;
    std::vector<std::function<Status()>> steps_;
};

// The snapshot in its new directory. Until the exchange it holds the copy that will be the system.
Status prepare(SubvolumeStore& store, const GoingBack& plan, WayBack& way_back) {
    if (const Status made = store.make_directory(plan.directory.substr(0, plan.directory.rfind('/')));
        !made) {
        return made;
    }
    if (const Status made = store.make_new_directory(plan.directory); !made) {
        return made;
    }
    way_back.add([&] { return store.remove_directory(plan.directory); });
    const std::string info = plan.directory + "/info";
    way_back.add([&store, info] { return store.remove_file(info); });
    if (const Status written = store.write_text(plan.directory, "info", plan.info); !written) {
        return written;
    }
    for (const Part& part : plan.parts) {
        if (const Status copied = store.copy(part.source, part.kept); !copied) {
            return copied;
        }
        way_back.add([&] { return store.remove_subvolume(part.kept); });
    }
    return {};
}

Status exchange_parts(SubvolumeStore& store, const GoingBack& plan, WayBack& way_back) {
    for (const Part& part : plan.parts) {
        if (const Status exchanged = store.exchange(part.kept, part.place); !exchanged) {
            return exchanged;
        }
        way_back.add([&] { return store.exchange(part.kept, part.place); });
    }
    const Part& root = plan.parts.front();
    if (const Status handed = store.hand_over_default(root.kept, root.place); !handed) {
        return handed;
    }
    way_back.add([&] { return store.hand_over_default(root.place, root.kept); });
    return {};
}

// Gives what stayed: that is not lost, so it is no reason to undo all the rest.
std::vector<std::string> move_inner(SubvolumeStore& store, const GoingBack& plan, WayBack& way_back) {
    std::vector<std::string> left_behind;
    for (const Inner& inner : plan.inner) {
        if (store.move(inner.from, inner.to)) {
            way_back.add([&] { return store.move(inner.to, inner.from); });
        } else {
            left_behind.push_back(inner.from);
        }
    }
    return left_behind;
}

}  // namespace

Result<GoingBack> plan_going_back(const Filesystem& filesystem, const System& system, const System& snapshot,
                                  std::time_t now) {
    if (!snapshot.problem.empty() || snapshot.find_kernel("") == nullptr) {
        return std::unexpected("the snapshot has no kernel that fits it");
    }
    const Result<Tree> top = Tree::at(filesystem.mounted_at);
    if (!top) {
        return std::unexpected(top.error());
    }
    const std::string& system_path = system.subvolume.path;
    Result<std::vector<Part>> parts = parts_of(filesystem, *top, snapshot, system_path);
    if (!parts) {
        return std::unexpected(parts.error());
    }
    if (const Status right = check_places(filesystem, *parts, system_path); !right) {
        return std::unexpected(right.error());
    }
    const Result<Tree> old_root = top->below("/" + parts->front().source);
    const Result<Tree> root = top->below("/" + system_path);
    if (!old_root || !root) {
        return std::unexpected(old_root ? root.error() : old_root.error());
    }
    const Status right = check_mounts(filesystem, *old_root, *parts).and_then([&] {
        return check_inside(filesystem, *old_root, system_path);
    });
    if (!right) {
        return std::unexpected(right.error());
    }
    GoingBack plan;
    const std::string place = keeping_place(filesystem, *old_root, *parts);
    if (std::ranges::any_of(*parts, [&](const Part& part) { return is_in(place, part.place); })) {
        return std::unexpected("the place for snapshots, " + harmless(place) + ", is a part of the system");
    }
    plan.number = next_number(*top, place);
    plan.directory = place + "/" + plan.number;
    std::vector<SnapshotPart> kept;
    for (Part& part : *parts) {
        const bool is_root = &part == &parts->front();
        const std::string name =
            is_root ? std::string(root_name) : part.source.substr(part.source.rfind('/') + 1);
        part.kept = plan.directory + "/" + name;
        kept.push_back({.name = name, .subvolume = part.place});
    }
    plan.info = info_text(kept, system, "before going back to " + harmless(number_of(snapshot)), now);
    plan.inner = find_inner(filesystem, *parts);
    plan.parts = std::move(*parts);
    plan.takes_home_along = has_home_inside(*root, system_path, plan.inner);
    return plan;
}

Result<std::vector<std::string>> go_back(SubvolumeStore& store, const GoingBack& plan) {
    if (!has_room_for(plan.parts.size() + plan.inner.size())) {
        return std::unexpected("there is not enough memory. Nothing was changed.");
    }
    WayBack way_back(plan.directory);
    const Status done =
        prepare(store, plan, way_back).and_then([&] { return exchange_parts(store, plan, way_back); });
    if (!done) {
        return way_back.go(done.error());
    }
    std::vector<std::string> left_behind = move_inner(store, plan, way_back);
    // Only now, so that all of it comes to the disk together when the power goes.
    if (const Status written = store.write_out(); !written) {
        return way_back.go(written.error());
    }
    return left_behind;
}

Result<Copying> plan_copy(const Filesystem& filesystem, const System& snapshot, const std::string& beside) {
    constexpr int most_attempts = 1000;
    if (!snapshot.problem.empty() || snapshot.find_kernel("") == nullptr) {
        return std::unexpected("the snapshot has no kernel that fits it");
    }
    if (!snapshot.boot_subvolume.empty()) {
        return std::unexpected("its /boot is a subvolume of its own, and the two would share it");
    }
    const Result<Tree> top = Tree::at(filesystem.mounted_at);
    if (!top) {
        return std::unexpected(top.error());
    }
    const std::string base = beside.empty() ? "system" : beside;
    const Result<std::vector<Part>> parts = parts_of(filesystem, *top, snapshot, base);
    if (!parts) {
        return std::unexpected(parts.error());
    }
    const Result<Tree> root = top->below("/" + parts->front().source);
    if (!root) {
        return std::unexpected(root.error());
    }
    // Only the root is copied, so nothing else may be a part of it.
    if (const Status right = check_mounts(filesystem, *root, {}); parts->size() > 1 || !right) {
        return std::unexpected("the system is in several subvolumes, and the two would share the others");
    }
    Copying plan{
        .source = parts->front().source, .target = base + "-from-" + number_of(snapshot), .fstab = {}};
    const std::string wanted = plan.target;
    for (int i = 2; i < most_attempts && filesystem.has_subvolume(plan.target); ++i) {
        plan.target = wanted + "-" + std::to_string(i);
    }
    if (filesystem.has_subvolume(plan.target)) {
        return std::unexpected("there are too many copies of it already");
    }
    if (const Status right = check_inside(filesystem, *root, base); !right) {
        return std::unexpected(right.error());
    }
    const std::string fstab = root->text("/etc/fstab");
    if (std::ranges::contains(parse_fstab(fstab), "/", &MountEntry::target)) {
        plan.fstab = fstab_with_root(fstab, plan.target);
    }
    return plan;
}

Status make_copy(SubvolumeStore& store, const Copying& plan) {
    if (!has_room_for(1 + (plan.fstab.size() / longest_path))) {
        return std::unexpected("there is not enough memory. Nothing was changed.");
    }
    if (const Status copied = store.copy(plan.source, plan.target); !copied) {
        return copied;
    }
    WayBack way_back(plan.target);
    way_back.add([&] { return store.remove_subvolume(plan.target); });
    if (!plan.fstab.empty()) {
        if (const Status written = store.write_text(plan.target, "/etc/fstab", plan.fstab); !written) {
            return way_back.go(written.error());
        }
    }
    if (const Status written = store.write_out(); !written) {
        return way_back.go(written.error());
    }
    return {};
}

}  // namespace boot
