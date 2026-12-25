// How much memory there is, and how much of it the menu may take.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace boot {

// In KiB, with what the kernel can give back when it is needed.
[[nodiscard]] std::optional<std::uint64_t> available_memory();
// From here on this process gets no more than most of what is free now: asking for more is an error in the
// program, which it can tell, and not the end of the memory of the whole computer.
void limit_memory();
void lift_memory_limit();  // for a program of somebody else
// Can so much be had at once? It is really taken, and given back.
[[nodiscard]] bool has_room(std::size_t bytes);

}  // namespace boot
