// How the menu looks: text for a terminal of this size, made from what the menu knows.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "menu.hpp"

namespace boot {

struct ScreenSize {
    int columns = 80;
    int lines = 24;
};

enum class Look : std::uint8_t { Plain, Chosen, Dim, Keys, Warning };

// Everything is in one frame. A line is either inside it, or a part of the frame with something written on
// it.
enum class Place : std::uint8_t { Inside, Top, Between, Bottom };

struct ScreenLine {
    std::string text;
    Look look = Look::Plain;
    Place place = Place::Inside;
    std::string right;  // written on the frame at its other end
};

// The frame does not become wider or higher than is good to read; it stands in the middle of a large monitor.
[[nodiscard]] ScreenSize frame_size(ScreenSize whole);

// As many lines as the frame is high. With `busy`, that is said instead of what can be done.
[[nodiscard]] std::vector<ScreenLine> layout(const Menu& menu, ScreenSize whole, std::string_view busy = {});
// With the sequences that a terminal needs, written over what was there before.
[[nodiscard]] std::string render(const std::vector<ScreenLine>& lines, ScreenSize whole);

}  // namespace boot
