#include "choice.hpp"

#include <fcntl.h>
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cerrno>

#include "text.hpp"

namespace boot {
namespace {

using namespace std::string_view_literals;

constexpr std::string_view default_name = "Default";
constexpr std::string_view once_name = "Once";
constexpr std::string_view wait_name = "Wait";
constexpr std::size_t largest_variable = 4096;
constexpr int usual_wait = 5;
constexpr int longest_wait = 3600;
// In front of the value: kept without power, seen while starting, seen by the running system.
constexpr std::string_view attributes = "\x07\0\0\0"sv;

// The kernel protects variables it does not know against changes by accident.
void allow_changes(const std::string& path) {
    const Result<File> file = open_file(path, O_RDONLY);
    int flags = 0;
    if (!file || ::ioctl(file->get(), FS_IOC_GETFLAGS, &flags) != 0) {
        return;  // not there, or not protected; the change itself will tell
    }
    flags &= ~FS_IMMUTABLE_FL;
    static_cast<void>(::ioctl(file->get(), FS_IOC_SETFLAGS, &flags));
}

}  // namespace

std::string write_choice(const Choice& choice) {
    return choice.system + "\n" + choice.release + "\n";
}

std::optional<Choice> parse_choice(std::string_view text) {
    const std::vector<std::string_view> lines = split(text, '\n');
    if (lines.size() != 3 || lines[0].empty() || !lines[2].empty()) {
        return std::nullopt;
    }
    return Choice{.system = std::string(lines[0]), .release = std::string(lines[1])};
}

std::string FirmwareMemory::path_of(std::string_view name) const {
    return directory_ + "/Dybbuk" + std::string(name) + "-f9fdb496-0c72-4a89-a248-8dbd4a93e34e";
}

std::string FirmwareMemory::get(std::string_view name) const {
    const Result<File> file = open_file(path_of(name), O_RDONLY);
    const std::string data = file ? read_up_to(*file, largest_variable).value_or("") : std::string();
    return std::string(slice(data, attributes.size(), largest_variable));
}

Status FirmwareMemory::set(std::string_view name, std::string_view value) const {
    const std::string path = path_of(name);
    allow_changes(path);
    const Result<File> file = open_file(path, O_WRONLY | O_CREAT);
    if (!file) {
        return std::unexpected(file.error());
    }
    // The firmware takes a variable only as one piece.
    const std::string data = std::string(attributes) + std::string(value);
    if (::write(file->get(), data.data(), data.size()) != static_cast<ssize_t>(data.size())) {
        return system_error("the memory of the firmware");
    }
    return {};
}

Status FirmwareMemory::forget(std::string_view name) const {
    const std::string path = path_of(name);
    allow_changes(path);
    if (::unlink(path.c_str()) != 0 && errno != ENOENT) {
        return system_error("the memory of the firmware");
    }
    return {};
}

std::optional<Choice> FirmwareMemory::get_default() const {
    return parse_choice(get(default_name));
}

std::optional<Choice> FirmwareMemory::get_once() const {
    return parse_choice(get(once_name));
}

std::optional<Choice> FirmwareMemory::take_once() const {
    std::optional<Choice> choice = get_once();
    if (!forget_once() || get_once()) {
        return std::nullopt;
    }
    return choice;
}

int FirmwareMemory::wait_seconds() const {
    const std::optional<std::uint64_t> seconds = to_number(get(wait_name));
    return seconds && *seconds <= longest_wait ? static_cast<int>(*seconds) : usual_wait;
}

bool FirmwareMemory::knows_of_hibernation() const {
    return open_file(directory_ + "/HibernateLocation-8cf2644b-4b0b-428f-9387-6d876050dc67", O_RDONLY)
        .has_value();
}

Status FirmwareMemory::set_choice(std::string_view name, const Choice& choice) const {
    const std::string text = write_choice(choice);
    const std::optional<Choice> read = parse_choice(text);
    // A subvolume can have a line break in its name, or a path that is longer than a variable.
    if (!read || read->system != choice.system || read->release != choice.release ||
        attributes.size() + text.size() > largest_variable) {
        return std::unexpected("the name of its subvolume cannot be written there");
    }
    return set(name, text);
}

Status FirmwareMemory::set_default(const Choice& choice) const {
    return set_choice(default_name, choice);
}

Status FirmwareMemory::set_once(const Choice& choice) const {
    return set_choice(once_name, choice);
}

Status FirmwareMemory::set_wait_seconds(int seconds) const {
    if (seconds < 0 || seconds > longest_wait) {
        return std::unexpected("the time to wait is from 0 to " + std::to_string(longest_wait) + " seconds");
    }
    return set(wait_name, std::to_string(seconds));
}

Status FirmwareMemory::forget_default() const {
    return forget(default_name);
}

Status FirmwareMemory::forget_once() const {
    return forget(once_name);
}

}  // namespace boot
