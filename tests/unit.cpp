#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>

#include "check.hpp"
#include "choice.hpp"
#include "handover.hpp"
#include "keys.hpp"
#include "luks.hpp"
#include "menu.hpp"
#include "samples.hpp"
#include "scratch.hpp"
#include "screen.hpp"
#include "settings.hpp"
#include "snapshots.hpp"
#include "systems.hpp"
#include "text.hpp"

using namespace std::string_literals;
using boot::Action;
using boot::Key;
using samples::filesystem;
using samples::Scratch;
using samples::subvolume;
using samples::uuid;
using test::check;
using test::same;

namespace {

void test_text() {
    check(boot::words("  a\tb  c ").size() == 3, "words");
    check(boot::words("").empty(), "no words");
    check(boot::split("a,,b", ',').size() == 3 && boot::split("", ',').size() == 1,
          "split keeps what is empty");
    check(!boot::read_little<std::uint32_t>("abc", 0) && !boot::read_little<std::uint8_t>("abc", 3),
          "no reading behind the end");
    check(!boot::read_little<std::uint32_t>("abcdef", static_cast<std::size_t>(-2)),
          "an offset that overflows");
    check(boot::read_little<std::uint16_t>("\x01\x02", 0) == 0x0201, "little endian");
    check(boot::to_number("42") == 42 && !boot::to_number("4x") && !boot::to_number("") &&
              !boot::to_number("99999999999999999999999"),
          "numbers");
    same(boot::harmless("a\x1b[2Jb"), "a?[2Jb", "no sequences for the terminal");
    same(boot::harmless("a\xc2\x9b"
                        "2Jb\x7f\n"),
         "a?2Jb??", "nor those that begin with one character");
    same(boot::harmless("a\xe2\x80\xae"
                        "b\xef\xbb\xbf"),
         "a?b?", "nothing that turns the text around");
    same(boot::harmless("żół", 5), "żó", "no half of a character");
    check(boot::first_letter("ż").code == 0x17c && boot::first_letter("😀").length == 4, "letters");
    for (const std::string_view wrong : {"\xff", "\xc3", "\xc3(", "\xc0\x80", "\xed\xa0\x80", "\x80",
                                         "\xf4\x90\x80\x80", "\xf8\x88\x80\x80\x80"}) {
        check(boot::first_letter(wrong).code == 0 && boot::first_letter(wrong).length == 1, "no letter");
    }
    same(boot::uuid_text(std::string(16, '\x11')), uuid, "uuid");
    check(boot::uuid_text(std::string(16, '\0')).empty() && boot::uuid_text("short").empty(), "no uuid");
}

void test_probe() {
    const boot::Content content = boot::recognize(samples::btrfs_device('\x11', "DATA", 2));
    check(content.kind == boot::ContentKind::Btrfs && content.device_count == 2, "btrfs");
    same(content.uuid, uuid, "its uuid");
    same(content.label, "DATA", "its label");
    check(boot::recognize(samples::swap_device("SWAPSPACE2")).kind == boot::ContentKind::Swap, "swap");
    check(boot::recognize(samples::swap_device("S1SUSPEND")).kind == boot::ContentKind::HibernatedSwap,
          "hibernated");
    check(boot::recognize("LUKS\xba\xbe"s + std::string(500, '\0')).kind == boot::ContentKind::Luks, "LUKS");
    std::string second = std::string(0x4000, '\0') + "SKUL\xba\xbe" + std::string(162, '\0') + "a-uuid";
    check(boot::recognize(second).kind == boot::ContentKind::Luks, "LUKS, only the second header is left");
    same(boot::recognize(second).uuid, "a-uuid", "and its UUID");
    second.replace(0x438, 2, "\x53\xef");
    check(boot::recognize(second).kind == boot::ContentKind::Other, "ext4 made on an old encrypted disk");
    check(boot::recognize("").kind == boot::ContentKind::Other, "nothing");
}

void test_subvolumes() {
    const std::string root = samples::root_item('\x21', '\x22', 1000, true);
    const std::string buffer = samples::tree_item(256, BTRFS_ROOT_ITEM_KEY, 0, root) +
                               samples::tree_item(257, BTRFS_ROOT_BACKREF_KEY, 5, "x");
    const auto items = boot::parse_items(buffer, 2);
    check(items && items->size() == 2 && items->at(1).object == 257 && items->at(1).data == "x", "items");
    check(!boot::parse_items(buffer, 3), "one item too many");
    check(!boot::parse_items(std::string_view(buffer).substr(0, buffer.size() - 1), 2), "cut off");
    const boot::Subvolume parsed = boot::parse_root(items->at(0));
    check(parsed.read_only && parsed.created == 1000 && parsed.id == 256, "a root item");
    check(parsed.uuid.starts_with("21212121-") && parsed.parent_uuid.starts_with("22222222-"), "its uuids");
    std::string old = root;
    samples::put<std::uint64_t>(old, offsetof(btrfs_root_item, generation_v2), 6);
    check(boot::parse_root({.object = 256, .offset = 0, .type = 0, .data = old}).uuid.empty(),
          "written by an older kernel");

    btrfs_ioctl_search_key key{};
    check(boot::advance_key(key, {.object = 5, .offset = 6, .type = 132, .data = {}}) && key.min_offset == 7,
          "next offset");
    check(boot::advance_key(key, {.object = 5, .offset = ~0ULL, .type = 132, .data = {}}) &&
              key.min_type == 133 && key.min_offset == 0,
          "next type");
    check(boot::advance_key(key, {.object = 5, .offset = ~0ULL, .type = 255, .data = {}}) &&
              key.min_objectid == 6,
          "next object");
    check(!boot::advance_key(key, {.object = ~0ULL, .offset = ~0ULL, .type = 255, .data = {}}), "the end");
}

void test_default_subvolume() {
    std::string data(sizeof(btrfs_dir_item), '\0');
    samples::put<std::uint64_t>(data, 0, 300);
    samples::put<std::uint16_t>(data, offsetof(btrfs_dir_item, name_len), 7);
    data += "default";
    boot::TreeItem item{};
    item.object = BTRFS_ROOT_TREE_DIR_OBJECTID;
    item.type = BTRFS_DIR_ITEM_KEY;
    item.data = data;
    check(boot::parse_default(item) == 300, "the default subvolume");
    item.data = std::string_view(data).substr(0, data.size() - 1);
    check(!boot::parse_default(item), "cut off");
    item.data = "";
    check(!boot::parse_default(item), "nothing");
}

void test_shell_variables() {
    const auto grub = boot::ShellVariables::parse(samples::grub_settings);
    same(grub.get("GRUB_CMDLINE_LINUX_DEFAULT"), "quiet splash rw resume=UUID=aa resume_offset=42",
         "variables and +=");
    same(grub.get("GRUB_DISTRIBUTOR"), "", "commands are not run");
    const auto value = [](const std::string& text) { return boot::ShellVariables::parse(text).get("A"); };
    same(value("A=b # c"), "b", "a comment");
    same(value("A='$B \\n'"), "$B \\n", "single quotes");
    same(value("A=\"a\\\"b\\c\""), "a\"b\\c", "a backslash between double quotes");
    same(value("B=1\nexport A=\"${B}2\""), "12", "braces and export");
    same(value("A=\"`id`\""), "", "a command, the old way");
    same(value("A=1\nA"), "1", "a line that is none");
    same(value("A=\"${B"), "", "not closed");
}

void test_arguments() {
    const boot::Subvolume root = subvolume(300, "@gentoo");
    same(boot::arguments_for_root("root=/dev/sda1 rootflags=subvol=@old,compress=zstd quiet rw", uuid, root),
         "root=UUID=" + uuid + " rootfstype=btrfs rootflags=compress=zstd,subvol=/@gentoo rw quiet",
         "root is replaced");
    same(boot::arguments_for_root("", uuid, subvolume(301, "with space")),
         "root=UUID=" + uuid + " rootfstype=btrfs rootflags=subvolid=301 ro",
         "a name that cannot be written");
    same(boot::arguments_for_root("rw", uuid, subvolume(5, "", "", "", true)),
         "root=UUID=" + uuid + " rootfstype=btrfs rootflags=subvolid=5 ro", "read-only, and the top");
    same(boot::argument_value("a=1 dyndbg=\"file x +p\" a=2", "a"), "2", "the last one counts");
    check(boot::split_arguments("x dyndbg=\"file x +p\" y").size() == 3, "quotes");
    const auto entries = boot::parse_fstab("# no\nUUID=x /boot btrfs noatime,subvol=/@boot 0 0\nbad line\n");
    check(entries.size() == 1 && entries[0].subvolume() == "@boot", "fstab");
}

void test_fstab() {
    const std::string text =
        "# mine\nUUID=aa / btrfs noatime,subvolid=256,subvol=/@a 0 1\n\nUUID=aa /home btrfs subvol=@home 0 "
        "0\n";
    same(boot::fstab_with_root(text, "@b"),
         "# mine\nUUID=aa / btrfs noatime,subvol=/@b 0 0\n\nUUID=aa /home btrfs subvol=@home 0 0\n",
         "only the root");
    check(boot::parse_fstab(text)[0].is_by_number() && !boot::parse_fstab(text)[1].is_by_number(),
          "by number");
}

void test_releases() {
    const std::vector<std::string> order = {"6.9.1",  "6.10-rc1", "6.10", "6.10-gentoo",
                                            "6.10.1", "6.10.02",  "7.0"};
    for (std::size_t i = 1; i < order.size(); ++i) {
        check(boot::compare_releases(order[i - 1], order[i]) < 0, order[i - 1] + " < " + order[i]);
        check(boot::compare_releases(order[i], order[i - 1]) > 0, order[i] + " > " + order[i - 1]);
    }
    check(boot::compare_releases("6.1", "6.1") == 0, "the same");
    same(boot::image_release(samples::kernel_image("6.18.1-gentoo")), "6.18.1-gentoo", "of an image");
    check(boot::image_release("MZ, something else").empty(), "no kernel");
    std::string old = samples::kernel_image("6.1");
    samples::put<std::uint16_t>(old, 0x236, 0);
    check(boot::image_release(old).empty(), "for 32 bits");
}

void test_kernels() {
    const Scratch scratch;
    scratch.add_kernel("s", "6.9.1");
    scratch.add_kernel("s", "6.18.2");
    scratch.write("s/boot/vmlinuz-6.18.2.old", samples::kernel_image("6.18.1"));
    scratch.write("s/boot/initramfs-6.18.2.img.old", "old");
    scratch.write("s/boot/vmlinuz", samples::kernel_image("6.18.2"));
    scratch.write("s/boot/vmlinuz-text", "no kernel");
    scratch.write("s/boot/config-6.18.2", "#\nCONFIG_KEXEC_CORE=y\n");
    scratch.write("s/usr/lib/modules/6.9.1/config", "#\n# CONFIG_KEXEC_FILE is not set\n");
    scratch.write("s/boot/amd-ucode.img", "microcode");
    scratch.write("s/boot/amd-uc.img", "microcode as Gentoo names it");
    scratch.link("s/boot/kernel-escape", "/../../../../../../etc/passwd");
    const auto root = boot::Tree::at(scratch.path() + "/s");
    const auto directory = root->below("/boot");
    const std::vector<boot::Kernel> kernels = boot::find_kernels(*root, *directory);
    check(kernels.size() == 3, "one for each release");
    check(kernels[0].release == "6.18.2" && kernels[0].image == "vmlinuz-6.18.2" &&
              kernels[0].is_first_choice(),
          "the newest");
    same(boot::join(kernels[0].initramfs, " "), "amd-uc.img amd-ucode.img initramfs-6.18.2.img",
         "microcode first");
    check(kernels[1].release == "6.18.1" && kernels[1].is_backup && !kernels[1].is_first_choice(),
          "the one before");
    same(kernels[1].initramfs.back(), "initramfs-6.18.2.img.old", "with its own initramfs");
    check(kernels[2].release == "6.9.1", "the oldest");
    boot::System system;
    system.kernels = kernels;
    check(system.find_kernel("") == &system.kernels[0], "the newest starts by itself");
    system.kernels[0].initramfs.clear();
    system.kernels[2].initramfs = {"initramfs-6.9.1.img"};
    check(system.find_kernel("") == &system.kernels[2], "not one that has lost its initramfs");
    system.kernels[2].initramfs.clear();
    check(system.find_kernel("") == &system.kernels[0], "but when none has one, the newest");
    check(!kernels[0].loses_firmware && !kernels[1].loses_firmware && kernels[2].loses_firmware,
          "only what is known to be built without kexec");
}

void test_tree() {
    const Scratch scratch;
    scratch.write("secret", "outside");
    scratch.write("s/inside", "inside");
    scratch.link("s/absolute", "/inside");
    scratch.link("s/up", "../secret");
    const auto tree = boot::Tree::at(scratch.path() + "/s");
    same(tree->text("/absolute"), "inside", "a link from the root means the root of the system");
    same(tree->text("/up"), "", "no way out");
    same(tree->text("/../secret"), "", "not this way either");
    check(!tree->open("/"), "a directory is no file");
}

void test_systems() {
    const Scratch scratch;
    scratch.add_system("@gentoo", "Gentoo", "6.18.2");
    scratch.write("@gentoo/etc/default/grub", samples::grub_settings);
    scratch.add_system("@second", "Aludel", "7.0");
    scratch.write("@second/etc/fstab", "UUID=" + uuid + " /boot btrfs subvol=@second-boot 0 0\n");
    scratch.write("@second-boot/vmlinuz-7.0", samples::kernel_image("7.0"));
    scratch.add_system("@other", "Other", "7.0");
    scratch.write("@other/etc/fstab", "UUID=ABCD /boot vfat defaults 0 0\n");
    scratch.add_system(".alm-snapshots/3/root", "Gentoo", "6.18.1");
    scratch.add_system(".alm-snapshots/3/boot-root", "Gentoo", "6.18.1");
    scratch.write(".alm-snapshots/3/info", "time 86400\nwhy before an update\n");
    scratch.add_system("@gentoo/.snapshots/8/snapshot", "Gentoo", "6.18.1");
    scratch.write("@gentoo/.snapshots/8/info.xml",
                  "<snapshot><description>by &lt;snapper&gt; &amp; co</description></snapshot>");
    scratch.add_system("@lost", "Lost", "5.0");
    scratch.write("@home/me/file", "x");
    scratch.add_system("@gentoo-snapshots/139/snapshot", "Gentoo", "6.18.1");
    scratch.write("@gentoo-snapshots/139/info.xml",
                  "<snapshot><description>timeline</description></snapshot>");
    scratch.add_system("@home/me/storage/btrfs/subvolumes/ab12", "Debian", "6.1");
    const std::vector<boot::Installation> systems = boot::find_installations(filesystem(
        scratch,
        {subvolume(300, "@gentoo", "g"), subvolume(257, "@second", "a"), subvolume(258, "@second-boot"),
         subvolume(259, "@other"), subvolume(260, ".alm-snapshots/3/root", "r", "g", true, 10),
         subvolume(261, ".alm-snapshots/3/boot-root", "b", "r", false, 11),
         subvolume(262, "@gentoo/.snapshots/8/snapshot", "s", "g", true, 20),
         subvolume(263, "@lost", "l", "gone", true, 5), subvolume(264, "@home"), subvolume(265, "@missing"),
         subvolume(266, "@gentoo-snapshots/139/snapshot", "n", "g", true, 30),
         subvolume(267, "@home/me/storage/btrfs/subvolumes/ab12", "c")}));
    check(systems.size() == 4, "three systems, a snapshot of one that is gone, and no container");
    const boot::System& gentoo = systems[0].current;
    const std::vector<boot::System>& snapshots = systems[0].snapshots;
    check(gentoo.name == "Gentoo" && gentoo.host == "laptop" && gentoo.problem.empty(), "the first");
    check(gentoo.resume_device == "UUID=aa" && gentoo.resume_page == 42, "where it hibernates");
    check(gentoo.arguments.ends_with(
              "rootflags=compress=zstd,subvol=/@gentoo rw quiet splash resume=UUID=aa resume_offset=42"),
          "arguments");
    check(snapshots.size() == 3, "three snapshots");
    same(snapshots[0].about, "1970-01-02 00:00  3  before an update", "alembique, the newest one first");
    same(snapshots[1].about, "1970-01-01 00:00  139  timeline", "snapper under another name");
    same(snapshots[2].about, "1970-01-01 00:00  8  by <snapper> & co", "what XML writes in another way");
    same(snapshots[0].subvolume.path, ".alm-snapshots/3/boot-root", "the copy that can be started");
    check(systems[2].current.boot_subvolume == "@second-boot" && systems[2].current.kernels.size() == 1,
          "/boot as a subvolume");
    same(systems[1].current.problem, "its /boot is on another partition, UUID=ABCD", "/boot elsewhere");
    check(systems[3].current.name == "Lost" && !systems[3].current.about.empty(), "without its system");
    check(boot::find_by_id(systems, uuid + ":.alm-snapshots/3/boot-root") == &snapshots[0],
          "found by its id");
    check(boot::find_by_id(systems, "nothing") == nullptr, "not found");
}

void test_places() {
    const auto place = [](const std::string& path) {
        const auto found = boot::find_place(path);
        return found ? found->directory + " " + found->number : "none";
    };
    same(place(".alm-snapshots/4/root"), ".alm-snapshots/4 4", "alembique");
    same(place("@/.snapshots/8/snapshot"), "@/.snapshots/8 8", "snapper");
    same(place("@snapshots/8/snapshot"), "@snapshots/8 8", "snapper under another name");
    same(place("timeshift-btrfs/snapshots/2026-01-02/@"), "timeshift-btrfs/snapshots/2026-01-02 2026-01-02",
         "timeshift");
    same(place(".alm-snapshots/4/root/.snapshots/8/snapshot"), ".alm-snapshots/4/root/.snapshots/8 8",
         "the innermost");
    same(place(".alm-snapshots/4/root/var/lib/machines"), "none", "only something inside");
    same(place("@/.snapshots/manual"), "@/.snapshots/manual manual", "one made by hand");
    same(place("@home/snapshot") + place("@/x.snapshots/8/y"), "nonenone", "neither");
}

// As btrfs-assistant leaves it: the former system under another name, and still the parent of the snapshots.
void test_restored() {
    const Scratch scratch;
    for (const char* path : {"@", "@_backup", "@/.snapshots/8/snapshot"}) {
        scratch.add_system(path, "CachyOS", "7.4.0");
    }
    const auto systems = boot::find_installations(
        filesystem(scratch, {subvolume(256, "@_backup", "old"), subvolume(300, "@", "new", "s0"),
                             subvolume(262, "@/.snapshots/8/snapshot", "s", "old", true, 20)}));
    check(systems.size() == 2 && systems[0].current.subvolume.path == "@" &&
              systems[0].snapshots.size() == 1 && systems[1].snapshots.empty(),
          "a snapshot belongs to the system around it");
    for (const char* path : {"copy", ".alm-snapshots/9/root", "copy-try"}) {
        scratch.add_system(path, "CachyOS", "7.4.0");
    }
    scratch.write(".alm-snapshots/9/info", "part root @\n");
    const std::vector<boot::Subvolume> all = {
        subvolume(256, "@_backup", "old"), subvolume(300, "@", "new", "s0"),
        subvolume(301, "copy", "c", "s0"), subvolume(302, ".alm-snapshots/9/root", "k", "old"),
        subvolume(303, "copy-try", "t", "k", true, 20)};
    const auto recorded = boot::find_installations(filesystem(scratch, all));
    check(recorded.size() == 3 && recorded[0].current.subvolume.path == "@" &&
              recorded[0].snapshots.size() == 2,
          "it belongs to the system that is written down, and what is made of it too");
    scratch.write(".alm-snapshots/9/info", "part root copy\n");
    const auto of_copy = boot::find_installations(filesystem(scratch, all));
    check(of_copy.size() == 3 && of_copy[2].current.subvolume.path == "copy" &&
              of_copy[2].snapshots.size() == 2,
          "after going back, the snapshots of a copy stay with the copy");
}

void test_choice() {
    const Scratch scratch;
    const boot::FirmwareMemory memory(scratch.path());
    const boot::Choice choice{.system = uuid + ":@gentoo", .release = "6.18.2"};
    check(!memory.get_default() && !memory.take_once() && memory.wait_seconds() == 5, "nothing yet");
    check(memory.set_default(choice) && memory.get_default() == choice, "the default");
    check(memory.set_once(choice) && memory.take_once() == choice, "once");
    check(!memory.take_once(), "and not twice");
    check(!memory.set_default({.system = uuid + ":@new\nline", .release = {}}) &&
              !memory.set_once({.system = std::string(5000, 'n'), .release = {}}) && !memory.get_once() &&
              memory.get_default() == choice,
          "a name that could not be read back is refused, and nothing is lost");
    check(!memory.knows_of_hibernation(), "nothing sleeps");
    scratch.write("HibernateLocation-8cf2644b-4b0b-428f-9387-6d876050dc67", "{}");
    check(memory.knows_of_hibernation(), "systemd has hibernated");
    check(memory.set_wait_seconds(0) && memory.wait_seconds() == 0 && !memory.set_wait_seconds(-1),
          "time to wait");
    check(memory.forget_default() && !memory.get_default() && memory.forget_default(), "forgotten");
    check(!boot::parse_choice("") && !boot::parse_choice("\n\n") && !boot::parse_choice("a\nb"), "damaged");
    check(memory.set_once(choice).has_value(), "again");
    ::chmod(scratch.path().c_str(), 0500);
    check(::geteuid() == 0 || !memory.take_once(), "what cannot be forgotten is not used");
    ::chmod(scratch.path().c_str(), 0700);
}

void test_keys() {
    boot::KeyDecoder decoder;
    const auto keys = decoder.feed("a\r\x1b[A\x1b[3~\x1bOF\x7f");
    check(keys ==
              std::vector<boot::KeyPress>{
                  {Key::Text, 'a'}, {Key::Enter}, {Key::Up}, {Key::Delete}, {Key::End}, {Key::Backspace}},
          "keys");
    check(decoder.feed("\x1b").empty() && decoder.feed("[").empty(), "not complete yet");
    check(decoder.feed("B") == std::vector<boot::KeyPress>{{Key::Down}}, "complete");
    check(decoder.feed("\x1b").empty() && decoder.finish() == std::vector<boot::KeyPress>{{Key::Escape}},
          "Escape itself");
    check(decoder.finish().empty(), "only once");
    check(decoder.feed("\x1b[" + std::string(40, '1')).front().key == Key::Unknown, "a sequence without end");
}

boot::System sample_system(const std::string& name) {
    boot::System system;
    system.filesystem_uuid = uuid;
    system.subvolume.path = "@" + name;
    system.name = name;
    system.arguments = "root=x quiet";
    system.kernels = {{.release = "7.0",
                       .image = "vmlinuz-7.0",
                       .initramfs = {"initramfs-7.0.img"},
                       .has_modules = false,
                       .is_backup = false,
                       .loses_firmware = false},
                      {.release = "6.18",
                       .image = "vmlinuz-6.18",
                       .initramfs = {"initramfs-6.18.img"},
                       .has_modules = true,
                       .is_backup = false,
                       .loses_firmware = false}};
    return system;
}
boot::Installation sample_installation(const std::string& name, int snapshots) {
    boot::Installation installation{.current = sample_system(name), .snapshots = {}};
    for (int i = 0; i < snapshots; ++i) {
        boot::System snapshot = sample_system(name + "-" + std::to_string(i));
        snapshot.about = "snapshot " + std::to_string(i);
        installation.snapshots.push_back(snapshot);
    }
    return installation;
}
boot::Menu sample_menu() {
    boot::Menu menu;
    boot::Installation broken = sample_installation("broken", 0);
    broken.current.problem = "there is no kernel in its /boot";
    menu.set_installations({sample_installation("a", 30), sample_installation("b", 2), broken});
    return menu;
}
Action type(boot::Menu& menu, std::string_view text) {
    Action last = Action::None;
    boot::KeyDecoder decoder;
    for (const boot::KeyPress& press : decoder.feed(text)) {
        last = menu.press(press);
    }
    return last;
}

void test_menu() {
    boot::Menu menu = sample_menu();
    same(menu.chosen_kernel()->release, "6.18", "the newest that has modules");
    check(type(menu, "k") == Action::None && menu.chosen_kernel()->release == "7.0", "the next kernel");
    static_cast<void>(type(menu, "\x1b[C\x1b[B\x1b[B"));
    same(menu.chosen_system()->name, "a-1", "in the snapshots");
    static_cast<void>(type(menu, "\x1b[D"));
    check(menu.chosen_system()->name == "a" && menu.rows().size() == 3, "closed again");
    static_cast<void>(type(menu, "\x1b[C\x1b[F\x1b[A\x1b[C"));
    check(menu.chosen_system()->name == "b" && menu.rows().size() == 5,
          "another one opens, the first closes");
    static_cast<void>(type(menu, "\x1b[F"));
    check(type(menu, "\r") == Action::None && !menu.message().empty(), "a broken one does not start");
    check(type(menu, "e") == Action::None && !menu.is_editing() && type(menu, "d") == Action::None,
          "nor anything else with it");
    check(menu.choose({.system = uuid + ":@b-1", .release = "7.0"}) && menu.chosen_system()->name == "b-1",
          "chosen by its id");
    same(menu.chosen_kernel()->release, "7.0", "with the kernel that was asked for");
    check(!menu.choose({.system = uuid + ":@b", .release = "1.0"}) &&
              !menu.choose({.system = "x", .release = {}}),
          "what is not there");
    check(!menu.choose({.system = uuid + ":@broken", .release = {}}), "what cannot start");
    check(type(menu, "u") == Action::LookAgain && type(menu, "r") == Action::Restart &&
              type(menu, "p") == Action::SwitchOff,
          "letters");
    boot::Menu empty;
    empty.set_installations({});
    check(type(empty, "\r\x1b[A\x1b[B\x1b[C\x1b[Dked") == Action::None, "without any system");
}

void test_editor_and_questions() {
    boot::Menu menu = sample_menu();
    check(type(menu, "e single\x1b[H\x1b[3~R") == Action::None, "typing");
    same(menu.arguments(), "Root=x quiet single", "changed");
    check(type(menu, "\r") == Action::Start && menu.arguments().starts_with("Root"), "starts with them");
    boot::KeyDecoder decoder;
    static_cast<void>(decoder.feed("\x1b"));
    static_cast<void>(menu.press(decoder.finish().front()));
    same(menu.arguments(), "root=x quiet", "Escape takes them back");
    menu.set_hibernated(true);
    check(type(menu, "\r") == Action::None && menu.question().has_value(), "asks");
    check(type(menu, "n") == Action::None && !menu.question(), "no");
    check(type(menu, "\ry") == Action::Start, "yes");
    boot::Menu single;
    single.set_installations({sample_installation("a", 1)});
    single.set_hibernated(true);
    check(type(single, "\r") == Action::Start, "the one that sleeps wakes up");
    check(type(single, "\x1b[C\x1b[B\r") == Action::None && single.question().has_value(),
          "its snapshot asks");
}

void test_changing() {
    boot::Menu menu = sample_menu();
    check(type(menu, "b") == Action::None && !menu.message().empty(), "a system cannot go back to itself");
    check(type(menu, "c") == Action::None && type(menu, "s") == Action::Shell, "but it has a shell");
    static_cast<void>(type(menu, "\x1b[C\x1b[B"));
    check(type(menu, "b") == Action::GoBack && type(menu, "c") == Action::Copy, "a snapshot has both");
    menu.ask({.text = "Really?", .yes = Action::Confirmed});
    check(type(menu, "r") == Action::None && !menu.question(), "r is a no when it was not offered");
    menu.ask({.text = "Really?", .yes = Action::Confirmed});
    check(type(menu, "\r") == Action::None && !menu.question(), "so is Enter");
    menu.ask({.text = "Really?", .yes = Action::Confirmed});
    check(type(menu, "y") == Action::Confirmed && !menu.question(), "yes");
    menu.ask({.text = "Really?", .yes = Action::Confirmed, .only_look = Action::ConfirmedOnlyLook});
    check(type(menu, "r") == Action::ConfirmedOnlyLook, "the third answer");
    boot::Installation orphan = sample_installation("gone", 0);
    orphan.current.about = "made long ago";
    menu.set_installations({orphan});
    check(type(menu, "b") == Action::None && type(menu, "c") == Action::Copy,
          "without its system: only a copy");
}

void test_screen() {
    boot::Menu menu = sample_menu();
    menu.set_default(boot::Choice{.system = uuid + ":@b", .release = {}});
    const auto contains = [](const std::vector<boot::ScreenLine>& lines, std::string_view text) {
        return std::ranges::any_of(lines,
                                   [&](const boot::ScreenLine& line) { return line.text.contains(text); });
    };
    const boot::ScreenSize usual;
    check(contains(boot::layout(menu, usual), "* b "), "the default has a star");
    check(contains(boot::layout(menu, usual), "Kernel 6.18  (2 of 2)"), "the kernel");
    menu.set_countdown(3);
    check(contains(boot::layout(menu, usual), "Starts in 3 s"), "counts");
    static_cast<void>(type(menu, "\x1b[C\x1b[6~\x1b[6~"));
    menu.set_notes(std::vector<std::string>(40, "a note"));
    for (int lines = 1; lines < 60; lines += 7) {
        const auto screen = boot::layout(menu, {.columns = 60, .lines = lines});
        check(screen.size() == static_cast<std::size_t>(std::clamp(lines, 10, 30)),
              "fits into " + std::to_string(lines) + " lines, and the frame does not jump");
        check(std::ranges::count(screen, boot::Look::Chosen, &boot::ScreenLine::look) == 1,
              "the chosen one is seen");
        check(contains(screen, "switch off"), "the keys are seen");
    }
    const std::string cut =
        boot::render({{.text = "żółć, long enough to be cut", .right = {}}}, {.columns = 25, .lines = 1});
    const std::string wide = boot::render({{.text = "日本e\u0301\xff"
                                                    "a",
                                            .right = {}}},
                                          {.columns = 25, .lines = 1});
    check(wide.contains(" ??e??a      "), "what takes two places or none is shown as one sign");
    same(cut, "\x1b[1;1H\x1b[0;2m│\x1b[0m żółć, long enough t>\x1b[0m \x1b[0;2m│\x1b[0m",
         "cut by characters, not by bytes, and inside its frame");
    const std::string keys =
        boot::render({{.text = "a: one   b: two", .look = boot::Look::Keys, .right = {}}}, {});
    check(keys.contains("a:\x1b[0;2m one   \x1b[0;1mb:\x1b[0;2m two"), "keys are brighter than what they do");
    menu.set_notes({});
    menu.ask({.text = "one two three four five six seven", .yes = Action::Confirmed});
    const auto narrow = boot::layout(menu, {.columns = 20, .lines = 24});
    check(contains(narrow, "one two three four") && contains(narrow, "five six seven"),
          "a long question wraps");
    static_cast<void>(type(menu, "n"));
    static_cast<void>(type(menu, "e"));
    check(contains(boot::layout(menu, usual), "root=x quiet_"), "the editor with its cursor");
    check(!contains(boot::layout(sample_menu(), usual), "There is no initramfs"), "nothing to warn of");
    boot::System bare = sample_system("bare");
    bare.kernels.front().initramfs.clear();
    bare.kernels.back().initramfs.clear();
    boot::Menu warned;
    warned.set_installations({{.current = bare, .snapshots = {}}});
    check(contains(boot::layout(warned, usual), "! There is no initramfs"), "a kernel without its initramfs");
}

// The files in an archive, as "MODE NAME=DATA".
std::vector<std::string> unpack(std::string_view archive) {
    std::vector<std::string> files;
    const auto number = [&](std::size_t field) {
        return std::stoul(std::string(archive.substr(6 + (field * 8), 8)), nullptr, 16);
    };
    const auto whole = [](std::size_t size) { return (size + 3) / 4 * 4; };
    while (archive.starts_with("070701")) {
        const std::size_t name_size = number(11);
        const std::size_t data = whole(110 + name_size);
        files.push_back(std::format("{:o} {}={}", number(1), archive.substr(110, name_size - 1),
                                    archive.substr(data, number(6))));
        archive.remove_prefix(whole(data + number(6)));
    }
    check(archive.empty(), "nothing behind the archive");
    return files;
}

void test_handover() {
    const Scratch scratch;
    scratch.write(
        "root/etc/crypttab",
        "# a comment\ncryptroot UUID=AAAA none luks,discard\nother UUID=bbbb none\n../bad UUID=aaaa none\n");
    const boot::Tree root = *boot::Tree::at(scratch.path() + "/root");
    const std::string arguments =
        "cryptdevice=/dev/disk/by-uuid/aaaa:old:allow-discards rd.luks.name=aaaa=new rw";
    const auto names = boot::mapping_names(root, arguments, "aaaa");
    check(names == std::vector<std::string>{"cryptroot", "new", "old", "luks-aaaa"} ||
              names == std::vector<std::string>{"cryptroot", "old", "new", "luks-aaaa"},
          "all names of the disk, and none that is no plain name");
    std::vector<boot::Vault::Disk> disks;
    for (const auto& [disk, password] : {std::pair("aaaa", "one"), {"bbbb", "two"}, {"cccc", "three"}}) {
        disks.push_back({.uuid = disk, .name = "dybbuk", .password = boot::Secret(password)});
    }
    const boot::Vault vault(std::move(disks));
    const boot::Secret archive = boot::make_handover(vault, {"aaaa"}, root, arguments);
    const auto files = unpack(archive.view());
    const auto has = [&](const std::string& file) { return std::ranges::contains(files, file); };
    check(has("40700 etc/cryptsetup-keys.d=") && has("100400 etc/cryptsetup-keys.d/cryptroot.key=one") &&
              has("100400 etc/cryptsetup-keys.d/old.key=one") && has("100400 crypto_keyfile.bin=one"),
          "the password at the places where it is looked for");
    check(has("100400 etc/cryptsetup-keys.d/other.key=two"), "a disk that the system names itself");
    check(archive.view().contains("cryptroot.key luks,discard; cat"), "the options of the crypttab stay");
    check(!archive.view().contains("three"), "never the password of another system");
    check(!archive.view().contains("bad"), "no path out of the directory");
    check(boot::make_handover(vault, {}, root, "").view().contains("two"), "from crypttab alone");
    scratch.write("usual/etc/crypttab", "luks-bbbb UUID=bbbb none luks,$(x)\n");
    const boot::Secret usual =
        boot::make_handover(vault, {}, *boot::Tree::at(scratch.path() + "/usual"), "rd.luks.uuid=luks-cccc");
    check(usual.view().contains("two") && usual.view().contains("three"), "named, though by its usual name");
    check(!usual.view().contains("$(x)"), "nothing that a script would run");
    scratch.write("plain/etc/fstab", "");
    const boot::Tree plain = *boot::Tree::at(scratch.path() + "/plain");
    check(boot::make_handover(vault, {}, plain, "").empty(), "nothing for a system that is not encrypted");
}

void test_password() {
    boot::Menu menu = sample_menu();
    check(type(menu, "o") == Action::None && !menu.password(), "nothing is locked");
    boot::Menu empty;
    const auto shown = [&] { return boot::render(boot::layout(empty, {}), {}); };
    check(shown().contains("No system was found"), "nothing is there");
    empty.set_looked(false);
    check(shown().contains("were not looked at") && !shown().contains("No system"), "nobody has looked");
    menu.set_locked(1);
    check(type(menu, "o") == Action::None && menu.password().has_value(), "asks for the password");
    check(type(menu, "\r") == Action::None && menu.password().has_value(), "an empty one is not tried");
    static_cast<void>(type(menu, "se crx\x7f"));
    const auto seen = [&](const std::string& text) {
        return boot::render(boot::layout(menu, {}), {}).contains(text);
    };
    check(seen("*****_") && !seen("se cr"), "it is not shown");
    static_cast<void>(type(menu, "\t"));
    check(seen("se cr_"), "until somebody wants to see it");
    check(type(menu, "\r") == Action::Unlock, "opens");
    check(menu.take_password().view() == "se cr" && !menu.password(), "and it is given only once");
}

void test_luks_header() {
    const auto first = boot::parse_luks(samples::luks1_header());
    check(first && first->slots.size() == 1 && first->offset == 4096UL * 512, "LUKS1");
    const auto second = boot::parse_luks(samples::luks2_header());
    check(second && second->slots.size() == 1 && second->sector_size == 4096 && second->offset == 16777216,
          "LUKS2");
    std::string wrong = samples::luks2_header();
    wrong[5000] = '#';
    check(!boot::parse_luks(wrong), "one wrong byte and no second copy");
    const auto without = [](std::string text, std::string_view old, std::string_view now) {
        text.replace(text.find(old), old.size(), now);
        return boot::parse_luks(samples::luks2_header(text));
    };
    check(!without(samples::luks2_settings, "\"json_size\"",
                   R"("requirements":{"mandatory":["online-reencrypt-v2"]},"json_size")"),
          "in the middle of being encrypted anew");
    check(!without(samples::luks2_settings, "\"sector_size\":4096", "\"sector_size\":4095"), "odd sectors");
}

// How many places a line takes on the terminal.
std::size_t width_of(std::string_view line) {
    std::size_t width = 0;
    bool is_sequence = false;
    for (const char c : line) {
        is_sequence = is_sequence || c == '\x1b';
        width += !is_sequence && (static_cast<unsigned char>(c) & 0xc0U) != 0x80 ? 1U : 0U;
        is_sequence = is_sequence && c != 'm' && c != 'H';
    }
    return width;
}

void test_frame() {
    boot::Menu menu = sample_menu();
    menu.set_notes({"żółta notatka that is much longer than any of the small terminals here is wide"});
    menu.set_locked(3);
    for (int step = 0; step < 4; ++step) {
        if (step == 1) {
            menu.ask({.text = "Really, with many words that have to be wrapped?", .yes = Action::Confirmed});
        } else if (step > 1) {
            static_cast<void>(type(menu, step == 2 ? "ne" : "\ro"));
        }
        for (int columns = 1; columns < 260; columns += 7) {
            const boot::ScreenSize size{.columns = columns, .lines = 24};
            const auto wanted = static_cast<std::size_t>(boot::frame_size(size).columns);
            for (const boot::ScreenLine& line : boot::layout(menu, size)) {
                check(width_of(boot::render({line}, size)) == wanted, "every line reaches from edge to edge");
            }
        }
    }
    const auto large =
        boot::render(boot::layout(menu, {.columns = 120, .lines = 33}), {.columns = 120, .lines = 33});
    check(large.starts_with("\x1b[2;11H"), "in the middle of a large monitor");
    const auto busy = boot::layout(menu, {}, "Opening ...");
    check(std::ranges::contains(busy, "Opening ...", &boot::ScreenLine::text), "says what it does");
    check(!std::ranges::contains(busy, boot::Look::Keys, &boot::ScreenLine::look), "and offers nothing then");
    menu.set_installations({sample_installation("a", 60)});
    static_cast<void>(type(menu, "\x1b[C"));
    same(boot::layout(menu, {}).front().right, "1-13 of 61", "how much of the list is seen");
}

}  // namespace

int main() {
    test_frame();
    test_handover();
    test_password();
    test_luks_header();
    test_text();
    test_probe();
    test_subvolumes();
    test_default_subvolume();
    test_shell_variables();
    test_arguments();
    test_fstab();
    test_releases();
    test_kernels();
    test_tree();
    test_systems();
    test_places();
    test_restored();
    test_choice();
    test_keys();
    test_menu();
    test_editor_and_questions();
    test_changing();
    test_screen();
    return test::summary();
}
