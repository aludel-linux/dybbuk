// Process 1 as it really is, but with a menu that breaks each time in another way some seconds after it
// began: for tests/vm/crash.py. How often it began is kept in a file, which is in memory and outlives the
// menu.
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unistd.h>

#include <csignal>
#include <cstdlib>
#include <cstring>

#include "guard.hpp"
#include "init.hpp"
#include "memory.hpp"

namespace {

constexpr std::size_t piece = 16UL * 1024 * 1024;
int start = 0;  // the first is 1

void break_down(int /*signal*/) {
    if (start == 2) {
        void* const nowhere = ::mmap(nullptr, piece, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        *static_cast<volatile char*>(nowhere) = 1;
    }
    if (start == 1) {
        std::abort();
    }
    boot::lift_memory_limit();  // without it Linux itself has to end the program
    while (true) {
        void* const more = ::mmap(nullptr, piece, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (more != MAP_FAILED) {
            std::memset(more, 1, piece);
        }
    }
}

void menu(int ended) {
    const int file = ::open("/starts", O_RDWR | O_CREAT | O_APPEND, 0600);
    static_cast<void>(::write(file, "x", 1));
    start = static_cast<int>(::lseek(file, 0, SEEK_END));
    ::close(file);
    if (start <= 3) {
        static_cast<void>(std::signal(SIGALRM, break_down));
        // The first one still looks at the disks then, the others are seen before they break.
        const itimerval first{.it_interval = {}, .it_value = {.tv_sec = 0, .tv_usec = 100000}};
        const itimerval others{.it_interval = {}, .it_value = {.tv_sec = 4, .tv_usec = 0}};
        ::setitimer(ITIMER_REAL, start == 1 ? &first : &others, nullptr);
    }
    boot::run_menus(ended);
}

}  // namespace

int main() {
    boot::keep_running(menu);
}
