// Memory runs out: at every single request in turn, and at every amount. Nothing may be lost by it, nothing
// may be left half done, and what is done again and again may not take more each time.
#include "memory.hpp"

#include <malloc.h>

#include <array>
#include <atomic>
#include <functional>
#include <limits>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "argon2.hpp"
#include "check.hpp"
#include "handover.hpp"
#include "hash.hpp"
#include "keys.hpp"
#include "luks.hpp"
#include "memory_store.hpp"
#include "rollback.hpp"
#include "samples.hpp"
#include "scratch.hpp"
#include "screen.hpp"
#include "settings.hpp"
#include "subvolumes.hpp"

namespace {

// What the program has, and when it gets no more. Every request of the program comes through here.
struct Supply {
    std::atomic<bool> is_watched = false;
    std::atomic<long> requests = 0;
    std::atomic<long> failing = -1;  // the number of the request that gets nothing
    std::atomic<std::size_t> taken = 0;
    std::atomic<std::size_t> most = std::numeric_limits<std::size_t>::max();
};
Supply supply;

}  // namespace

// NOLINTBEGIN: the linker puts these in the place of malloc and free
extern "C" void* __real_malloc(std::size_t size);
extern "C" void __real_free(void* memory);
extern "C" void* __wrap_malloc(std::size_t size) {
    if (supply.is_watched && (++supply.requests == supply.failing || supply.taken + size > supply.most)) {
        return nullptr;
    }
    void* const memory = __real_malloc(size);
    supply.taken += ::malloc_usable_size(memory);
    return memory;
}
extern "C" void __wrap_free(void* memory) {
    supply.taken -= ::malloc_usable_size(memory);
    __real_free(memory);
}
// NOLINTEND

namespace {

using samples::filesystem;
using samples::subvolume;
using test::check;

// Gives what it found as a text, so that two runs can be compared.
using Work = std::function<std::string()>;

// Each request fails once. Then the program says so in one way or another, has given back all that it took,
// and does the same work rightly afterwards.
void fail_each_request(const std::string& name, const Work& work) {
    const std::string wanted = work();
    const std::size_t before = supply.taken;
    supply.requests = 0;
    supply.is_watched = true;
    static_cast<void>(work());
    supply.is_watched = false;
    const long all = supply.requests;
    const bool is_given_back = supply.taken == before;  // before the text below takes some
    check(is_given_back, name + ": what it took is given back");
    int bad = 0;
    for (long i = 1; i <= all; ++i) {
        supply.requests = 0;
        supply.failing = i;
        supply.is_watched = true;
        try {
            static_cast<void>(work());
        } catch (const std::bad_alloc&) {
            supply.is_watched = false;
        }
        supply.is_watched = false;
        supply.failing = -1;
        bad += supply.taken == before ? 0 : 1;
    }
    check(bad == 0, name + ": " + std::to_string(bad) + " of " + std::to_string(all) + " leave memory taken");
    check(all > 0 && work() == wanted, name + ": right again afterwards");
    std::println("{}: {} requests, each failed once", name, all);
}

std::string read_list() {
    std::string bytes;
    constexpr std::uint32_t count = 20;
    for (std::uint32_t i = 0; i < count; ++i) {
        bytes += samples::tree_item(256 + i, BTRFS_ROOT_ITEM_KEY, 0, samples::root_item('a', 'b', i, true));
    }
    std::string found;
    for (const boot::TreeItem& item :
         boot::parse_items(bytes, count).value_or(std::vector<boot::TreeItem>())) {
        found += boot::parse_root(item).uuid;
    }
    return found;
}

std::string read_headers() {
    const auto second = boot::parse_luks(samples::luks2_header());
    const auto first = boot::parse_luks(samples::luks1_header());
    return second && first ? second->slots.front().making.type + first->cipher : "";
}

std::string make_keys() {
    constexpr boot::Argon2Cost cost{.passes = 2, .memory = 64, .lanes = 2};
    const auto one = boot::argon2(boot::Argon2Kind::Id, cost, "password", "somesalt", 32);
    const auto other = boot::pbkdf2(boot::HashKind::Sha256, "password", "salt", 10, 40);
    return std::string(one ? one->view() : "") + std::string(other.view());
}

// A system with a snapshot, read from files, shown and used in every way that takes no disk.
struct Computer {
    samples::Scratch scratch;
    boot::Filesystem disk;

