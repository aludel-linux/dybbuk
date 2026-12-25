#include "screen.hpp"

#include <algorithm>
#include <format>
#include <iterator>
#include <utility>

#include "text.hpp"

namespace boot {
namespace {

constexpr int fewest_columns = 24;
constexpr int fewest_lines = 10;
constexpr int most_columns = 100;
constexpr int most_lines = 30;
constexpr std::size_t frame_columns = 4;  // the lines at both sides, and a space at each

// Does it take one place in every terminal, and have the letters of a monitor something like it? Others are
// two places wide, or none, and would push the frame aside.
bool takes_one_place(char32_t c) {
    const auto is_in = [c](char32_t first, char32_t last) { return c >= first && c <= last; };
    return is_in(0x20, 0x7e) || (is_in(0xa0, 0x2ff) && c != 0xad) || is_in(0x370, 0x482) ||
           is_in(0x48a, 0x52f) || is_in(0x2010, 0x2027) || c == 0x20ac || is_in(0x2500, 0x257f);
}

// Filled up or cut to this many characters; a cut one ends with '>'. Whatever the text is, the result takes
// exactly this many places.
std::string fit(std::string_view text, std::size_t columns) {
    std::string result;
    std::size_t used = 0;
    std::size_t last_begin = 0;
    while (!text.empty()) {
        if (used == columns) {
            result.resize(last_begin);
            return result + '>';
        }
        const Letter letter = first_letter(text);
        last_begin = result.size();
        result += takes_one_place(letter.code) ? text.substr(0, letter.length) : "?";
        text.remove_prefix(letter.length);
        ++used;
    }
    return result + std::string(columns - used, ' ');
}

std::size_t count_characters(std::string_view text) {
    std::size_t count = 0;
    while (!text.empty()) {
        text.remove_prefix(first_letter(text).length);
        ++count;
    }
    return count;
}

std::string repeated(std::string_view text, std::size_t times) {
    std::string result;
    for (std::size_t i = 0; i < times; ++i) {
        result += text;
    }
    return result;
}

std::string subvolume_text(const System& system) {
    return "[" + (system.subvolume.path.empty() ? "top" : harmless(system.subvolume.path)) + "]";
}

// How wide the columns of the list have to be, so that what belongs together stands below each other.
struct Columns {
    std::size_t name = 0;
    std::size_t host = 0;
    std::size_t subvolume = 0;
};

Columns measure(const Menu& menu) {
    constexpr std::size_t widest = 32;  // a longer one moves its own line only
    Columns columns;
    for (const Installation& installation : menu.installations()) {
        const System& system = installation.current;
        columns.name = std::max(columns.name, count_characters(system.name));
        columns.host = std::max(columns.host, count_characters(system.host));
        columns.subvolume = std::max(columns.subvolume, count_characters(subvolume_text(system)));
    }
    return {.name = std::min(columns.name, widest),
            .host = std::min(columns.host, widest),
            .subvolume = std::min(columns.subvolume, widest)};
}

// Two spaces between the columns.
void add_column(std::string& line, std::string_view text, std::size_t width) {
    if (width == 0) {
        return;
    }
    const std::size_t length = count_characters(text);
    line += text;
    line += std::string((length < width ? width - length : 0) + 2, ' ');
}

std::string installation_text(const Installation& installation, const Columns& columns) {
    const System& system = installation.current;
    std::string text;
    add_column(text, system.name, columns.name);
    add_column(text, system.host, columns.host);
    add_column(text, subvolume_text(system), columns.subvolume);
    if (!system.about.empty()) {
        text += system.about + "  ";
    }
    const std::size_t count = installation.snapshots.size();
    if (count > 0) {
        text += std::to_string(count) + (count == 1 ? " snapshot" : " snapshots");
    }
    return text;
}

// The part of the list around the chosen row, as much as there is room for.
struct Part {
    std::size_t first = 0;
    std::size_t count = 0;
};

Part visible_part(const Menu& menu, std::size_t rows, std::size_t room) {
    const std::size_t count = std::min(rows, room);
    const std::size_t before = std::min(menu.position(), room / 2);
    return {.first = std::min(menu.position() - before, rows - count), .count = count};
}

std::vector<ScreenLine> list_lines(const Menu& menu, const Part& part) {
    const std::vector<Menu::Row> rows = menu.rows();
    if (rows.empty()) {
        const char* const nothing = menu.locked() > 0 ? "  Nothing is open yet that has a system on it."
                                                      : "  No system was found on a btrfs file system.";
        const char* const why = menu.has_looked() ? nothing : "  The disks were not looked at.";
        return {{.text = why, .right = {}}};
    }
    const Columns columns = measure(menu);
    const std::optional<Choice>& standard = menu.default_choice();
    std::vector<ScreenLine> lines;
    for (std::size_t i = part.first; i < part.first + part.count; ++i) {
        const Menu::Row& row = rows[i];
        const bool is_last = i + 1 == rows.size() || !rows[i + 1].is_snapshot;
        std::string text = standard && standard->system == row.system->id() ? "* " : "  ";
        text += row.is_snapshot ? (is_last ? "└ " : "├ ") + row.system->about
                                : installation_text(menu.installations()[row.installation], columns);
        const Look look = row.system->problem.empty() ? Look::Plain : Look::Dim;
        lines.push_back(
            {.text = std::move(text), .look = i == menu.position() ? Look::Chosen : look, .right = {}});
    }
    return lines;
}

using Lines = std::vector<ScreenLine>;

void add(Lines& lines, std::string text, Look look = Look::Plain) {
    lines.push_back({.text = std::move(text), .look = look, .right = {}});
}

// Words that do not fit go on the next line.
void add_wrapped(Lines& lines, std::string_view text, std::size_t columns, Look look = Look::Plain) {
    std::string line;
    for (std::string_view word : words(text)) {
        const std::size_t length = count_characters(word);
        if (!line.empty() && count_characters(line) + 1 + length > columns) {
            add(lines, std::exchange(line, {}), look);
        }
        line += line.empty() ? "" : " ";
        std::size_t used = count_characters(line);
        while (!word.empty()) {  // one that is longer than a line goes on in the next
            if (used == columns) {
                add(lines, std::exchange(line, {}), look);
                used = 0;
            }
            const std::size_t letter = first_letter(word).length;
            line += word.substr(0, letter);
            word.remove_prefix(letter);
            ++used;
        }
    }
    if (!line.empty()) {
        add(lines, std::move(line), look);
    }
}

// The label is written on the frame above.
void describe_chosen(Lines& lines, std::string& label, const Menu& menu) {
    const System* const system = menu.chosen_system();
    const Kernel* const kernel = menu.chosen_kernel();
    if (system != nullptr && !system->problem.empty()) {
        label = "Cannot be started";
        add(lines, system->problem);
        return;
    }
    if (system == nullptr || kernel == nullptr) {
        return;
    }
    std::string text = "Kernel " + kernel->release;
    if (kernel->is_backup) {
        text += ", the one before";
    }
    if (!kernel->has_modules) {
        text += ", without modules";
    }
    if (system->kernels.size() > 1) {
        text += "  (" + std::to_string(menu.kernel_position() + 1) + " of " +
                std::to_string(system->kernels.size()) + ")";
    }
    label = std::move(text);
    add(lines, harmless(system->arguments, system->arguments.size()), Look::Dim);
    if (kernel->initramfs.empty()) {
        add(lines, "! There is no initramfs for it in /boot: it starts only when it has one built in.",
            Look::Warning);
    }
    if (kernel->loses_firmware) {
        add(lines, "! Built without CONFIG_KEXEC_FILE: it will not see the memory of the firmware.",
            Look::Warning);
    }
}

// What is below the list: a label for the frame between, what is to be said, and which keys there are.
struct Below {
    std::string label;
    Lines said;
    Lines keys;
};

Below editor(const Menu& menu, std::size_t columns) {
    std::string text = menu.arguments();
    // The keys work on bytes, so each has to have its place here.
    std::ranges::replace_if(text, [](char c) { return c < ' ' || c > '~'; }, '?');
    text.insert(menu.cursor(), "_");
    Below below{.label = "Arguments of the kernel, for this start only", .said = {}, .keys = {}};
    for (std::size_t at = 0; at < text.size(); at += columns) {
        add(below.said, text.substr(at, columns));
    }
    add(below.keys, "Enter: start   Esc: back", Look::Keys);
    return below;
}

Below password_prompt(const Menu& menu, const TypedPassword& password, std::size_t columns) {
    Below below{.label = "Password for the encrypted disk", .said = {}, .keys = {}};
    below.label += menu.locked() > 1 ? "s" : "";
    add_wrapped(below.said, menu.message(), columns, Look::Warning);
    const std::string_view typed = password.typed.view();
    std::string shown = password.is_visible ? std::string(typed) : std::string(typed.size(), '*');
    if (shown.size() + 1 > columns) {
        shown.erase(0, shown.size() + 1 - columns);  // the end is where one types
    }
    add(below.said, shown + "_");
    add(below.keys, "Enter: open   Tab: show or hide it   Esc: go on without", Look::Keys);
    return below;
}

Lines usual_keys(const Menu& menu) {
    Lines keys;
    add(keys, "Enter: start   Right: snapshots   k: next kernel   e: arguments", Look::Keys);
    add(keys, "b: go back to this snapshot   c: a new system out of it   s: shell", Look::Keys);
    if (menu.locked() > 0) {
        add(keys, "o: open an encrypted disk", Look::Keys);
    }
    add(keys, "d: start this by itself   u: look again   r: restart   p: switch off", Look::Keys);
    return keys;
}

Below below_list(const Menu& menu, std::size_t columns, std::string_view busy) {
    Below below;
    describe_chosen(below.said, below.label, menu);
    if (!busy.empty()) {
        below.said.clear();
        add_wrapped(below.keys, busy, columns);
        return below;
    }
    if (menu.password()) {
        return password_prompt(menu, *menu.password(), columns);
    }
    if (menu.is_editing() && !menu.question()) {
        return editor(menu, columns);
    }
    for (const std::string& note : menu.notes()) {
        add(below.said, "! " + note, Look::Warning);
    }
    add_wrapped(below.said, menu.message(), columns);
    if (const std::optional<Question>& question = menu.question()) {
        add_wrapped(below.keys, question->text, columns, Look::Warning);
        const bool can_look = question->only_look != Action::None;
        add(below.keys, can_look ? "y: yes   r: only look   any other key: no" : "y: yes   any other key: no",
            Look::Keys);
    } else if (const std::optional<int> seconds = menu.countdown()) {
        add(below.keys, "Starts in " + std::to_string(*seconds) + " s. Any key stops that.");
    } else {
        below.keys = usual_keys(menu);
    }
    return below;
}

std::string_view look_sequence(Look look) {
    switch (look) {
        case Look::Chosen:
            return "\x1b[0;7m";
        case Look::Dim:
            return "\x1b[0;2m";
        case Look::Warning:
            return "\x1b[0;31m";
        case Look::Keys:
        case Look::Plain:
            break;
    }
    return "\x1b[0m";
}

// "key: what it does   key: ...", with the keys brighter than what they do.
std::string emphasize_keys(std::string_view text) {
    constexpr std::string_view bright = "\x1b[0;1m";
    constexpr std::string_view quiet = "\x1b[0;2m";
    std::string result(bright);
    std::size_t spaces = 0;
    for (const char c : text) {
        if (c != ' ' && spaces >= 3) {
            result += bright;  // three spaces are between two keys
        }
        spaces = c == ' ' ? spaces + 1 : 0;
        result += c;
        if (c == ':') {
            result += quiet;
        }
    }
    return result;
}

// A line of the frame: "┌─ text ─────────── right ─┐".
std::string frame_line(const ScreenLine& line, std::size_t columns) {
    std::pair<std::string_view, std::string_view> corners = {"├", "┤"};
    if (line.place == Place::Top) {
        corners = {"┌", "┐"};
    } else if (line.place == Place::Bottom) {
        corners = {"└", "┘"};
    }
    const auto written = [](const std::string& text) {
        return text.empty() ? 0 : count_characters(text) + 2;
    };
    constexpr std::string_view quiet = "\x1b[0;2m";
    const std::size_t inner = columns - 4;
    std::string text = line.text;
    text = fit(text, written(text) > inner ? inner - 3 : count_characters(text));
    const std::string right = written(text) + written(line.right) + 1 > inner ? std::string() : line.right;
    std::string result = std::string(quiet) + std::string(corners.first) + "─";
    if (!text.empty()) {
        result += "\x1b[0;1m " + text + " " + std::string(quiet);
    }
    result += repeated("─", inner - written(text) - written(right));
    result += right.empty() ? std::string() : " " + right + " ";
    return result + "─" + std::string(corners.second);
}

std::string inside_line(const ScreenLine& line, std::size_t columns) {
    constexpr std::string_view edge = "\x1b[0;2m│";
    const std::string text = fit(line.text, columns - frame_columns);
    const bool is_chosen = line.look == Look::Chosen;  // it reaches to the frame
    std::string result = std::string(edge) + std::string(look_sequence(line.look)) + " ";
    result += line.look == Look::Keys ? emphasize_keys(text) : text;
    return result + (is_chosen ? " " : "\x1b[0m ") + std::string(edge);
}

std::string list_label(const Menu& menu, const Part& part) {
    const std::size_t rows = menu.rows().size();
    if (part.count < rows) {
        return std::format("{}-{} of {}", part.first + 1, part.first + part.count, rows);
    }
    const std::size_t systems = menu.installations().size();
    return systems == 0 ? "" : std::to_string(systems) + (systems == 1 ? " system" : " systems");
}

}  // namespace

ScreenSize frame_size(ScreenSize whole) {
    // The last column stays free: writing there would wrap.
    return {.columns = std::clamp(whole.columns - 1, fewest_columns, most_columns),
            .lines = std::clamp(whole.lines, fewest_lines, most_lines)};
}

std::vector<ScreenLine> layout(const Menu& menu, ScreenSize whole, std::string_view busy) {
    const ScreenSize frame = frame_size(whole);
    const auto height = static_cast<std::size_t>(frame.lines);
    Below below = below_list(menu, static_cast<std::size_t>(frame.columns) - frame_columns, busy);
    // Always there: three lines of the frame, one of the list, one between what is said and the keys. When
    // there is no room for all, the end of what is said and of the keys is what counts.
    const std::size_t room = height - 5;
    const auto cut = [](Lines& lines, std::size_t most) {
        lines.erase(lines.begin(), lines.end() - static_cast<std::ptrdiff_t>(std::min(most, lines.size())));
    };
    cut(below.keys, room);
    cut(below.said, room - below.keys.size());
    constexpr std::size_t enough = 6;
    const std::size_t left = height - 4 - below.said.size() - below.keys.size();
    const std::size_t air = left >= enough ? 1 : 0;  // above the list
    const std::size_t room_for_list = left - air;
    const Part part = visible_part(menu, menu.rows().size(), room_for_list);
    Lines lines = {{.text = "DYBBUK", .place = Place::Top, .right = list_label(menu, part)}};
    lines.resize(1 + air);
    std::ranges::move(list_lines(menu, part), std::back_inserter(lines));
    lines.resize(1 + left);
    lines.push_back({.text = below.label, .place = Place::Between, .right = {}});
    std::ranges::move(below.said, std::back_inserter(lines));
    add(lines, "");
    std::ranges::move(below.keys, std::back_inserter(lines));
    lines.push_back({.text = {}, .place = Place::Bottom, .right = {}});
    return lines;
}

std::string render(const std::vector<ScreenLine>& lines, ScreenSize whole) {
    const ScreenSize frame = frame_size(whole);
    const int left = std::max(0, (whole.columns - frame.columns) / 2);
    const int above = std::max(0, (whole.lines - static_cast<int>(lines.size())) / 2);
    std::string output;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const auto columns = static_cast<std::size_t>(frame.columns);
        output += std::format("\x1b[{};{}H", above + static_cast<int>(i) + 1, left + 1);
        output +=
            lines[i].place == Place::Inside ? inside_line(lines[i], columns) : frame_line(lines[i], columns);
    }
    return output + "\x1b[0m";
}

}  // namespace boot
