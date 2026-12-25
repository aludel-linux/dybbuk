// Passwords and keys. What was in one is gone from memory when it ends.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace boot {

class Secret {
public:
    static constexpr std::size_t most = 4096;

    Secret() : Secret(most, 0) {}
    [[nodiscard]] static Secret with_room(std::size_t room) { return {room, 0}; }
    explicit Secret(std::string_view text);
    Secret(Secret&& other) noexcept;
    Secret& operator=(Secret&& other) noexcept;
    Secret(const Secret&) = delete;
    Secret& operator=(const Secret&) = delete;
    ~Secret() { wipe(); }

    [[nodiscard]] Secret copy() const { return Secret(view()); }
    [[nodiscard]] std::string_view view() const { return {bytes_.data(), bytes_.size()}; }
    [[nodiscard]] std::size_t size() const { return bytes_.size(); }
    [[nodiscard]] bool empty() const { return bytes_.empty(); }
    void add(char letter);  // nothing when it is full
    void add(std::string_view text);
    void remove_last();
    void wipe();

private:
    // All the room is taken at once: when it had to grow, a copy would stay behind.
    Secret(std::size_t room, int /*unused*/) : room_(room) { bytes_.reserve(room); }
    std::size_t room_;
    std::vector<char> bytes_;
};

// Fills it with zeros, also when nobody reads it afterwards.
void wipe_bytes(std::span<std::uint8_t> bytes);

}  // namespace boot