    Computer() {
        for (const std::string path : {"@gentoo", ".alm-snapshots/3/root"}) {
            scratch.add_system(path, "Gentoo", "6.18.2");
            scratch.write(path + "/etc/fstab", "UUID=" + samples::uuid + " / btrfs subvol=@gentoo 0 0\n");
        }
        scratch.write(".alm-snapshots/3/info", "time 1766000000\nwhy a test\npart root @gentoo\n");
        disk = filesystem(scratch, {subvolume(256, "@gentoo", "g"), subvolume(257, "@gentoo/.cache", "c"),
                                    subvolume(260, ".alm-snapshots/3/root", "r", "g", true, 10)});
    }
    [[nodiscard]] std::string look() const {
        const std::vector<boot::Installation> systems = boot::find_installations(disk);
        const auto plan =
            boot::plan_going_back(disk, systems.at(0).current, systems.at(0).snapshots.at(0), 1);
        const auto copy = boot::plan_copy(disk, systems.at(0).snapshots.at(0), "@gentoo");
        return plan && copy ? plan->info + copy->target + copy->fstab : "";
    }
    [[nodiscard]] std::string show() const {
        boot::Menu menu;
        menu.set_installations(boot::find_installations(disk));
        menu.set_notes({"a note"});
        boot::KeyDecoder decoder;
        for (const boot::KeyPress& key : decoder.feed("\x1b[C\x1b[Bke more\r")) {
            static_cast<void>(menu.press(key));
        }
        constexpr boot::ScreenSize size{.columns = 80, .lines = 24};
        return boot::render(boot::layout(menu, size), size);
    }
    [[nodiscard]] std::string hand_over() const {
        std::vector<boot::Vault::Disk> disks;
        disks.push_back({.uuid = samples::uuid, .name = "one", .password = boot::Secret("secret")});
        const boot::Vault vault(std::move(disks));
        const auto root = boot::Tree::at(scratch.path() + "/@gentoo");
        return root ? std::string(boot::make_handover(vault, {samples::uuid}, *root, "quiet").view()) : "";
    }
};

// The store does its steps outside of what is watched; but each takes some memory as the real one does.
class ThirstyStore final : public boot::SubvolumeStore {
public:
    explicit ThirstyStore(samples::MemoryStore& store) : store_(store) {}
    boot::Status make_directory(const std::string& path) override {
        return step(path, [&] { return store_.make_directory(path); });
    }
    boot::Status make_new_directory(const std::string& path) override {
        return step(path, [&] { return store_.make_new_directory(path); });
    }
    boot::Status remove_directory(const std::string& path) override {
        return step(path, [&] { return store_.remove_directory(path); });
    }
    boot::Status write_text(const std::string& tree, const std::string& path,
                            std::string_view text) override {
        return step(tree, [&] { return store_.write_text(tree, path, text); });
    }
    boot::Status remove_file(const std::string& path) override {
        return step(path, [&] { return store_.remove_file(path); });
    }
    boot::Status copy(const std::string& source, const std::string& target) override {
        return step(target, [&] { return store_.copy(source, target); });
    }
    boot::Status remove_subvolume(const std::string& path) override {
        return step(path, [&] { return store_.remove_subvolume(path); });
    }
    boot::Status exchange(const std::string& left, const std::string& right) override {
        return step(left, [&] { return store_.exchange(left, right); });
    }
    boot::Status move(const std::string& from, const std::string& to) override {
        return step(from, [&] { return store_.move(from, to); });
    }
    boot::Status hand_over_default(const std::string& before, const std::string& now) override {
        return step(before, [&] { return store_.hand_over_default(before, now); });
    }
    boot::Status write_out() override {
        return step("", [&] { return store_.write_out(); });
    }

private:
    template <typename Do>
    boot::Status step(const std::string& path, Do change) {
        const std::vector<std::string> as_the_real_one(6, "/" + path);
        const std::size_t before = supply.taken;
        supply.is_watched = false;
        boot::Status done = change();
        supply.most += supply.taken - before;  // what the state has grown is not of the program
        supply.is_watched = true;
        return done;
    }
    samples::MemoryStore& store_;
};

// The plan of a system in three parts with many subvolumes inside, all with long names.
struct Change {
    boot::GoingBack plan;
    samples::State before;

