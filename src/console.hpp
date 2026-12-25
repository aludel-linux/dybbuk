// The monitor and the serial line, both at once.
#pragma once

#include <termios.h>

#include <chrono>
#include <string>
#include <vector>

#include "files.hpp"
#include "keys.hpp"
#include "screen.hpp"

namespace boot {

class Console {
public:
    // Opens what is there; a machine without a serial line is no failure.
    [[nodiscard]] static Console open();
    Console(Console&&) = default;
    Console& operator=(Console&&) = delete;
    Console(const Console&) = delete;
    Console& operator=(const Console&) = delete;
    ~Console() { restore(); }

    [[nodiscard]] bool has_terminal() const { return !terminals_.empty(); }
    // With `busy`: what is being done just now, instead of the keys.
    void show(const Menu& menu, std::string_view busy = {});
    // Waits at most so long for a key.
    [[nodiscard]] std::vector<KeyPress> read_keys(std::chrono::milliseconds most);
    void forget_keys();     // those that were pressed until now
    void restore();         // for whoever comes next
    void leave_as_it_is();  // only the terminals get their old behaviour back
    // Where the last key was pressed.
    [[nodiscard]] const std::string& last_used() const { return last_used_; }

private:
    struct Terminal {
        std::string path;
        File file;
        termios before{};
        KeyDecoder decoder;
    };
    Console() = default;
    void add(const char* path);
    std::vector<Terminal> terminals_;
    std::string last_used_;
};

}  // namespace boot
