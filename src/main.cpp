#include <unistd.h>

#include <cstdio>
#include <exception>
#include <print>
#include <span>
#include <string>
#include <vector>

#include "commands.hpp"
#include "init.hpp"

int main(int count, char** values) {
    if (::getpid() == 1) {
        boot::run_as_init();
    }
    const std::span<char*> arguments(values, static_cast<std::size_t>(count));
    try {
        return boot::run_command(std::vector<std::string>(arguments.begin() + 1, arguments.end()));
    } catch (const std::exception& error) {
        std::println(stderr, "dybbuk: {}", error.what());
        return 1;
    }
}
