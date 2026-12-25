#include "luks.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <functional>
#include <limits>
#include <utility>

#include "aes.hpp"
#include "argon2.hpp"
#include "copying.hpp"
#include "hash.hpp"
#include "json.hpp"
#include "text.hpp"

namespace boot {
namespace {

using namespace std::string_view_literals;

constexpr const char* only_cipher = "aes-xts-plain64";
constexpr std::uint64_t largest_key = 128;  // bytes
constexpr std::uint64_t most_stripes = 4000;
constexpr std::size_t largest_digest = 64;
constexpr std::uint64_t most_iterations = 1ULL << 30U;  // some minutes
constexpr std::size_t name_size = 32;                   // of a cipher or a hash in the header

template <typename Number>
std::uint64_t read_big_endian(std::string_view bytes, std::size_t offset) {
    return std::byteswap(read_little<Number>(bytes, offset).value_or(0));
}

std::string text_at(std::string_view bytes, std::size_t offset, std::size_t length) {
    return until_zero(slice(bytes, offset, length));
}

std::string from_base64(std::string_view text) {
    constexpr std::string_view signs = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    std::uint32_t bits = 0;
    unsigned int count = 0;
    for (const char c : text) {
        const std::size_t value = signs.find(c);
        if (value == std::string_view::npos) {
            break;  // the filling at the end
        }
        bits = (bits << 6U) | static_cast<std::uint32_t>(value);
        count += 6;
        if (count >= 8) {
            count -= 8;
            result += static_cast<char>(bits >> count);
        }
    }
    return result;
}

Result<LuksHeader> parse_first_version(std::string_view head) {
    constexpr std::size_t slots = 8;
    constexpr std::size_t slots_offset = 208;
    constexpr std::size_t slot_size = 48;
    constexpr std::uint64_t in_use = 0x00ac71f3;
    const std::string cipher = text_at(head, 8, name_size) + "-" + text_at(head, 40, name_size);
    const std::string hash = text_at(head, 72, name_size);
    const std::uint64_t key_size = read_big_endian<std::uint32_t>(head, 108);
    const KeyMaking digest_making{.type = "pbkdf2",
                                  .hash = hash,
                                  .salt = std::string(slice(head, 132, 32)),
                                  .iterations = read_big_endian<std::uint32_t>(head, 164)};
    LuksHeader header;
    header.cipher = cipher;
    header.offset = read_big_endian<std::uint32_t>(head, 104) * luks_sector;
    for (std::size_t i = 0; i < slots; ++i) {
        const std::string_view slot = slice(head, slots_offset + (i * slot_size), slot_size);
        if (read_big_endian<std::uint32_t>(slot, 0) != in_use) {
            continue;
        }
        KeyMaking making{.type = "pbkdf2",
                         .hash = hash,
                         .salt = std::string(slice(slot, 8, 32)),
                         .iterations = read_big_endian<std::uint32_t>(slot, 4)};
        header.slots.push_back({.making = std::move(making),
                                .cipher = cipher,
                                .cipher_key_size = key_size,
                                .offset = read_big_endian<std::uint32_t>(slot, 40) * luks_sector,
                                .key_size = key_size,
                                .stripes = read_big_endian<std::uint32_t>(slot, 44),
                                .stripes_hash = hash,
                                .digest_making = digest_making,
                                .digest = std::string(slice(head, 112, 20))});
    }
    return header;
}

// The settings of the second version: there are two copies, and each can tell whether it is damaged.
std::optional<std::string> settings_at(std::string_view head, std::size_t offset, std::string_view magic) {
    constexpr std::size_t binary_size = 4096;
    constexpr std::size_t sum_offset = 448;
    constexpr std::size_t sum_size = 64;
    const std::string_view here = slice(head, offset, head.size());
    const std::uint64_t size = read_big_endian<std::uint64_t>(here, 8);
    if (!here.starts_with(magic) || size <= binary_size || size > here.size()) {
        return std::nullopt;
    }
    std::string whole(here.substr(0, size));
    const std::string sum = whole.substr(sum_offset, sum_size);
    whole.replace(sum_offset, sum_size, sum_size, '\0');
    const std::optional<HashKind> hash = hash_by_name(text_at(whole, 72, name_size));
    if (!hash || !sum.starts_with(hash_of(*hash, whole))) {
        return std::nullopt;
    }
    return until_zero(std::string_view(whole).substr(binary_size));
}

std::optional<std::string> find_settings(std::string_view head) {
    if (std::optional<std::string> first = settings_at(head, 0, "LUKS\xba\xbe"sv)) {
        return first;
    }
    constexpr std::size_t smallest = 0x4000;
    for (std::size_t offset = smallest; offset <= largest_luks_header; offset *= 2) {
        if (std::optional<std::string> second = settings_at(head, offset, "SKUL\xba\xbe"sv)) {
            return second;
        }
    }
    return std::nullopt;
}

KeyMaking read_making(const JsonValues& values, const std::string& at) {
    const std::uint64_t passes = values.number(at + "/time");
    return {.type = values.text(at + "/type"),
            .hash = values.text(at + "/hash"),
            .salt = from_base64(values.text(at + "/salt")),
            .iterations = passes > 0 ? passes : values.number(at + "/iterations"),
            .memory = values.number(at + "/memory"),
            .lanes = values.number(at + "/cpus")};
}

Result<LuksHeader> parse_second_version(std::string_view head) {
    const std::optional<std::string> settings = find_settings(head);
    if (!settings) {
        return std::unexpected("its header is damaged");
    }
    const Result<JsonValues> values = JsonValues::parse(*settings);
    if (!values) {
        return std::unexpected(values.error());
    }
    if (!values->names("config/requirements/mandatory").empty()) {
        return std::unexpected("it is just being encrypted anew, or needs something else that is not known");
    }
    const std::string segment = "segments/0";
    if (values->names("segments").size() != 1 || values->text(segment + "/type") != "crypt" ||
        !values->names(segment + "/integrity").empty()) {
        return std::unexpected("its data is not in one piece, or has an extra check");
    }
    LuksHeader header{.slots = {},
                      .cipher = values->text(segment + "/encryption"),
                      .offset = values->number(segment + "/offset"),
                      .size = values->number(segment + "/size"),  // "dynamic" is no number, so 0
                      .first_number = values->number(segment + "/iv_tweak"),
                      .sector_size = values->number(segment + "/sector_size")};
    for (const std::string& name : values->names("digests")) {
        const std::string digest = "digests/" + name;
        if (!std::ranges::contains(values->list(digest + "/segments"), "0")) {
            continue;  // the key of something else
        }
        for (const std::string& number : values->list(digest + "/keyslots")) {
            const std::string slot = "keyslots/" + number;
            header.slots.push_back({.making = read_making(*values, slot + "/kdf"),
                                    .cipher = values->text(slot + "/area/encryption"),
                                    .cipher_key_size = values->number(slot + "/area/key_size"),
                                    .offset = values->number(slot + "/area/offset"),
                                    .key_size = values->number(slot + "/key_size"),
                                    .stripes = values->number(slot + "/af/stripes"),
                                    .stripes_hash = values->text(slot + "/af/hash"),
                                    .digest_making = read_making(*values, digest),
                                    .digest = from_base64(values->text(digest + "/digest"))});
        }
    }
    return header;
}

Result<Secret> make_key(const KeyMaking& making, std::string_view password, std::size_t length) {
    if (making.type == "pbkdf2") {
        const std::optional<HashKind> hash = hash_by_name(making.hash);
        if (!hash || making.iterations == 0 || making.iterations > most_iterations) {
            return std::unexpected("its hash " + harmless(making.hash) + " is not known here");
        }
        return pbkdf2(*hash, password, making.salt, making.iterations, length);
    }
    if (making.type != "argon2i" && making.type != "argon2id") {
        return std::unexpected("its way to make a key, " + harmless(making.type) + ", is not known here");
    }
    constexpr std::uint64_t most = std::numeric_limits<std::uint32_t>::max();
    const Argon2Cost cost{.passes = static_cast<std::uint32_t>(std::min(making.iterations, most)),
                          .memory = static_cast<std::uint32_t>(std::min(making.memory, most)),
                          .lanes = static_cast<std::uint32_t>(std::min(making.lanes, most))};
    return argon2(making.type == "argon2i" ? Argon2Kind::I : Argon2Kind::Id, cost, password, making.salt,
                  length);
}

// One bit of the material that is wrong changes the whole key: so an old slot is easy to destroy.
void spread(std::span<std::uint8_t> bytes, HashKind hash) {
    const std::size_t size = hash_size(hash);
    for (std::size_t i = 0; i * size < bytes.size(); ++i) {
        const std::span<std::uint8_t> part =
            bytes.subspan(i * size, std::min(size, bytes.size() - (i * size)));
        const auto number = std::bit_cast<std::array<char, 4>>(std::byteswap(static_cast<std::uint32_t>(i)));
        std::string input(number.begin(), number.end());
        input.append(part.begin(), part.end());
        const std::string hashed = hash_of(hash, input);
        copy_into(part, std::string_view(hashed).substr(0, part.size()));
    }
}

Secret merge_stripes(std::span<const std::uint8_t> material, std::size_t key_size, HashKind hash) {
    std::vector<std::uint8_t> key(key_size);
    for (std::size_t at = 0; at + key_size <= material.size(); at += key_size) {
        const std::span<const std::uint8_t> stripe = material.subspan(at, key_size);
        std::ranges::transform(key, stripe, key.begin(), std::bit_xor{});
        if (at + (2 * key_size) <= material.size()) {
            spread(key, hash);
        }
    }
    const std::string text(key.begin(), key.end());
    Secret result(text);
    wipe_bytes(key);
    return result;
}

// The key that this slot gives for the password; whether it is the right one is still open.
Result<Secret> open_slot(const File& device, const KeySlot& slot, std::string_view password) {
    const std::optional<HashKind> hash = hash_by_name(slot.stripes_hash);
    if (slot.cipher != only_cipher || !hash) {
        return std::unexpected("its cipher " + harmless(slot.cipher) + " is not known here");
    }
    const bool is_sane = slot.key_size > 0 && slot.key_size <= largest_key && slot.stripes > 0 &&
                         slot.stripes <= most_stripes && slot.offset <= largest_luks_header * 64 &&
                         (slot.cipher_key_size == 32 || slot.cipher_key_size == 64) &&  // AES-128, AES-256
                         !slot.digest.empty() && slot.digest.size() <= largest_digest;
    if (!is_sane) {
        return std::unexpected("its header is damaged");
    }
    const Result<Secret> slot_key = make_key(slot.making, password, slot.cipher_key_size);
    if (!slot_key) {
        return std::unexpected(slot_key.error());
    }
    const std::size_t size = slot.key_size * slot.stripes;
    const std::size_t on_disk = (size + luks_sector - 1) / luks_sector * luks_sector;
    const Result<std::string> read = read_at(device, slot.offset, on_disk);
    if (!read || read->size() != on_disk) {
        return std::unexpected("its key could not be read");
    }
    std::vector<std::uint8_t> material(read->begin(), read->end());
    if (const Status decrypted = decrypt_sectors(slot_key->view(), material); !decrypted) {
        return std::unexpected(decrypted.error());
    }
    Secret key = merge_stripes(std::span(material).first(size), slot.key_size, *hash);
    wipe_bytes(material);
    return key;
}

}  // namespace

Result<LuksHeader> parse_luks(std::string_view head) {
    const std::uint64_t version = read_big_endian<std::uint16_t>(head, 6);
    // When the first copy of the second version is damaged, even its number may be wrong.
    Result<LuksHeader> header = version == 1 && head.starts_with("LUKS\xba\xbe"sv)
                                    ? parse_first_version(head)
                                    : parse_second_version(head);
    if (!header) {
        return header;
    }
    const bool is_sane = std::has_single_bit(header->sector_size) && header->sector_size >= luks_sector &&
                         header->sector_size <= 4096 && header->offset % luks_sector == 0 &&
                         header->size % header->sector_size == 0;
    if (header->cipher != only_cipher) {
        return std::unexpected("its cipher " + harmless(header->cipher) + " is not known here");
    }
    if (!is_sane) {
        return std::unexpected("its header is damaged");
    }
    if (header->slots.empty()) {
        return std::unexpected("it has no password");
    }
    return header;
}

Result<LuksHeader> read_luks(const File& device) {
    return read_at(device, 0, 2 * largest_luks_header).and_then([](const std::string& head) {
        return parse_luks(head);
    });
}

Result<std::optional<Secret>> find_disk_key(const File& device, const LuksHeader& header,
                                            std::string_view password) {
    std::string problem;
    bool was_tried = false;
    for (const KeySlot& slot : header.slots) {
        Result<Secret> key = open_slot(device, slot, password);
        const Result<Secret> digest = key ? make_key(slot.digest_making, key->view(), slot.digest.size())
                                          : std::unexpected(key.error());
        if (!digest) {
            problem = digest.error();
            continue;  // another slot may be of a kind that is known
        }
        was_tried = true;
        if (!slot.digest.empty() && digest->view() == slot.digest) {
            return std::optional(std::move(*key));
        }
    }
    if (!problem.empty()) {
        return std::unexpected(was_tried ? "not this password, or one that could not be tried: " + problem
                                         : problem);
    }
    return std::optional<Secret>();
}

}  // namespace boot
