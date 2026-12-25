// Hashes that LUKS uses: SHA-1, SHA-256, SHA-512, PBKDF2 with them, and BLAKE2b for Argon2.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "secret.hpp"

namespace boot {

enum class HashKind : std::uint8_t { Sha1, Sha256, Sha512 };
[[nodiscard]] std::optional<HashKind> hash_by_name(std::string_view name);  // "sha256"
[[nodiscard]] std::size_t hash_size(HashKind kind);
[[nodiscard]] std::string hash_of(HashKind kind, std::string_view data);
// RFC 8018, with HMAC.
[[nodiscard]] Secret pbkdf2(HashKind kind, std::string_view password, std::string_view salt,
                            std::uint64_t iterations, std::size_t length);

// RFC 7693, without a key. At most 64 bytes.
[[nodiscard]] std::string blake2b(std::string_view data, std::size_t length);

}  // namespace boot
