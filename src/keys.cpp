#include "keys.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

namespace boot {
namespace {

using namespace std::string_view_literals;

constexpr char escape = '\x1b';
constexpr std::size_t longest_sequence = 16;

Key key_of_sequence(std::string_view sequence) {
    constexpr std::array<std::pair<std::string_view, Key>, 17> known = {{
        {"[A", Key::Up},
        {"[B", Key::Down},
        {"[C", Key::Right},
        {"[D", Key::Left},
        {"OA", Key::Up},
        {"OB", Key::Down},
        {"OC", Key::Right},
        {"OD", Key::Left},
        {"[H", Key::Home},
        {"[F", Key::End},
        {"[1~", Key::Home},
        {"[4~", Key::End},
        {"OH", Key::Home},
        {"OF", Key::End},
        {"[3~", Key::Delete},
        {"[5~", Key::PageUp},
        {"[6~", Key::PageDown},
    }};
    const auto* const found = std::ranges::find(known, sequence, &std::pair<std::string_view, Key>::first);
    return found == known.end() ? Key::Unknown : found->second;
}

// How long the sequence behind an escape is; nothing while its end has not come.
std::optional<std::size_t> sequence_length(std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }
    if (text.front() != '[' && text.front() != 'O') {
        return 0;  // no sequence at all: the key Escape, and then something else
    }
    for (std::size_t i = 1; i < std::min(text.size(), longest_sequence); ++i) {
        if (text[i] >= '@' && text[i] <= '~') {
            return i + 1;
        }
    }
    return text.size() >= longest_sequence ? std::optional(longest_sequence) : std::nullopt;
}

KeyPress plain_key(char c) {
    switch (c) {
        case '\r':
        case '\n':
            return {.key = Key::Enter};
        case '\t':
            return {.key = Key::Tab};
        case '\b':
        case '\x7f':
            return {.key = Key::Backspace};
        default:
            break;
    }
    const bool printable = c >= ' ' && c < '\x7f';
    return printable ? KeyPress{.key = Key::Text, .letter = c} : KeyPress{};
}

}  // namespace

std::vector<KeyPress> KeyDecoder::feed(std::string_view bytes) {
    waiting_ += bytes;
    std::vector<KeyPress> keys;
    std::string_view rest = waiting_;
    while (!rest.empty()) {
        if (rest.front() != escape) {
            keys.push_back(plain_key(rest.front()));
            rest.remove_prefix(1);
            continue;
        }
        const std::optional<std::size_t> length = sequence_length(rest.substr(1));
        if (!length) {
            break;
        }
        const Key key = *length == 0 ? Key::Escape : key_of_sequence(rest.substr(1, *length));
        keys.push_back({.key = key});
        rest.remove_prefix(1 + *length);
    }
    waiting_ = std::string(rest);
    return keys;
}

std::vector<KeyPress> KeyDecoder::finish() {
    const bool waits = !waiting_.empty();
    waiting_.clear();
    return waits ? std::vector<KeyPress>{{.key = Key::Escape}} : std::vector<KeyPress>{};
}

}  // namespace boot
