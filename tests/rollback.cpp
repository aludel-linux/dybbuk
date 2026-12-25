// Going back and copies: the plan from a directory that looks like a file system, and the steps on a store
// that is only in memory, where every step can fail and the power can go after each of them.
#include "rollback.hpp"

#include <algorithm>

#include "check.hpp"
#include "memory_store.hpp"
#include "scratch.hpp"

using samples::filesystem;
using samples::MemoryStore;
using samples::Scratch;
using samples::State;
using samples::subvolume;
using samples::uuid;
using test::check;
using test::same;

namespace {

// @gentoo with its snapshot 3 by alembique, and 8 by Snapper inside. `place` is where alembique keeps them.
struct Sample {
    Scratch scratch;
    boot::Filesystem disk;
    std::vector<boot::Installation> systems;
    std::string place;

    explicit Sample(const std::string& fstab = "", const std::string& info = "",
                    const std::string& where = ".alm-snapshots")
        : place(where) {
        for (const std::string& path : {std::string("@gentoo"), place + "/3/root", place + "/3/boot-root",
                                        std::string("@gentoo/.snapshots/8/snapshot")}) {
            scratch.add_system(path, "Gentoo", "6.18.2");
            scratch.write(path + "/etc/fstab", fstab);
        }
        scratch.write(place + "/3/info", "time 86400\nwhy before an update\n" + info);
        scratch.write(place + "/3/usr/bin/x", "x");
        scratch.write("@usr/bin/x", "x");
        disk = filesystem(
            scratch, {subvolume(256, "@gentoo", "g"), subvolume(260, place + "/3/root", "r", "g", true, 10),
                      subvolume(261, place + "/3/boot-root", "b", "r", false, 11),
                      subvolume(262, "@gentoo/.snapshots/8/snapshot", "s", "g", true, 20),
                      subvolume(263, "@gentoo/.snapshots", "i"), subvolume(264, "@usr", "u"),
                      subvolume(265, place + "/3/usr", "v", "u", true, 10)});
        if (place != ".alm-snapshots") {
            disk.subvolumes.push_back(subvolume(270, "@snapshots", "p"));
        }
        systems = boot::find_installations(disk);
    }
    [[nodiscard]] const boot::System& snapshot(const std::string& path) const {
        const auto& all = systems.front().snapshots;
        return *std::ranges::find(all, path,
                                  [](const boot::System& system) { return system.subvolume.path; });
    }
    [[nodiscard]] boot::Result<boot::GoingBack> plan(const std::string& path) const {
        return boot::plan_going_back(disk, systems.front().current, snapshot(path), 1000);
    }
    [[nodiscard]] State state() const {
        State state{.subvolumes = {}, .directories = {place}, .files = {}, .standard = "@gentoo"};
        for (const boot::Subvolume& one : disk.subvolumes) {
            state.subvolumes[one.path] = one.path;
        }
        return state;
    }
};

const std::string own_place = "@snapshots/.alm-snapshots";
const std::string startable = ".alm-snapshots/3/boot-root";
const std::string by_snapper = "@gentoo/.snapshots/8/snapshot";
const std::string with_usr =
    "UUID=" + uuid + " / btrfs subvol=@gentoo 0 0\nUUID=" + uuid + " /usr btrfs subvol=/@usr 0 0\n";
const std::string two_parts = "part root @gentoo\npart usr @usr\n";

void test_plan() {
    const Sample sample;
    const auto plan = sample.plan(startable);
    check(plan.has_value(), plan ? "" : plan.error());
    same(plan->directory, ".alm-snapshots/4", "the next number");
    same(plan->info, "time 1000\nwhy before going back to 3\npart root @gentoo\nkernel 6.18.2\n",
         "as alembique writes it");
    check(plan->parts.size() == 1, "one part");
    same(plan->parts[0].source, ".alm-snapshots/3/root", "the untouched one, not the copy that was started");
    same(plan->parts[0].kept, ".alm-snapshots/4/root", "the present one");
    check(plan->inner.size() == 1, "only the outermost one inside");
    same(plan->inner[0].from + " " + plan->inner[0].to, ".alm-snapshots/4/root/.snapshots @gentoo/.snapshots",
         "and it moves over");
    check(!plan->takes_home_along, "no files of users");
    same(sample.plan(by_snapper)->parts[0].source, by_snapper, "one by Snapper");
    sample.scratch.write("@gentoo/home/me/file", "x");
    check(sample.plan(startable)->takes_home_along, "files of users");
}

const std::string with_place = "UUID=" + uuid + " / btrfs subvol=@gentoo 0 0\nUUID=" + uuid +
                               " /.snapshots btrfs subvol=/@snapshots 0 0\n";

// The present system has to go where alembique will look for it.
void test_keeping_place() {
    const auto place = [](const Sample& sample, const std::string& path) {
        const auto plan = sample.plan(path);
        return plan ? plan->directory + " " + plan->parts[0].kept : plan.error();
    };
    const std::string own = own_place + "/4 " + own_place + "/4/root";
    const std::string top = ".alm-snapshots/4 .alm-snapshots/4/root";
    same(place(Sample(with_place, "", own_place), own_place + "/3/boot-root"), own, "mounted at /.snapshots");
    same(place(Sample(with_place, "", own_place), by_snapper), own, "also for one by Snapper");
    same(place(Sample("", "", own_place), own_place + "/3/boot-root"), own, "beside the snapshot itself");
    same(place(Sample("", "", own_place), by_snapper), ".alm-snapshots/1 .alm-snapshots/1/root",
         "at the top when nobody says another place");
    same(place(Sample(with_place), startable), top, "the subvolume of the fstab is not there");
    same(place(Sample("UUID=" + uuid + " /.snapshots btrfs subvol=@gentoo/.snapshots 0 0\n"), startable), top,
         "never inside the system that is exchanged");
    same(place(Sample("UUID=ABCD /.snapshots btrfs subvol=@usr 0 0\n"), startable), top, "another disk");
}

void refuses(const Sample& sample, std::string_view why) {
    const auto plan = sample.plan(startable);
    same(plan ? "it does not refuse" : plan.error(), why, "refuses");
}

void test_refusals() {
    refuses(Sample(with_usr), "its /usr is not in the snapshot");
    refuses(Sample("UUID=ABCD /usr ext4 defaults 0 0\n"), "its /usr is not in the snapshot");
    refuses(Sample("UUID=ABCD /usr/ ext4 defaults 0 0\n"), "its /usr is not in the snapshot");
    refuses(Sample("", "part usr @gentoo\n"), "the snapshot is not complete: root is missing");
    refuses(Sample("UUID=ABCD /usr ext4\n"), "its /usr is not in the snapshot");
    refuses(Sample("", "part root @gentoo\npart usr @gentoo\n"),
            "what is written about the snapshot names @gentoo twice");
    refuses(Sample("UUID=" + uuid + " / btrfs subvolid=256 0 0\n"),
            "its /etc/fstab names a subvolume by its number (subvolid=); use subvol=");
    refuses(Sample("", "part root @other\n"), "the snapshot was made of @other");
    refuses(Sample("", "part root @gentoo\npart etc @gone\n"),
            "the snapshot is not complete: etc is missing");
    refuses(Sample("", "part root @gentoo\npart ../../x @usr\n"),
            "the snapshot is not complete: ../../x is missing");
    refuses(Sample("", "part root @gentoo\npart usr @gone\n"), "the subvolume @gone is not there any more");
    refuses(Sample("", "part root @gentoo\npart usr @gentoo/usr\n"),
            "the subvolume @gentoo/usr is not there any more");
    refuses(Sample("", "part root @gentoo\npart usr @gentoo/.snapshots\n"),
            "@gentoo/.snapshots is inside another part of the system");
    check(Sample(with_usr, two_parts).plan(startable).has_value(), "/usr in the snapshot");
    check(Sample("UUID=ABCD /var ext4 defaults 0 0\n").plan(startable).error() ==
              "its /var is not in the snapshot",
          "the list of packages is elsewhere");
    const Sample listed("UUID=ABCD /var ext4 defaults 0 0\n");
    listed.scratch.write(".alm-snapshots/3/root/usr/lib/sysimage/rpm/db", "x");
    check(listed.plan(startable).has_value(), "/var elsewhere, the list of packages here");
    boot::System broken = Sample().snapshot(startable);
    broken.kernels.clear();
    const Sample sample;
    check(!boot::plan_going_back(sample.disk, sample.systems.front().current, broken, 1), "no kernel");
}

// Every part of the system is there as a whole, all old or all new.
bool is_whole(const State& state, const boot::GoingBack& plan) {
    return std::ranges::all_of(plan.parts, [&](const auto& part) {
        const auto found = state.subvolumes.find(part.place);
        return found != state.subvolumes.end() &&
               (found->second == part.place || found->second == "copy of " + part.source);
    });
}

void test_going_back(const Sample& sample) {
    constexpr int more_than_all_steps = 40;
    const auto plan = sample.plan(sample.place + "/3/boot-root");
    check(plan.has_value(), plan ? "" : plan.error());
    MemoryStore store(sample.state());
    const auto left_behind = boot::go_back(store, *plan);
    check(left_behind && left_behind->empty(), "it goes back");
    const State& after = store.state();
    for (const auto& part : plan->parts) {
        same(after.subvolumes.at(part.place), "copy of " + part.source, "the old one is the system");
        same(after.subvolumes.at(part.kept), part.place, "the present one is kept");
    }
    check(after.subvolumes.contains("@gentoo/.snapshots/8/snapshot") ||
              after.subvolumes.contains("@gentoo/.snapshots"),
          "what was inside is inside");
    same(after.standard, "copy of " + sample.place + "/3/root", "the default went along");
    check(after.files.contains(sample.place + "/4/info"), "it says what it is");
    check(std::ranges::all_of(store.history(), [&](const State& state) { return is_whole(state, *plan); }),
          "whole after every step");
    int failures = 0;
    for (int step = 1; step < more_than_all_steps; ++step) {
        MemoryStore failing(sample.state());
        failing.fail_at(step);
        const auto result = boot::go_back(failing, *plan);
        if (result) {
            continue;
        }
        ++failures;
        check(failing.state() == sample.state(), "step " + std::to_string(step) + " is taken back");
        check(result.error().ends_with("Everything is as it was."), "and it says so");
        check(is_whole(failing.state(), *plan), "and the system is whole");
    }
    check(failures >= 7, "the steps did fail");
}

// A full disk lets a step fail, and then the way back too. The present system must never be what is removed.
void test_two_failures(const Sample& sample) {
    constexpr int more_than_all_steps = 40;
    const auto plan = sample.plan(sample.place + "/3/boot-root");
    check(plan.has_value(), plan ? "" : plan.error());
    for (int first = 1; first < more_than_all_steps; ++first) {
        for (int second = first + 1; second < more_than_all_steps; ++second) {
            MemoryStore store(sample.state());
            store.fail_at(first, second);
            const auto result = boot::go_back(store, *plan);
            const State& after = store.state();
            const bool is_kept = std::ranges::all_of(plan->parts, [&](const auto& part) {
                const auto holds = [&](const std::string& path) {
                    const auto found = after.subvolumes.find(path);
                    return found != after.subvolumes.end() && found->second == part.place;
                };
                return after.subvolumes.contains(part.place) && (holds(part.place) || holds(part.kept));
            });
            check(is_kept, "nothing is lost when " + std::to_string(first) + " and " +
                               std::to_string(second) + " fail");
            check(result || after == sample.state() || result.error().contains("Not everything"),
                  "and it says what became of it");
        }
    }
}

void test_broken_default(const Sample& sample) {
    MemoryStore store(sample.state());
    store.break_default();
    const auto result = boot::go_back(store, *sample.plan(startable));
    check(!result && store.state() == sample.state(), "a step that always fails has nothing to be undone");
}

void test_inner_that_stays() {
    const Sample sample;
    const auto plan = sample.plan(startable);
    constexpr int step_of_the_move = 7;
    MemoryStore store(sample.state());
    store.fail_at(step_of_the_move);
    const auto left_behind = boot::go_back(store, *plan);
    check(left_behind && *left_behind == std::vector<std::string>{".alm-snapshots/4/root/.snapshots"},
          "it is told, not undone");
}

void test_copy() {
    const Sample sample("UUID=" + uuid + " / btrfs subvol=@gentoo,noatime 0 0\n");
    const boot::System& snapshot = sample.snapshot(startable);
    auto plan = boot::plan_copy(sample.disk, snapshot, "@gentoo");
    check(plan.has_value(), plan ? "" : plan.error());
    same(plan->source + " " + plan->target, ".alm-snapshots/3/root @gentoo-from-3", "beside the system");
    same(plan->fstab, "UUID=" + uuid + " / btrfs noatime,subvol=/@gentoo-from-3 0 0\n", "it names itself");
    same(boot::plan_copy(sample.disk, sample.snapshot(by_snapper), "")->target, "system-from-8",
         "without its system");
    for (int step = 1; step <= 3; ++step) {
        MemoryStore store(sample.state());
        store.fail_at(step);
        check(!boot::make_copy(store, *plan) && store.state().subvolumes == sample.state().subvolumes,
              "a failed copy leaves nothing");
    }
    boot::Filesystem disk = sample.disk;
    disk.subvolumes.push_back(subvolume(270, "@gentoo-from-3"));
    same(boot::plan_copy(disk, snapshot, "@gentoo")->target, "@gentoo-from-3-2", "the second one");
    const Sample split(with_usr, two_parts);
    check(!boot::plan_copy(split.disk, split.snapshot(startable), "@gentoo"), "not of several parts");
}

}  // namespace

int main() {
    test_plan();
    test_keeping_place();
    test_refusals();
    test_going_back(Sample());
    test_going_back(Sample(with_usr, two_parts));
    test_going_back(Sample(with_place, "", own_place));
    test_two_failures(Sample());
    test_broken_default(Sample());
    test_two_failures(Sample(with_usr, two_parts));
    test_two_failures(Sample(with_place, "", own_place));
    test_inner_that_stays();
    test_copy();
    return test::summary();
}
