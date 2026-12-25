#include "memory.hpp"

#include <fcntl.h>
#include <pthread.h>
#include <sys/resource.h>

#include <cstring>
#include <new>
#include <string>
#include <vector>

#include "files.hpp"
#include "text.hpp"

namespace boot {

std::optional<std::uint64_t> available_memory() {
    const Result<File> file = open_file("/proc/meminfo", O_RDONLY);
    const std::string text = file ? read_up_to(*file, 65536).value_or("") : std::string();
    for (const std::string_view line : split(text, '\n')) {
        const std::vector<std::string_view> fields = words(line);
        if (fields.size() >= 2 && fields[0] == "MemAvailable:") {
            return to_number(fields[1]);
        }
    }
    return std::nullopt;
}

void limit_memory() {
    constexpr std::uint64_t kib = 1024;
    constexpr std::size_t stack_of_thread = 256UL * 1024;  // or each of them would count with 8 MiB
    if (const std::optional<std::uint64_t> available = available_memory()) {
        const rlim_t most = *available * kib / 8 * 7;
        const rlimit limit{.rlim_cur = most, .rlim_max = RLIM_INFINITY};
        static_cast<void>(::setrlimit(RLIMIT_DATA, &limit));
    }
    pthread_attr_t attributes{};
    if (::pthread_attr_init(&attributes) == 0) {
        static_cast<void>(::pthread_attr_setstacksize(&attributes, stack_of_thread));
        static_cast<void>(::pthread_setattr_default_np(&attributes));
        static_cast<void>(::pthread_attr_destroy(&attributes));
    }
}

void lift_memory_limit() {
    const rlimit none{.rlim_cur = RLIM_INFINITY, .rlim_max = RLIM_INFINITY};
    static_cast<void>(::setrlimit(RLIMIT_DATA, &none));
}

bool has_room(std::size_t bytes) {
    try {
        std::vector<char> room(bytes);
        ::explicit_bzero(room.data(), room.size());  // so that the compiler cannot leave it out
        return true;
    } catch (const std::bad_alloc&) {
        return false;
    }
}

}  // namespace boot
