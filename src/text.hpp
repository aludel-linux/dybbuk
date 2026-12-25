// Words, lines, and bytes with a known end.
#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace boot {

// Reads a number from foreign bytes; nothing when it would lie behind their end. x86-64 only, so the
// order of the bytes is the one of the processor.
template <typename Number>
[[nodiscard]] std::optional<Number> read_little(std::string_view bytes, std::size_t offset) {
    static_assert(std::is_unsigned_v<Number>);
    if (offset > bytes.size() || bytes.size() - offset < sizeof(Number)) {
        return std::nullopt;
    }
    std::array<char, sizeof(Number)> piece{};
    bytes.copy(piece.data(), piece.size(), offset);
    return std::bit_cast<Number>(piece);
}

// The part of the bytes that starts at offset, shorter or empty when they end before.
[[nodiscard]] std::string_view slice(std::string_view bytes, std::size_t offset, std::size_t length);

[[nodiscard]] bool is_digit(char c);
[[nodiscard]] bool is_name_char(char c);  // of a shell variable
[[nodiscard]] std::string_view trim(std::string_view text);
[[nodiscard]] std::vector<std::string_view> split(std::string_view text, char separator);
[[nodiscard]] std::vector<std::string_view> words(std::string_view line);
[[nodiscard]] std::string join(const std::vector<std::string>& parts, std::string_view separator);
[[nodiscard]] std::string until_zero(std::string_view bytes);
[[nodiscard]] std::string lower(std::string_view text);
// A number with nothing else around it.
[[nodiscard]] std::optional<std::uint64_t> to_number(std::string_view text);

// The first character of a text in UTF-8. What is none counts as one byte with the code 0.
struct Letter {
    char32_t code = 0;
    std::size_t length = 1;  // bytes
};
[[nodiscard]] Letter first_letter(std::string_view text);

// Text from a disk for the screen: nothing in it that a terminal would obey, and not too long (in bytes).
[[nodiscard]] std::string harmless(std::string_view text, std::size_t most = 120);

// The usual form of a UUID; empty when there are fewer than 16 bytes, or only zeros.
[[nodiscard]] std::string uuid_text(std::string_view bytes);

}  // namespace boot
