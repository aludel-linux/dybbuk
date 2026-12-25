#include "text.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>

namespace boot {
namespace {

constexpr std::string_view blanks = " \t\r\n";
constexpr std::size_t uuid_size = 16;

}  // namespace

std::string_view slice(std::string_view bytes, std::size_t offset, std::size_t length) {
    if (offset >= bytes.size()) {
        return {};
    }
    return bytes.substr(offset, length);
}

bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

bool is_name_char(char c) {
    return is_digit(c) || c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

std::string_view trim(std::string_view text) {
    const std::size_t first = text.find_first_not_of(blanks);
    if (first == std::string_view::npos) {
        return {};
    }
    const std::size_t last = text.find_last_not_of(blanks);
    return text.substr(first, last - first + 1);
}

std::vector<std::string_view> split(std::string_view text, char separator) {
    std::vector<std::string_view> parts;
    std::size_t begin = 0;
    while (begin <= text.size()) {
        const std::size_t end = std::min(text.find(separator, begin), text.size());
        parts.push_back(text.substr(begin, end - begin));
        begin = end + 1;
    }
    return parts;
}

std::vector<std::string_view> words(std::string_view line) {
    std::vector<std::string_view> found;
    std::size_t begin = line.find_first_not_of(blanks);
    while (begin != std::string_view::npos) {
        const std::size_t end = std::min(line.find_first_of(blanks, begin), line.size());
        found.push_back(line.substr(begin, end - begin));
        begin = line.find_first_not_of(blanks, end);
    }
    return found;
}

std::string join(const std::vector<std::string>& parts, std::string_view separator) {
    std::string all;
    for (const std::string& part : parts) {
        if (!all.empty()) {
            all += separator;
        }
        all += part;
    }
    return all;
}

std::string until_zero(std::string_view bytes) {
    return std::string(bytes.substr(0, bytes.find('\0')));
}

std::string lower(std::string_view text) {
    std::string result(text);
    for (char& c : result) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return result;
}

std::optional<std::uint64_t> to_number(std::string_view text) {
    constexpr std::uint64_t largest = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t value = 0;
    for (const char c : text) {
        const auto digit = static_cast<std::uint64_t>(c - '0');
        if (!is_digit(c) || value > (largest - digit) / 10) {
            return std::nullopt;
        }
        value = (value * 10) + digit;
    }
    return text.empty() ? std::nullopt : std::optional(value);
}

Letter first_letter(std::string_view text) {
    constexpr std::array<char32_t, 5> smallest = {0, 0, 0x80, 0x800, 0x10000};  // for each length
    constexpr char32_t largest = 0x10ffff;
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(text[i]); };
    if (text.empty() || byte(0) < 0x80) {
        return {.code = text.empty() ? 0U : byte(0), .length = 1};
    }
    const auto length = static_cast<std::size_t>(std::countl_one(byte(0)));
    if (length < 2 || length >= smallest.size() || length > text.size()) {
        return {};
    }
    char32_t code = byte(0) & (0x7fU >> length);
    for (std::size_t i = 1; i < length; ++i) {
        if ((byte(i) & 0xc0U) != 0x80) {
            return {};
        }
        code = (code << 6U) | (byte(i) & 0x3fU);
    }
    const bool is_half = code >= 0xd800 && code < 0xe000;  // of a pair in UTF-16
    return code < smallest.at(length) || code > largest || is_half ? Letter{}
                                                                   : Letter{.code = code, .length = length};
}

std::string harmless(std::string_view text, std::size_t most) {
    // Those that change the direction of what is written, or are not seen at all.
    const auto is_hidden = [](char32_t c) {
        return (c >= 0x200b && c <= 0x200f) || (c >= 0x2028 && c <= 0x202e) || (c >= 0x2060 && c <= 0x206f) ||
               c == 0xfeff;
    };
    std::string result;
    while (!text.empty()) {
        const Letter letter = first_letter(text);
        if (result.size() + letter.length > most) {
            break;
        }
        const bool is_order = letter.code < 0x20 || (letter.code >= 0x7f && letter.code < 0xa0);
        result += is_order || is_hidden(letter.code) ? "?" : text.substr(0, letter.length);
        text.remove_prefix(letter.length);
    }
    return result;
}

std::string uuid_text(std::string_view bytes) {
    constexpr std::string_view hex = "0123456789abcdef";
    const std::string_view uuid = bytes.substr(0, uuid_size);
    if (uuid.size() < uuid_size || uuid.find_first_not_of('\0') == std::string_view::npos) {
        return {};
    }
    std::string text;
    for (std::size_t i = 0; i < uuid_size; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            text += '-';
        }
        const auto byte = static_cast<unsigned char>(uuid[i]);
        text += hex[byte >> 4U];
        text += hex[byte & 15U];
    }
    return text;
}

}  // namespace boot
