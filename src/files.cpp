#include "files.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <linux/openat2.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <memory>
#include <utility>

namespace boot {
namespace {

constexpr std::size_t largest_settings_file = 1024UL * 1024;
constexpr std::size_t most_names = 65536;
constexpr int most_interruptions = 100;

// read(2) that is not disturbed by signals.
ssize_t read_once(int descriptor, char* to, std::size_t length) {
    ssize_t got = -1;
    for (int attempt = 0; attempt < most_interruptions; ++attempt) {
        got = ::read(descriptor, to, length);
        if (got >= 0 || errno != EINTR) {
            break;
        }
    }
    return got;
}

struct CloseDirectory {
    void operator()(DIR* directory) const { ::closedir(directory); }
};

}  // namespace

std::unexpected<std::string> system_error(std::string_view what) {
    const int error = errno;
    return std::unexpected(std::string(what) + ": " + std::strerror(error));
}

File::File(File&& other) noexcept : descriptor_(std::exchange(other.descriptor_, -1)) {}

File& File::operator=(File&& other) noexcept {
    std::swap(descriptor_, other.descriptor_);
    return *this;
}

File::~File() {
    if (is_open()) {
        ::close(descriptor_);
    }
}

Result<File> open_file(const std::string& path, int flags) {
    File file(::open(path.c_str(), flags | O_CLOEXEC | O_NOCTTY, 0600));
    if (!file.is_open()) {
        return system_error(path);
    }
    return file;
}

Result<std::string> read_up_to(const File& file, std::size_t most) {
    std::string data;
    std::array<char, 65536> buffer{};
    while (data.size() < most) {
        const ssize_t got = read_once(file.get(), buffer.data(), std::min(buffer.size(), most - data.size()));
        if (got < 0) {
            return system_error("reading");
        }
        if (got == 0) {
            break;
        }
        data.append(buffer.data(), static_cast<std::size_t>(got));
    }
    return data;
}

Result<std::string> read_at(const File& file, std::uint64_t offset, std::size_t length) {
    std::string data(length, '\0');
    const ssize_t got = ::pread(file.get(), data.data(), length, static_cast<off_t>(offset));
    if (got < 0) {
        return system_error("reading");
    }
    data.resize(static_cast<std::size_t>(got));
    return data;
}

Result<std::uint64_t> size_of(const File& file) {
    struct stat status{};
    if (::fstat(file.get(), &status) != 0) {
        return system_error("reading");
    }
    return static_cast<std::uint64_t>(std::max<off_t>(status.st_size, 0));
}

Status write_all(const File& file, std::string_view data) {
    while (!data.empty()) {
        const ssize_t done = ::write(file.get(), data.data(), data.size());
        if (done <= 0) {
            return system_error("writing");
        }
        data.remove_prefix(static_cast<std::size_t>(done));
    }
    return {};
}

Result<Tree> Tree::at(const std::string& path) {
    return open_file(path, O_RDONLY | O_DIRECTORY).transform([](File file) { return Tree(std::move(file)); });
}

Result<File> Tree::open_with(const std::string& path, int flags) const {
    open_how how{};
    how.flags = static_cast<decltype(how.flags)>(flags | O_CLOEXEC | O_NOCTTY | O_NONBLOCK);
    how.mode = (flags & O_CREAT) != 0 ? 0600 : 0;
    how.resolve = RESOLVE_IN_ROOT | RESOLVE_NO_MAGICLINKS;
    const long descriptor = ::syscall(SYS_openat2, directory_.get(), path.c_str(), &how, sizeof how);
    if (descriptor < 0) {
        return system_error(path);
    }
    return File(static_cast<int>(descriptor));
}

Result<Tree> Tree::below(const std::string& path) const {
    return open_with(path, O_RDONLY | O_DIRECTORY).transform([](File file) { return Tree(std::move(file)); });
}

Result<File> Tree::open(const std::string& path) const {
    Result<File> file = open_with(path, O_RDONLY);
    if (!file) {
        return file;
    }
    struct stat status{};
    if (::fstat(file->get(), &status) != 0) {
        return system_error(path);
    }
    if (!S_ISREG(status.st_mode)) {
        return std::unexpected(path + " is not a file");
    }
    return file;
}

Result<File> Tree::open_directory(const std::string& path) const {
    return open_with(path, O_RDONLY | O_DIRECTORY);
}

Status Tree::write(const std::string& path, std::string_view text) const {
    const Result<File> file = open_with(path, O_WRONLY | O_CREAT | O_TRUNC);
    if (!file) {
        return std::unexpected(file.error());
    }
    return write_all(*file, text);
}

std::string Tree::text(const std::string& path) const {
    const Result<File> file = open(path);
    if (!file) {
        return {};
    }
    std::string data = read_up_to(*file, largest_settings_file + 1).value_or("");
    if (data.size() > largest_settings_file) {
        data.clear();
    }
    return data;
}

std::vector<std::string> Tree::names(const std::string& path) const {
    std::vector<std::string> found;
    const Result<File> file = open_with(path, O_RDONLY | O_DIRECTORY);
    if (!file) {
        return found;
    }
    const int copy = ::fcntl(file->get(), F_DUPFD_CLOEXEC, 0);
    const std::unique_ptr<DIR, CloseDirectory> directory(copy < 0 ? nullptr : ::fdopendir(copy));
    if (!directory) {
        return found;
    }
    while (found.size() < most_names) {
        const dirent* const entry = ::readdir(directory.get());
        if (entry == nullptr) {
            break;
        }
        const std::string name = entry->d_name;
        if (name != "." && name != "..") {
            found.push_back(name);
        }
    }
    std::ranges::sort(found);
    return found;
}

bool Tree::has_file(const std::string& path) const {
    const Result<File> file = open(path);
    struct stat status{};
    return file && ::fstat(file->get(), &status) == 0 && status.st_size > 0;
}

}  // namespace boot
