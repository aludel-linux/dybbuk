#pragma once

#include <string>
#include <vector>

namespace boot {

// The same program in a running system: shows what the menu would show, and sets what it starts.
[[nodiscard]] int run_command(const std::vector<std::string>& arguments);

}  // namespace boot
