// Keys, from the bytes that a terminal sends for them.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace boot {

enum class Key : std::uint8_t {
    Text,
    Enter,
    Escape,
    Tab,
    Backspace,
    Delete,
    Up,
    Down,
    Left,
    Right,
    Home,
    End,
    PageUp,
    PageDown,
    Unknown
};

struct KeyPress {
    Key key = Key::Unknown;
    char letter = '\0';  // of Text
    bool operator==(const KeyPress&) const = default;
};

class KeyDecoder {
public:
    // Takes bytes, gives the keys that are complete. An escape at the end may be the start of more.
    [[nodiscard]] std::vector<KeyPress> feed(std::string_view bytes);
    // Nothing more came for a while: what waits was the key Escape itself.
    [[nodiscard]] std::vector<KeyPress> finish();

private:
    std::string waiting_;
};

}  // namespace boot
