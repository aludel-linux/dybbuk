#include "settings.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "text.hpp"

namespace boot {
namespace {

using namespace std::string_view_literals;

// $NAME or ${NAME} at the beginning of the text: the name, and how many characters it takes.
struct Reference {
    std::string_view name;
    std::size_t length = 0;
};

std::optional<Reference> parse_reference(std::string_view text) {
    if (!text.starts_with('$')) {
        return std::nullopt;
    }
    const bool braces = text.starts_with("${");
    const std::size_t begin = braces ? 2 : 1;
    std::size_t end = begin;
    while (end < text.size() && is_name_char(text[end])) {
        ++end;
    }
    const bool closed = !braces || (end < text.size() && text[end] == '}');
    if (end == begin || !closed) {
        return std::nullopt;
    }
    return Reference{.name = text.substr(begin, end - begin), .length = braces ? end + 1 : end};
}

// Between double quotes a backslash stays, unless one of these follows.
bool is_escape(char quote, char next) {
    return quote == '\0' || (quote == '"' && "\"\\$`"sv.contains(next));
}

// The kernel takes "root=x" in quotes for root=x as well.
std::string without_quotes(std::string text) {
    std::erase(text, '"');
    return text;
}

bool chooses_root(std::string_view argument) {
    constexpr std::array names = {"root="sv, "rootfstype="sv, "BOOT_IMAGE="sv, "initrd="sv};
    return std::ranges::any_of(names, [&](std::string_view name) { return argument.starts_with(name); });
}

bool chooses_subvolume_by_name_or_number(std::string_view flag) {
    return flag.starts_with("subvol=") || flag.starts_with("subvolid=");
}

bool chooses_subvolume(std::string_view flag) {
    return chooses_subvolume_by_name_or_number(flag) || flag == "ro" || flag == "rw";
}

// By name when it is a simple one: what means something else to the kernel (a blank, a quote, the byte 0xa0
// in some letters) or to the scripts of an initramfs cannot be written there. The number always can.
std::string subvolume_flag(const Subvolume& root) {
    const bool writable = std::ranges::all_of(
        root.path, [](char c) { return is_name_char(c) || std::string_view("@/.-+:").contains(c); });
    if (root.path.empty() || !writable) {
        return "subvolid=" + std::to_string(root.id);
    }
    return "subvol=/" + root.path;
}

}  // namespace

ShellVariables ShellVariables::parse(std::string_view text) {
    ShellVariables variables;
    for (const std::string_view line : split(text, '\n')) {
        variables.take_line(trim(line));
    }
    return variables;
}

std::string ShellVariables::get(std::string_view name) const {
    const auto found = values_.find(name);
    return found == values_.end() ? std::string() : found->second;
}

void ShellVariables::take_line(std::string_view line) {
    constexpr std::string_view prefix = "export ";
    if (line.starts_with(prefix)) {
        line = trim(line.substr(prefix.size()));
    }
    const std::size_t equals = line.find('=');
    if (equals == std::string_view::npos) {
        return;
    }
    std::string_view name = line.substr(0, equals);
    const bool appends = name.ends_with('+');
    if (appends) {
        name.remove_suffix(1);
    }
    if (name.empty() || !std::ranges::all_of(name, is_name_char)) {
        return;
    }
    const std::optional<std::string> value = expand(line.substr(equals + 1));
    if (value) {
        values_[std::string(name)] = appends ? get(name) + *value : *value;
    }
}

std::optional<std::string> ShellVariables::expand(std::string_view value) const {
    std::string result;
    char quote = '\0';
    std::size_t at = 0;
    while (at < value.size()) {
        const char c = value[at];
        const bool opens = quote == '\0' && (c == '"' || c == '\'');
        const bool closes = quote != '\0' && c == quote;
        if (opens || closes) {
            quote = opens ? c : '\0';
        } else if (quote == '\0' && " \t#;"sv.contains(c)) {
            break;
        } else if (c == '\\' && at + 1 < value.size() && is_escape(quote, value[at + 1])) {
            ++at;
            result += value[at];
        } else if (quote != '\'' && (c == '$' || c == '`')) {
            const std::optional<Reference> reference = parse_reference(value.substr(at));
            if (!reference) {
                return std::nullopt;  // a command
            }
            result += get(reference->name);
            at += reference->length - 1;
        } else {
            result += c;
        }
        ++at;
    }
    return result;
}

std::string MountEntry::subvolume() const {
    constexpr std::string_view name = "subvol=";
    std::string_view path;
    for (const std::string_view option : options) {
        if (option.starts_with(name)) {
            path = option.substr(name.size());
        }
    }
    path.remove_prefix(std::min(path.find_first_not_of('/'), path.size()));
    return std::string(path);
}

bool means_uuid(std::string_view source, const std::string& uuid) {
    const std::string wanted = lower(source);
    const std::string known = lower(uuid);
    return !known.empty() && (wanted == "uuid=" + known || wanted == "/dev/disk/by-uuid/" + known);
}

std::vector<MountEntry> parse_fstab(std::string_view text) {
    constexpr std::size_t needed_fields = 3;  // the options can be left out
    std::vector<MountEntry> entries;
    for (const std::string_view line : split(text, '\n')) {
        const std::vector<std::string_view> fields = words(line);
        if (fields.size() < needed_fields || fields[0].starts_with('#')) {
            continue;
        }
        const std::size_t end = std::max<std::size_t>(fields[1].find_last_not_of('/') + 1, 1);
        MountEntry entry{.source = std::string(fields[0]),
                         .target = std::string(fields[1].substr(0, end)),  // "/usr/" is "/usr"
                         .type = std::string(fields[2]),
                         .options = {}};
        const std::string_view given = fields.size() > needed_fields ? fields[needed_fields] : "";
        for (const std::string_view option : split(given, ',')) {
            entry.options.emplace_back(option);
        }
        entries.push_back(std::move(entry));
    }
    return entries;
}

bool MountEntry::is_by_number() const {
    return std::ranges::any_of(options,
                               [](const std::string& option) { return option.starts_with("subvolid="); });
}

std::string fstab_with_root(std::string_view text, const std::string& subvolume) {
    std::string result;
    for (const std::string_view line : split(trim(text), '\n')) {
        const std::vector<MountEntry> entry = parse_fstab(line);
        if (entry.empty() || entry.front().target != "/") {
            (result += line) += '\n';
            continue;
        }
        std::vector<std::string> options = entry.front().options;
        std::erase_if(options, chooses_subvolume_by_name_or_number);
        options.push_back("subvol=/" + subvolume);
        result += entry.front().source + " / " + entry.front().type + " " + join(options, ",") + " 0 0\n";
    }
    return result;
}

std::vector<std::string> split_arguments(std::string_view line) {
    std::vector<std::string> arguments;
    std::string current;
    bool quoted = false;
    for (const char c : line) {
        if (c == '"') {
            quoted = !quoted;
        }
        const bool blank = c == ' ' || c == '\t' || c == '\n' || c == '\r';
        if (!blank) {
            current += c;
        } else if (quoted) {
            current += ' ';
        } else if (!current.empty()) {
            arguments.push_back(std::exchange(current, {}));
        }
    }
    if (!current.empty()) {
        arguments.push_back(current);
    }
    return arguments;
}

std::string argument_value(std::string_view line, std::string_view name) {
    const std::string start = std::string(name) + "=";
    std::string value;
    for (const std::string& argument : split_arguments(line)) {
        if (argument.starts_with(start)) {
            value = argument.substr(start.size());
        }
    }
    return value;
}

std::string arguments_for_root(std::string_view given, const std::string& filesystem_uuid,
                               const Subvolume& root) {
    constexpr std::string_view flags_name = "rootflags=";
    std::vector<std::string> others;
    std::vector<std::string> flags;
    std::string mode = "ro";
    for (const std::string& argument : split_arguments(given)) {
        const std::string plain = without_quotes(argument);
        if (plain == "ro" || plain == "rw") {
            mode = plain;
        } else if (plain.starts_with(flags_name)) {
            for (const std::string_view flag :
                 split(std::string_view(plain).substr(flags_name.size()), ',')) {
                if (!flag.empty() && !flag.contains(' ') && !chooses_subvolume(flag)) {
                    flags.emplace_back(flag);
                }
            }
        } else if (!chooses_root(plain)) {
            others.push_back(argument);
        }
    }
    flags.push_back(subvolume_flag(root));
    std::vector<std::string> all = {"root=UUID=" + filesystem_uuid, "rootfstype=btrfs",
                                    "rootflags=" + join(flags, ","), root.read_only ? "ro" : mode};
    all.insert(all.end(), others.begin(), others.end());
    return join(all, " ");
}

}  // namespace boot
