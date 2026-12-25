#include "guard.hpp"

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <ctime>
#include <exception>

namespace boot {
namespace {

[[noreturn]] void run(MenuProcess menu, int ended) {
    try {
        menu(ended);
    } catch (const std::exception&) {  // it ends, and with it goes all that it had
        ::_exit(2);
    }
    ::_exit(1);
}

// Others whose parent has ended come to process 1 too.
void wait_for_end(pid_t child) {
    pid_t ended = 0;
    while (ended != child && (ended >= 0 || errno == EINTR)) {
        ended = ::waitpid(-1, nullptr, 0);
    }
}

}  // namespace

// Nothing here takes memory, so nothing here can fail for want of it.
void keep_running(MenuProcess menu) {
    constexpr timespec pause{.tv_sec = 1, .tv_nsec = 0};
    constexpr int most_counted = 1000;
    for (int ended = 0;; ended = std::min(ended + 1, most_counted)) {  // process 1 must not end
        const pid_t child = ::fork();
        if (child == 0) {
            run(menu, ended);
        }
        if (child > 0) {
            wait_for_end(child);
        }
        ::nanosleep(&pause, nullptr);
    }
}

}  // namespace boot
