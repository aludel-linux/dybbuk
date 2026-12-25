#include "console.hpp"

#include <fcntl.h>
#include <linux/kd.h>
#include <linux/serial.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <array>
#include <cstring>
#include <utility>

namespace boot {
namespace {

// Is there really a serial line behind this device? A terminal of the monitor is not asked.
bool is_missing_serial_line(const File& file) {
    serial_struct serial{};
    return ::ioctl(file.get(), TIOCGSERIAL, &serial) == 0 && serial.type == PORT_UNKNOWN;
}

ScreenSize screen_size(const File& file) {
    winsize size{};
    if (::ioctl(file.get(), TIOCGWINSZ, &size) != 0 || size.ws_col == 0 || size.ws_row == 0) {
        return {};  // a serial line does not know
    }
    return {.columns = size.ws_col, .lines = size.ws_row};
}

// Gives up when the terminal takes nothing: nobody may be at the other end of a serial line.
void write_patiently(const File& file, std::string_view text) {
    constexpr int most_attempts = 1000;
    constexpr int patience = 500;  // milliseconds
    for (int attempt = 0; attempt < most_attempts && !text.empty(); ++attempt) {
        pollfd waiting{.fd = file.get(), .events = POLLOUT, .revents = 0};
        if (::poll(&waiting, 1, patience) != 1) {
            return;
        }
        const ssize_t done = ::write(file.get(), text.data(), text.size());
        if (done > 0) {
            text.remove_prefix(static_cast<std::size_t>(done));
        }
    }
}

// As a shell expects it, also when a menu before this one could not put it back.
termios usual(termios terminal) {
    terminal.c_iflag |= BRKINT | ICRNL | IXON;
    terminal.c_oflag |= OPOST | ONLCR;
    terminal.c_lflag |= ISIG | ICANON | ECHO | ECHOE | ECHOK | IEXTEN;
    return terminal;
}

constexpr const char* monitor_path = "/dev/tty1";

// The monitor: black, a warm white, and one red for what one has to look at. The numbers are those of the
// colours of a terminal: 0 black, 1 red, 7 the text, 8 quiet text, f bright text.
constexpr std::string_view colours =
    "\x1b]P0000000\x1b]P1c8453b\x1b]P7c9c4ba\x1b]P88d887e\x1b]Pff6f2e9\x1b[0m";
constexpr std::string_view usual_colours = "\x1b]R";

// On a monitor with many points the usual letters are too small to be read from a chair.
void choose_letters(const File& terminal) {
    constexpr int many = 200;  // of the small letters in a line
    std::array<unsigned char, 16> name{'T', 'E', 'R', '1', '6', 'x', '3', '2'};
    console_font_op request{};
    request.op = KD_FONT_OP_SET_DEFAULT;
    request.data = name.data();
    if (screen_size(terminal).columns >= many) {
        static_cast<void>(::ioctl(terminal.get(), KDFONTOP, &request));  // else the small ones stay
    }
}

}  // namespace

Console Console::open() {
    Console console;
    console.add(monitor_path);
    console.add("/dev/ttyS0");
    return console;
}

void Console::add(const char* path) {
    Result<File> file = open_file(path, O_RDWR | O_NONBLOCK);
    termios before{};
    if (!file || is_missing_serial_line(*file) || ::tcgetattr(file->get(), &before) != 0) {
        return;
    }
    before = usual(before);
    termios raw = before;
    ::cfmakeraw(&raw);
    if (::tcsetattr(file->get(), TCSAFLUSH, &raw) != 0) {
        return;
    }
    if (std::string_view(path) == monitor_path) {
        choose_letters(*file);
        write_patiently(*file, colours);
    }
    write_patiently(*file, "\x1b[?25l\x1b[2J");
    terminals_.push_back({.path = path, .file = std::move(*file), .before = before, .decoder = {}});
}

void Console::show(const Menu& menu, std::string_view busy) {
    for (const Terminal& terminal : terminals_) {
        const ScreenSize size = screen_size(terminal.file);
        write_patiently(terminal.file, render(layout(menu, size, busy), size));
    }
}

std::vector<KeyPress> Console::read_keys(std::chrono::milliseconds most) {
    constexpr int escape_pause = 50;  // milliseconds within which the rest of a sequence comes
    std::vector<pollfd> waiting;
    waiting.reserve(terminals_.size());
    for (const Terminal& terminal : terminals_) {
        waiting.push_back({.fd = terminal.file.get(), .events = POLLIN, .revents = 0});
    }
    std::vector<KeyPress> keys;
    if (::poll(waiting.data(), waiting.size(), static_cast<int>(most.count())) <= 0) {
        return keys;
    }
    for (Terminal& terminal : terminals_) {
        std::array<char, 256> buffer{};
        pollfd one{.fd = terminal.file.get(), .events = POLLIN, .revents = 0};
        constexpr int most_reads = 16;
        for (int i = 0; i < most_reads && ::poll(&one, 1, i == 0 ? 0 : escape_pause) == 1; ++i) {
            const ssize_t got = ::read(terminal.file.get(), buffer.data(), buffer.size());
            if (got <= 0) {
                break;
            }
            last_used_ = terminal.path;
            keys.append_range(terminal.decoder.feed({buffer.data(), static_cast<std::size_t>(got)}));
            ::explicit_bzero(buffer.data(), buffer.size());  // it may have been a password
        }
        keys.append_range(terminal.decoder.finish());
    }
    return keys;
}

void Console::forget_keys() {
    for (Terminal& terminal : terminals_) {
        static_cast<void>(::tcflush(terminal.file.get(), TCIFLUSH));
        static_cast<void>(terminal.decoder.finish());
    }
}

void Console::restore() {
    for (const Terminal& terminal : terminals_) {
        if (terminal.path == monitor_path) {
            write_patiently(terminal.file, usual_colours);
        }
        write_patiently(terminal.file, "\x1b[0m\x1b[2J\x1b[H\x1b[?25h");
        static_cast<void>(::tcsetattr(terminal.file.get(), TCSADRAIN, &terminal.before));
    }
    terminals_.clear();
}

void Console::leave_as_it_is() {
    for (const Terminal& terminal : terminals_) {
        static_cast<void>(::tcsetattr(terminal.file.get(), TCSADRAIN, &terminal.before));
    }
    terminals_.clear();
}

}  // namespace boot
