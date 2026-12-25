// Encrypted disks, LUKS1 and LUKS2: from their header and a password to the key of the disk. Only read.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "files.hpp"
#include "secret.hpp"

namespace boot {

// How a password becomes a key.
struct KeyMaking {
    std::string type;  // "pbkdf2", "argon2i", "argon2id"
    std::string hash;  // of pbkdf2
    std::string salt;
    std::uint64_t iterations = 0;  // or passes
    std::uint64_t memory = 0;      // KiB
    std::uint64_t lanes = 0;
};

// A place where the key of the disk lies, encrypted with a password.
struct KeySlot {
    KeyMaking making;
    std::string cipher;
    std::uint64_t cipher_key_size = 0;
    std::uint64_t offset = 0;  // bytes, on the device
    std::uint64_t key_size = 0;
    std::uint64_t stripes = 0;
    std::string stripes_hash;
    KeyMaking digest_making;  // of the key itself, to know that it is right
    std::string digest;
};

struct LuksHeader {
    std::vector<KeySlot> slots;
    // Where the data is.
    std::string cipher;
    std::uint64_t offset = 0;        // bytes
    std::uint64_t size = 0;          // bytes; 0: to the end of the device
    std::uint64_t first_number = 0;  // of the sectors, for the cipher
    std::uint64_t sector_size = 512;
};

constexpr std::size_t luks_sector = 512;  // in which the header counts
constexpr std::uint64_t largest_luks_header = 4UL * 1024 * 1024;
// From the first bytes of the device; more than there are in a header do no harm.
[[nodiscard]] Result<LuksHeader> parse_luks(std::string_view head);
[[nodiscard]] Result<LuksHeader> read_luks(const File& device);

// Nothing: it is not the password. Fails when it cannot be told.
[[nodiscard]] Result<std::optional<Secret>> find_disk_key(const File& device, const LuksHeader& header,
                                                          std::string_view password);

}  // namespace boot
