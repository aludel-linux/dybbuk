// Data like the real one, made up.
#pragma once

#include <linux/btrfs.h>
#include <linux/btrfs_tree.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#include "hash.hpp"

namespace samples {

template <typename Number>
void put(std::string& bytes, std::size_t offset, Number value) {
    std::memcpy(&bytes.at(offset), &value, sizeof value);
}
inline void put_text(std::string& bytes, std::size_t offset, std::string_view text) {
    bytes.replace(offset, text.size(), text);
}

inline std::string kernel_image(const std::string& release) {
    std::string image(0x400, '\0');
    put_text(image, 0x202, "HdrS");
    put<std::uint16_t>(image, 0x206, 0x020f);
    put<std::uint16_t>(image, 0x20e, 0x100);
    put<std::uint16_t>(image, 0x236, 1);
    put_text(image, 0x300, release + " (somebody@somewhere) #1 SMP");
    return image;
}

inline std::string btrfs_device(char uuid_byte, const std::string& label, std::uint64_t devices) {
    std::string head(68UL * 1024, '\0');
    const std::size_t super = 65536;
    put_text(head, super + offsetof(btrfs_super_block, fsid), std::string(16, uuid_byte));
    put_text(head, super + offsetof(btrfs_super_block, magic), "_BHRfS_M");
    put<std::uint64_t>(head, super + offsetof(btrfs_super_block, num_devices), devices);
    put_text(head, super + offsetof(btrfs_super_block, label), label);
    return head;
}

inline std::string swap_device(std::string_view magic) {
    std::string head(8192, '\0');
    put_text(head, 1036, std::string(16, '\x22'));
    put_text(head, 4096 - 10, magic);
    return head;
}

inline std::string tree_item(std::uint64_t object, std::uint32_t type, std::uint64_t offset,
                             std::string_view data) {
    std::string bytes(sizeof(btrfs_ioctl_search_header), '\0');
    put<std::uint64_t>(bytes, offsetof(btrfs_ioctl_search_header, objectid), object);
    put<std::uint64_t>(bytes, offsetof(btrfs_ioctl_search_header, offset), offset);
    put<std::uint32_t>(bytes, offsetof(btrfs_ioctl_search_header, type), type);
    put<std::uint32_t>(bytes, offsetof(btrfs_ioctl_search_header, len),
                       static_cast<std::uint32_t>(data.size()));
    return bytes.append(data);
}

inline std::string root_item(char uuid_byte, char parent_byte, std::uint64_t created, bool read_only) {
    std::string data(sizeof(btrfs_root_item), '\0');
    put<std::uint64_t>(data, offsetof(btrfs_root_item, generation), 7);
    put<std::uint64_t>(data, offsetof(btrfs_root_item, generation_v2), 7);
    put<std::uint64_t>(data, offsetof(btrfs_root_item, flags), read_only ? BTRFS_ROOT_SUBVOL_RDONLY : 0);
    put_text(data, offsetof(btrfs_root_item, uuid), std::string(16, uuid_byte));
    put_text(data, offsetof(btrfs_root_item, parent_uuid), std::string(16, parent_byte));
    put<std::uint64_t>(data, offsetof(btrfs_root_item, otime), created);
    return data;
}

inline const std::string grub_settings =
    "# Settings\nGRUB_TIMEOUT=5\nBASE=\"quiet "
    "splash\"\nGRUB_CMDLINE_LINUX=\"rootflags=subvol=@old,compress=zstd\"\n"
    "GRUB_CMDLINE_LINUX_DEFAULT=\"$BASE rw\"\nGRUB_CMDLINE_LINUX_DEFAULT+=\" resume=UUID=aa "
    "resume_offset=42\"\n"
    "GRUB_DISTRIBUTOR=\"$( . /etc/os-release; echo $NAME)\"\n";

inline std::string big_endian(std::uint64_t value, std::size_t size) {
    std::string bytes(size, '\0');
    for (std::size_t i = size; i > 0; --i, value >>= 8U) {
        bytes[i - 1] = static_cast<char>(value & 0xffU);
    }
    return bytes;
}

inline std::string luks1_header() {
    std::string head(1024, '\0');
    put_text(head, 0, "LUKS\xba\xbe" + big_endian(1, 2) + "aes");
    put_text(head, 40, "xts-plain64");
    put_text(head, 72, "sha256");
    put_text(head, 104, big_endian(4096, 4) + big_endian(64, 4));
    put_text(head, 164, big_endian(1000, 4) + "32f62e60-1281-4b3e-8419-2f3055ae6612");
    put_text(head, 208, big_endian(0x00ac71f3, 4) + big_endian(1000, 4));
    put_text(head, 248, big_endian(8, 4) + big_endian(4000, 4));
    return head;
}

inline const std::string luks2_settings =
    R"({"keyslots":{"0":{"type":"luks2","key_size":64,"af":{"type":"luks1","stripes":4000,"hash":"sha256"},)"
    R"("area":{"type":"raw","offset":"32768","size":"258048","encryption":"aes-xts-plain64","key_size":64},)"
    R"("kdf":{"type":"argon2id","time":4,"memory":65536,"cpus":4,"salt":"AAAAAAAAAAAAAAAAAAAAAA=="}}},)"
    R"("tokens":{},"segments":{"0":{"type":"crypt","offset":"16777216","size":"dynamic","iv_tweak":"0",)"
    R"("encryption":"aes-xts-plain64","sector_size":4096}},"digests":{"0":{"type":"pbkdf2","keyslots":["0"],)"
    R"("segments":["0"],"hash":"sha256","iterations":1000,"salt":"AAAA","digest":"AAAA"}},)"
    R"("config":{"json_size":"12288","keyslots_size":"16744448"}})";

// With a right sum, whatever the settings are.
inline std::string luks2_header(const std::string& settings = luks2_settings) {
    std::string head(6144, '\0');
    put_text(head, 0, "LUKS\xba\xbe" + big_endian(2, 2) + big_endian(head.size(), 8));
    put_text(head, 72, "sha256");
    put_text(head, 4096, std::string_view(settings).substr(0, head.size() - 4096));
    put_text(head, 448, boot::hash_of(boot::HashKind::Sha256, head));
    return head;
}

}  // namespace samples