    explicit Change(std::size_t inner) {
        const std::string longest(3000, 'n');
        plan.number = "4";
        plan.directory = ".alm-snapshots/4";
        plan.info = std::string(1000, 'i');
        before.directories = {".alm-snapshots"};
        before.standard = "@gentoo";
        for (const std::string name : {"@gentoo", "@usr", "@etc"}) {
            plan.parts.push_back(
                {.source = ".alm-snapshots/3/" + name, .place = name, .kept = plan.directory + "/" + name});
            before.subvolumes[name] = name;
            before.subvolumes[".alm-snapshots/3/" + name] = "old " + name;
        }
        for (std::size_t i = 0; i < inner; ++i) {
            const std::string name = longest + std::to_string(i);
            plan.inner.push_back({.from = plan.directory + "/@gentoo/" + name, .to = "@gentoo/" + name});
            before.subvolumes["@gentoo/" + name] = "inner";
        }
    }
};

struct Outcome {
    int refused = 0;
    int done = 0;
    int half = 0;
};

// With so much memory and no more: is all of it done, or nothing?
template <typename Do>
void try_with(std::size_t most, const samples::State& before, const samples::State& wanted, Outcome& outcome,
              Do change) {
    samples::MemoryStore store(before);
    ThirstyStore thirsty(store);
    supply.most = supply.taken + most;
    supply.is_watched = true;
    try {
        change(thirsty);
    } catch (const std::bad_alloc&) {
        supply.is_watched = false;
    }
    supply.is_watched = false;
    supply.most = std::numeric_limits<std::size_t>::max();
    ++(store.state() == before ? outcome.refused : store.state() == wanted ? outcome.done : outcome.half);
}

template <typename Do>
void change_with_every_amount(const std::string& name, const samples::State& before, std::size_t room,
                              Do change) {
    samples::MemoryStore free(before);
    change(free);
    Outcome outcome;
    constexpr std::size_t near = 96UL * 1024;
    for (std::size_t most = 0; most < near; most += 256) {
        try_with(most, before, free.state(), outcome, change);
        try_with(room - (near / 2) + most, before, free.state(), outcome, change);
    }
    for (std::size_t most = near; most < 2 * room; most += room / 64) {
        try_with(most, before, free.state(), outcome, change);
    }
    check(outcome.half == 0, name + ": " + std::to_string(outcome.half) + " times it was left half done");
    check(outcome.refused > 0 && outcome.done > 0, name + ": both ways were seen");
    std::println("{}: {} refused, {} done, {} half", name, outcome.refused, outcome.done, outcome.half);
}

void test_changes() {
    constexpr std::size_t in_any_case = 1024UL * 1024;
    constexpr std::size_t for_each = 32UL * 1024;
    for (const std::size_t inner : {0U, 40U}) {
        const Change change(inner);
        change_with_every_amount("going back with " + std::to_string(inner) + " inside", change.before,
                                 in_any_case + ((3 + inner) * for_each), [&](boot::SubvolumeStore& store) {
                                     static_cast<void>(boot::go_back(store, change.plan));
                                 });
    }
    const Change change(0);
    const boot::Copying copy{
        .source = ".alm-snapshots/3/@gentoo", .target = "@new", .fstab = std::string(5000, 'f')};
    change_with_every_amount(
        "a copy", change.before, in_any_case + (2 * for_each),
        [&](boot::SubvolumeStore& store) { static_cast<void>(boot::make_copy(store, copy)); });
}

}  // namespace

int main() {
    const Computer computer;
    const std::array<std::pair<const char*, Work>, 6> works = {
        {{"the list of subvolumes", read_list},
         {"encrypted headers", read_headers},
         {"keys", make_keys},
         {"systems and plans", [&] { return computer.look(); }},
         {"the menu", [&] { return computer.show(); }},
         {"passwords for the next kernel", [&] { return computer.hand_over(); }}}};
    for (const auto& [name, work] : works) {
        fail_each_request(name, work);
        const std::size_t before = supply.taken;
        constexpr int rounds = 300;
        for (int i = 0; i < rounds; ++i) {
            static_cast<void>(work());
        }
        const bool is_the_same = supply.taken == before;
        check(is_the_same, std::string(name) + ": takes no more after 300 times");
    }
    test_changes();
    supply.most = supply.taken + 1000;
    supply.is_watched = true;
    const bool has_little = boot::has_room(500);
    const bool has_much = boot::has_room(2000);
    supply.is_watched = false;
    check(has_little && !has_much, "it is told rightly whether there is room");
    return test::summary();
}
