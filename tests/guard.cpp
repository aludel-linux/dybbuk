// The menu ends in every bad way there is, and is there again each time.
#include "guard.hpp"

#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <fcntl.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

#include "check.hpp"
#include "memory.hpp"

namespace {

// Shared by all processes of one try.
struct Notes {
    std::atomic<int> starts = 0;
    std::atomic<bool> is_counted = true;
    std::atomic<bool> was_told = false;  // the program itself saw that there is no more memory
    int way = 0;
};
Notes* notes = nullptr;

int fall(int depth) {
    std::array<volatile char, 4096> room{};
    room[static_cast<std::size_t>(depth) % room.size()] = 1;
    return depth == -1 ? 0 : fall(depth + 1) + room[0];
}

void take_all() {
    boot::limit_memory();
    std::vector<std::vector<char>> all;
    try {
        while (true) {
            all.emplace_back().reserve(256UL * 1024 *
                                       1024);  // asked for, but not used: the computer has other work
        }
    } catch (const std::bad_alloc&) {
        notes->was_told = true;
        throw;
    }
}

constexpr std::array ways = {"writes where it may not",
                             "aborts",
                             "throws",
                             "throws what is no exception",
                             "is killed",
                             "just returns",
                             "ends",
                             "leaves a process behind",
                             "falls without end",
                             "takes all the memory"};

void end_badly(int way) {
    void* const nowhere = ::mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    switch (way) {
        case 0:
            *static_cast<volatile char*>(nowhere) = 1;
            break;
        case 1:
            std::abort();
        case 2:
            throw std::runtime_error("a mistake");
        case 3:
            throw 1;
        case 4:
            ::raise(SIGKILL);
            break;
        case 5:
            return;
        case 6:
            std::exit(0);
        case 7:
            if (::fork() == 0) {
                ::usleep(100000);
                ::_exit(0);
            }
            break;
        case 8:
            fall(0);
            break;
        default:
            take_all();
    }
}

void menu(int ended) {
    notes->is_counted = notes->is_counted && ended == notes->starts;
    if (++notes->starts < 3) {
        end_badly(notes->way);
        return;
    }
    ::pause();  // now it works
}

struct Try {
    pid_t guard;
    Notes* notes;
};

Try begin(int way) {
    void* const shared =
        ::mmap(nullptr, sizeof(Notes), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    notes = new (shared) Notes;
    notes->way = way;
    const pid_t guard = ::fork();
    if (guard == 0) {
        ::setpgid(0, 0);
        ::dup2(::open("/dev/null", O_WRONLY), STDERR_FILENO);  // a sanitizer would tell about all this
        boot::keep_running(menu);
    }
    ::setpgid(guard, guard);
    return {.guard = guard, .notes = notes};
}

}  // namespace

int main() {
    std::vector<Try> tries;
    for (int way = 0; way < static_cast<int>(ways.size()); ++way) {
        tries.push_back(begin(way));
    }
    constexpr int most_rounds = 200;
    for (int i = 0; i < most_rounds; ++i) {
        ::usleep(100000);
        if (std::ranges::all_of(tries, [](const Try& one) { return one.notes->starts >= 3; })) {
            break;
        }
    }
    for (std::size_t i = 0; i < tries.size(); ++i) {
        const Try& one = tries[i];
        const std::string name = std::string("the menu ") + ways.at(i);
        test::check(one.notes->starts == 3, name + ", and comes back each time");
        test::check(one.notes->is_counted, name + ", and knows how many ended before");
        test::check(::waitpid(one.guard, nullptr, WNOHANG) == 0, name + ", and process 1 lives");
        ::kill(-one.guard, SIGKILL);
        ::waitpid(one.guard, nullptr, 0);
    }
#ifndef __SANITIZE_ADDRESS__  // it takes more for itself than any limit
    test::check(tries.back().notes->was_told, "the program is told when it takes too much, and not killed");
#endif
    return test::summary();
}
