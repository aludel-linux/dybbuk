// Everything that reads foreign data gets damaged data. It may answer whatever it wants, but it must not
// crash or read where it should not: the sanitizers watch. The same seed gives the same data.
#include <algorithm>
#include <random>

#include "check.hpp"
#include "choice.hpp"
#include "handover.hpp"
#include "json.hpp"
#include "kernels.hpp"
#include "keys.hpp"
#include "luks.hpp"
#include "probe.hpp"
#include "samples.hpp"
#include "screen.hpp"
#include "settings.hpp"
#include "snapshots.hpp"
#include "subvolumes.hpp"
#include "text.hpp"

namespace {

using Random = std::mt19937;

std::size_t below(Random& random, std::size_t limit) {
    return std::uniform_int_distribution<std::size_t>(0, limit - 1)(random);
}

// Changes some bytes, and sometimes cuts the end off or doubles a piece.
std::string damage(std::string data, Random& random) {
    for (std::size_t i = below(random, 8) + 1; i > 0 && !data.empty(); --i) {
        data[below(random, data.size())] = static_cast<char>(below(random, 256));
    }
    if (below(random, 4) == 0) {
        data.resize(below(random, data.size() + 1));
    }
    if (below(random, 4) == 0 && !data.empty()) {
        const std::size_t begin = below(random, data.size());
        data.insert(begin, data.substr(begin, below(random, 64)));
    }
    return data;
}

template <typename Read>
void feed(const std::string& sample, int rounds, Read read) {
    Random random(20261225);
    for (int i = 0; i < rounds; ++i) {
        read(damage(sample, random));
    }
    ++test::passed;
}

void read_items(const std::string& data) {
    const auto count = static_cast<std::uint32_t>(data.empty() ? 0 : static_cast<unsigned char>(data[0]) % 5);
    const auto items = boot::parse_items(data, count);
    if (!items) {
        return;
    }
    btrfs_ioctl_search_key key{};
    for (const boot::TreeItem& item : *items) {
        static_cast<void>(boot::parse_root(item));
        static_cast<void>(boot::parse_default(item));
        static_cast<void>(boot::advance_key(key, item));
    }
}

// The sums of a damaged header are wrong, so its settings are fed on their own as well.
void read_encryption(const std::string& data) {
    static_cast<void>(boot::parse_luks(data));
    const auto values = boot::JsonValues::parse(data);
    if (values) {
        static_cast<void>(values->names("segments"));
        static_cast<void>(values->number("segments/0/offset"));
    }
}

void read_settings(const std::string& data) {
    static_cast<void>(boot::ShellVariables::parse(data).get("GRUB_CMDLINE_LINUX"));
    static_cast<void>(boot::argument_value(data, "resume"));
    static_cast<void>(boot::arguments_for_root(data, "uuid", boot::Subvolume{}));
    for (const boot::MountEntry& entry : boot::parse_fstab(data)) {
        static_cast<void>(entry.subvolume());
    }
    static_cast<void>(boot::fstab_with_root(data, "@new"));
    static_cast<void>(boot::parse_info(data));
    static_cast<void>(boot::find_place(data));
}

// Whatever is written there, each line takes exactly 29 of the 30 places and ends with the frame.
void check_frame(std::string_view screen) {
    std::size_t places = 0;
    std::string_view last;
    bool is_first = true;
    const auto end_line = [&] {
        const bool is_edge = last == "│" || last == "┐" || last == "┘" || last == "┤";
        if (!is_first && (places != 29 || !is_edge)) {
            test::check(false, "a line of the frame with " + std::to_string(places) + " places");
        }
        is_first = false;
        places = 0;
    };
    while (!screen.empty()) {
        if (screen.starts_with("\x1b[")) {
            const std::size_t end = screen.find_first_of("Hm");
            if (screen[end] == 'H') {
                end_line();
            }
            screen.remove_prefix(end + 1);
            continue;
        }
        const boot::Letter letter = boot::first_letter(screen);
        if (letter.code < 0x20 || letter.code == 0x7f) {
            test::check(false, "an order for the terminal");
        }
        last = screen.substr(0, letter.length);
        screen.remove_prefix(letter.length);
        ++places;
    }
    end_line();
}

void press_anything(const std::string& data) {
    boot::System system;
    system.name = data.substr(0, 20);
    system.arguments = data;
    system.kernels = {{.release = "1",
                       .image = "x",
                       .initramfs = {},
                       .has_modules = true,
                       .is_backup = false,
                       .loses_firmware = false}};
    const boot::Installation installation{.current = system, .snapshots = {system, system}};
    boot::Menu menu;
    menu.set_installations({installation, installation});
    boot::KeyDecoder decoder;
    for (const boot::KeyPress& press : decoder.feed(data)) {
        static_cast<void>(menu.press(press));
    }
    check_frame(boot::render(boot::layout(menu, {.columns = 30, .lines = 12}), {.columns = 30, .lines = 12}));
}

}  // namespace

int main() {
    const std::string root = samples::root_item('\x21', '\x22', 1000, true);
    feed(samples::tree_item(256, 132, 0, root) + samples::tree_item(257, 144, 5, "abc"), 50000, read_items);
    feed(samples::grub_settings, 50000, read_settings);
    feed("UUID=x /boot btrfs noatime,subvol=/@boot 0 0\n/dev/sda1 / ext4 rw 0 1\n", 50000, read_settings);
    feed("time 1766000000\nwhy a test\npart root @gentoo\npart usr @usr\n", 50000, read_settings);
    feed(".alm-snapshots/3/root", 20000, read_settings);
    feed(samples::tree_item(
             BTRFS_ROOT_TREE_DIR_OBJECTID, BTRFS_DIR_ITEM_KEY, 0,
             std::string(sizeof(btrfs_dir_item) - 3, '\0') + "\x07" + std::string(2, '\0') + "default"),
         50000, read_items);
    feed(samples::kernel_image("6.18.1"), 50000,
         [](const std::string& data) { static_cast<void>(boot::image_release(data)); });
    feed("6.18.1-rc1", 50000,
         [](const std::string& data) { static_cast<void>(boot::compare_releases(data, "6.18.1-rc10")); });
    feed(samples::swap_device("SWAPSPACE2"), 20000,
         [](const std::string& data) { static_cast<void>(boot::recognize(data)); });
    feed(samples::btrfs_device('\x11', "DATA", 1), 5000,
         [](const std::string& data) { static_cast<void>(boot::recognize(data)); });
    feed("a\n6.18\n", 20000, [](const std::string& data) { static_cast<void>(boot::parse_choice(data)); });
    feed("\x1b[A\x1b[B\x1b[Ce text\x1b[D\x1b[3~\r\x1b[C\x1b[Bk\x7f\x7fy", 20000, press_anything);
    feed(
        "ż\u65e5\u672c\U0001f600e\u0301\u00a0\u200b\xc2\x9b"
        "2J a:b",
        20000, press_anything);
    feed(samples::luks1_header(), 50000, read_encryption);
    feed(samples::luks2_settings, 50000, read_encryption);
    feed(samples::luks2_settings, 20000,
         [](const std::string& data) { read_encryption(samples::luks2_header(data)); });
    return test::summary();
}
