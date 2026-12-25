// Copying into a buffer that has a fixed size. More than fits in ends the program; it never writes behind the
// end.
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <ranges>
#include <span>

namespace boot {

template <typename To, typename From>
void copy_into(To&& to, const From& from) {
    std::ranges::copy(from, std::span(std::forward<To>(to)).first(std::ranges::size(from)).begin());
}

// The bytes a value is made of.
template <typename Value>
std::array<std::uint8_t, sizeof(Value)> bytes_of(const Value& value) {
    return std::bit_cast<std::array<std::uint8_t, sizeof(Value)>>(value);
}

}  // namespace boot
