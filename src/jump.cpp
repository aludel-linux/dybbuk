#include "jump.hpp"

#include <fcntl.h>
#include <linux/kexec.h>
#include <linux/reboot.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <optional>

#include "memory.hpp"

namespace boot {
namespace {

constexpr std::size_t largest_initramfs = 1024UL * 1024 * 1024;
constexpr std::size_t piece = 1024UL * 1024;
constexpr std::size_t alignment = 4;  // one initramfs behind another begins at such a place
constexpr std::size_t gap = 4;        // zeros in any case: they end one that is packed with lz4

Status append(const File& to, const File& from, const std::string& name) {
    std::size_t copied = 0;
    while (copied <= largest_initramfs) {
        const Result<std::string> data = read_up_to(from, piece);
        if (!data) {
            return std::unexpected(name + ": " + data.error());
        }
        if (data->empty()) {
            break;
        }
        if (const Status written = write_all(to, *data); !written) {
            return written;
        }
        copied += data->size();
    }
    if (copied == 0 || copied > largest_initramfs) {
        return std::unexpected(name + (copied == 0 ? " is empty" : " is too large"));
    }
    return write_all(to, std::string(((alignment - (copied % alignment)) % alignment) + gap, '\0'));
}

constexpr const char* joined_path = "/run/initramfs";

// What was secret in it is overwritten: its memory is not cleared when the file goes.
Status remove_joined(std::size_t secret_size) {
    if (::access(joined_path, F_OK) != 0) {
        return {};  // it was never made
    }
    const Result<File> file = open_file(joined_path, O_WRONLY);
    struct stat status{};
    if (!file || ::fstat(file->get(), &status) != 0) {
        return file ? system_error(joined_path) : std::unexpected(file.error());
    }
    secret_size = std::min(secret_size, static_cast<std::size_t>(status.st_size));  // it may have been cut
    if (::lseek(file->get(), -static_cast<off_t>(secret_size), SEEK_END) < 0) {
        return system_error(joined_path);
    }
    if (const Status written = write_all(*file, std::string(secret_size, '\0')); !written) {
        return written;
    }
    return ::unlink(joined_path) == 0 ? Status() : system_error(joined_path);
}

// All parts in one file. It is in memory, and closed for writing: the kernel takes no other.
Result<File> join_initramfs(const Tree& boot, const std::vector<std::string>& parts, const Secret& more) {
    const Result<File> joined = open_file(joined_path, O_WRONLY | O_CREAT | O_TRUNC);
    if (!joined) {
        return std::unexpected(joined.error());
    }
    for (const std::string& part : parts) {
        const Result<File> file = boot.open(part);
        const Status added = file ? append(*joined, *file, part) : std::unexpected(file.error());
        if (!added) {
            return std::unexpected(added.error());
        }
    }
    if (const Status added = write_all(*joined, more.view()); !added) {
        return std::unexpected(added.error());
    }
    return open_file(joined_path, O_RDONLY);
}

Status load_files(const File& image, const File& initramfs, const std::string& arguments) {
    const unsigned long flags = initramfs.is_open() ? 0 : KEXEC_FILE_NO_INITRAMFS;
    const std::size_t length = arguments.size() + 1;  // with the zero at the end
    if (::syscall(SYS_kexec_file_load, image.get(), initramfs.get(), length, arguments.c_str(), flags) != 0) {
        return system_error("the kernel was not taken");
    }
    return {};
}

// While Linux takes them, it holds every file three times: as it lies in memory, as it reads it, and at the
// place from which it will start.
Status check_memory(const Tree& boot, const File& image, const Kernel& kernel) {
    constexpr std::uint64_t times = 3;
    constexpr std::uint64_t unpacked = 128UL * 1024 * 1024;  // what the kernel needs beside its file
    std::uint64_t whole = size_of(image).value_or(0);
    for (const std::string& part : kernel.initramfs) {
        whole += boot.open(part).and_then(size_of).value_or(0);  // what cannot be read is told later
    }
    const std::uint64_t needed = ((times * whole) + unpacked) / 1024;
    const std::optional<std::uint64_t> available = available_memory();
    if (available && *available < needed) {
        return std::unexpected("it needs " + std::to_string(needed / 1024) + " MiB of memory");
    }
    return {};
}

}  // namespace

Status load_kernel(const Tree& boot, const Kernel& kernel, const std::string& arguments, const Secret& more) {
    const Result<File> image = boot.open(kernel.image);
    if (!image) {
        return std::unexpected(image.error());
    }
    if (const Status enough = check_memory(boot, *image, kernel); !enough) {
        return enough;
    }
    if (kernel.initramfs.empty()) {
        return load_files(*image, File(), arguments);
    }
    const Result<File> initramfs = join_initramfs(boot, kernel.initramfs, more);
    if (!initramfs) {
        const Status removed = remove_joined(more.size());
        return std::unexpected(initramfs.error() + (removed ? "" : ", and a part of it is left in memory"));
    }
    const Status loaded = load_files(*image, *initramfs, arguments);
    const Status removed = remove_joined(more.size());
    return loaded ? removed : loaded;
}

Status jump() {
    static_cast<void>(::reboot(LINUX_REBOOT_CMD_KEXEC));
    return system_error("the jump into the kernel");
}

}  // namespace boot
