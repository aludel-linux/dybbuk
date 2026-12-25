// As much of a test framework as is needed here.
#pragma once

#include <print>
#include <source_location>
#include <string>
#include <string_view>

namespace test {

inline int passed = 0;
inline int failed = 0;

inline void check(bool is_right, std::string_view what,
                  std::source_location at = std::source_location::current()) {
    ++(is_right ? passed : failed);
    if (!is_right) {
        std::println("FAIL line {}: {}", at.line(), what);
    }
}

inline void same(std::string_view got, std::string_view wanted, std::string_view what,
                 std::source_location at = std::source_location::current()) {
    check(got == wanted,
          std::string(what) + "\n    got:    " + std::string(got) + "\n    wanted: " + std::string(wanted),
          at);
}

inline int summary() {
    std::println("{} passed, {} failed", passed, failed);
    return failed == 0 ? 0 : 1;
}

}  // namespace test
