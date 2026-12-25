// Argon2, RFC 9106: makes a key out of a password, slowly and with much memory, as LUKS2 does.
#pragma once

#include <cstdint>
#include <string_view>

#include "files.hpp"
#include "secret.hpp"

namespace boot {

struct Argon2Cost {
    std::uint32_t passes = 1;
    std::uint32_t memory = 0;  // KiB
    std::uint32_t lanes = 1;   // each gets a thread
};
enum class Argon2Kind : std::uint8_t { I = 1, Id = 2 };

// Fails when there is not enough memory, or the cost is one that no program would have written.
[[nodiscard]] Result<Secret> argon2(Argon2Kind kind, const Argon2Cost& cost, std::string_view password,
                                    std::string_view salt, std::size_t length);

}  // namespace boot
