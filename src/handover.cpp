#include "handover.hpp"

#include <algorithm>
#include <array>
#include <format>

#include "settings.hpp"
#include "text.hpp"

namespace boot {
namespace {

constexpr std::uint32_t directory_type = 0040000;
constexpr std::uint32_t file_type = 0100000;
constexpr std::string_view usual_prefix = "luks-";  // of the name when nobody gives one, and before the UUID

// The names become files and words in a script.
bool is_plain_name(std::string_view name) {
    const auto is_plain = [](char c) { return is_name_char(c) || c == '-' || c == '.'; };
    constexpr std::size_t longest = 128;
    return !name.empty() && name.size() <= longest && !name.starts_with('.') &&
           std::ranges::all_of(name, is_plain);
}

// An archive as the kernel unpacks it ("newc").
class Archive {
public:
    // Only for directories that are real ones everywhere: a link in their place would be replaced.
    void add_directory(std::string_view path, std::uint32_t mode) { add(path, directory_type | mode, ""); }
    // When its directory is not there, the kernel leaves the file out.
    void add_file(std::string_view path, std::uint32_t mode, std::string_view data) {
        add(path, file_type | mode, data);
    }
    [[nodiscard]] Secret finish() {
        add("TRAILER!!!", 0, "");
        return std::move(bytes_);
    }

private:
    void add(std::string_view path, std::uint32_t mode, std::string_view data) {
        const std::array<std::size_t, 13> fields = {
            ++number_, mode, 0, 0, 1, 0, data.size(), 0, 0, 0, 0, path.size() + 1, 0};
        bytes_.add("070701");
        for (const std::size_t field : fields) {
            bytes_.add(std::format("{:08x}", field));
        }
        bytes_.add(path);
        bytes_.add('\0');
        fill();
        bytes_.add(data);
        fill();
    }
    void fill() {
        while (bytes_.size() % 4 != 0) {
            bytes_.add('\0');
        }
    }
    static constexpr std::size_t room = 256UL * 1024;
    Secret bytes_ = Secret::with_room(room);
    std::size_t number_ = 0;
};

// dracut without systemd looks for a password only where a crypttab says. So before it begins, a line for
// each of these disks is put in front: the first one counts. By its path a disk is found whatever it is
// called.
struct Given {
    std::string uuid;
    std::string name;
    std::string options;  // empty, or with a space in front
};
std::string dracut_script(const std::vector<Given>& disks) {
    std::string script = "[ -e /etc/crypttab ] || : > /etc/crypttab\n";
    for (const auto& [uuid, name, options] : disks) {
        script += std::format(
            "{{ echo {1} /dev/disk/by-uuid/{0} /etc/cryptsetup-keys.d/{1}.key{2}; cat /etc/crypttab; }} > "
            "/tmp/dybbuk\n"
            "cat /tmp/dybbuk > /etc/crypttab\n",
            uuid, name, options);
    }
    return script;
}

// "UUID=..." or "/dev/disk/by-uuid/...", and behind it the name.
void take_named(std::vector<std::string>& names, std::string_view source, std::string_view name,
                const std::string& uuid) {
    const std::string wanted(name);
    if (means_uuid(source, uuid) && is_plain_name(wanted) && !std::ranges::contains(names, wanted)) {
        names.push_back(wanted);
    }
}

}  // namespace

namespace {

// How the system itself calls the disk; empty when it does not name it.
std::vector<std::string> own_names(const Tree& root, std::string_view arguments, const std::string& uuid) {
    std::vector<std::string> names;
    for (const char* file : {"/etc/crypttab", "/etc/crypttab.initramfs"}) {
        for (const std::string_view line : split(root.text(file), '\n')) {
            const std::vector<std::string_view> fields = words(line);
            if (fields.size() >= 2 && !fields[0].starts_with('#')) {
                take_named(names, fields[1], fields[0], uuid);
            }
        }
    }
    for (const std::string& argument : split_arguments(arguments)) {
        const std::vector<std::string_view> parts = split(argument, '=');
        if (parts.size() == 3 && (parts[0] == "rd.luks.name" || parts[0] == "luks.name")) {
            take_named(names, "UUID=" + std::string(parts[1]), parts[2], uuid);
        }
        if (parts.size() == 2 && (parts[0] == "rd.luks.uuid" || parts[0] == "luks.uuid")) {
            const std::string_view value =
                parts[1].starts_with(usual_prefix) ? parts[1].substr(usual_prefix.size()) : parts[1];
            take_named(names, "UUID=" + std::string(value), std::string(usual_prefix) + uuid, uuid);
        }
        constexpr std::string_view old_name = "cryptdevice=";
        if (argument.starts_with(old_name)) {
            const std::vector<std::string_view> fields =
                split(std::string_view(argument).substr(old_name.size()), ':');
            take_named(names, fields[0], fields.size() > 1 ? fields[1] : "", uuid);
        }
    }
    return names;
}

// What the crypttab of the system says about how to open the disk, like "luks,discard".
std::string options_of(const Tree& root, const std::string& uuid) {
    constexpr std::size_t needed_fields = 4;
    const auto is_plain = [](char c) { return is_name_char(c) || std::string_view("-.,=/").contains(c); };
    for (const std::string_view line : split(root.text("/etc/crypttab"), '\n')) {
        const std::vector<std::string_view> fields = words(line);
        if (fields.size() >= needed_fields && means_uuid(fields[1], uuid) &&
            std::ranges::all_of(fields[3], is_plain)) {
            return " " + std::string(fields[3]);
        }
    }
    return {};
}

}  // namespace

std::vector<std::string> mapping_names(const Tree& root, std::string_view arguments,
                                       const std::string& uuid) {
    std::vector<std::string> names = own_names(root, arguments, uuid);
    take_named(names, "UUID=" + uuid, std::string(usual_prefix) + uuid, uuid);  // when nobody gives it a name
    return names;
}

Secret make_handover(const Vault& vault, const std::vector<std::string>& disks, const Tree& root,
                     std::string_view arguments) {
    Archive archive;
    archive.add_directory("etc", 0755);
    archive.add_directory("etc/cryptsetup-keys.d", 0700);
    std::vector<Given> given;
    for (const Vault::Disk& disk : vault.disks()) {
        const std::vector<std::string> names = mapping_names(root, arguments, disk.uuid);
        const bool is_its_own = std::ranges::contains(disks, disk.uuid);
        const bool is_named = !own_names(root, arguments, disk.uuid).empty();
        if ((!is_its_own && !is_named) || names.empty() || !is_plain_name(disk.uuid)) {
            continue;
        }
        for (const std::string& name : names) {  // systemd
            archive.add_file("etc/cryptsetup-keys.d/" + name + ".key", 0400, disk.password.view());
        }
        if (is_its_own && std::ranges::none_of(given, [&](const auto& one) {
                return std::ranges::contains(disks, one.uuid);
            })) {
            archive.add_file("crypto_keyfile.bin", 0400, disk.password.view());  // mkinitcpio, "encrypt"
        }
        given.push_back({.uuid = disk.uuid, .name = names.front(), .options = options_of(root, disk.uuid)});
    }
    if (given.empty()) {
        return {};
    }
    const std::string script = dracut_script(given);
    for (const char* hooks :
         {"var/lib/dracut/hooks", "lib/dracut/hooks"}) {  // where they are now, and were before
        archive.add_file(std::string(hooks) + "/pre-trigger/00-dybbuk.sh", 0755, script);
    }
    return archive.finish();
}

}  // namespace boot
