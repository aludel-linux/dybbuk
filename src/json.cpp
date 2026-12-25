#include "json.hpp"

#include <algorithm>
#include <format>
#include <optional>

#include "text.hpp"

namespace boot {
namespace {

constexpr std::size_t deepest = 16;
constexpr std::size_t most_values = 10000;
constexpr std::size_t longest_path = 256;  // each value keeps its own

// What we are in: an object or an array.
struct Level {
    std::string path;
    bool is_array = false;
    std::size_t index = 0;  // in an array
};

class Reader {
public:
    explicit Reader(std::string_view text) : rest_(text) {}

    void skip_spaces() {
        const std::size_t begin = std::min(rest_.find_first_not_of(" \t\r\n"), rest_.size());
        rest_.remove_prefix(begin);
    }
    [[nodiscard]] bool take(char wanted) {
        skip_spaces();
        const bool is_there = rest_.starts_with(wanted);
        rest_.remove_prefix(is_there ? 1 : 0);
        return is_there;
    }
    [[nodiscard]] bool is_at_end() {
        skip_spaces();
        return rest_.empty();
    }
    // Behind the opening quotation mark, to the closing one.
    [[nodiscard]] std::optional<std::string> take_text() {
        std::string text;
        while (!rest_.empty() && rest_.front() != '"') {
            const bool is_escaped = rest_.front() == '\\';
            rest_.remove_prefix(is_escaped ? 1 : 0);
            if (rest_.empty()) {
                return std::nullopt;
            }
            text += rest_.front();  // names and numbers have no other signs that would need more
            rest_.remove_prefix(1);
        }
        return take('"') ? std::optional(text) : std::nullopt;
    }
    // A number, true, false or null.
    [[nodiscard]] std::optional<std::string> take_word() {
        const std::size_t length = std::min(rest_.find_first_of(" \t\r\n,]}"), rest_.size());
        const std::string word(rest_.substr(0, length));
        rest_.remove_prefix(length);
        const bool is_plain = std::ranges::all_of(
            word, [](char c) { return is_name_char(c) || c == '-' || c == '+' || c == '.'; });
        return !word.empty() && is_plain ? std::optional(word) : std::nullopt;
    }

private:
    std::string_view rest_;
};

// The path of the next value in this object or array; nothing: it is not JSON.
std::optional<std::string> next_path(Reader& reader, Level& level) {
    if (level.is_array) {
        return level.path + std::to_string(level.index++);
    }
    const std::optional<std::string> name = reader.take('"') ? reader.take_text() : std::nullopt;
    return name && reader.take(':') ? std::optional(level.path + *name) : std::nullopt;
}

}  // namespace

Result<JsonValues> JsonValues::parse(std::string_view text) {
    const std::unexpected<std::string> wrong("its settings are not JSON");
    JsonValues result;
    Reader reader(text);
    if (!reader.take('{')) {
        return wrong;
    }
    std::vector<Level> levels = {{.path = "", .is_array = false, .index = 0}};
    bool is_first = true;  // in the object or array
    while (!levels.empty()) {
        if (reader.take(levels.back().is_array ? ']' : '}')) {
            levels.pop_back();
            is_first = false;
            continue;
        }
        if (!is_first && !reader.take(',')) {
            return wrong;
        }
        const std::optional<std::string> path = next_path(reader, levels.back());
        if (!path || path->size() > longest_path || result.values_.size() >= most_values) {
            return wrong;
        }
        const bool opens_object = reader.take('{');
        if (opens_object || reader.take('[')) {
            if (levels.size() >= deepest) {
                return wrong;
            }
            levels.push_back({.path = *path + "/", .is_array = !opens_object, .index = 0});
            is_first = true;
            continue;
        }
        const std::optional<std::string> value = reader.take('"') ? reader.take_text() : reader.take_word();
        if (!value) {
            return wrong;
        }
        result.values_.insert_or_assign(*path, *value);
        is_first = false;
    }
    return reader.is_at_end() ? Result<JsonValues>(std::move(result)) : wrong;
}

std::string JsonValues::text(const std::string& path) const {
    const auto found = values_.find(path);
    return found == values_.end() ? std::string() : found->second;
}

std::uint64_t JsonValues::number(const std::string& path) const {
    return to_number(text(path)).value_or(0);
}

std::vector<std::string> JsonValues::names(const std::string& path) const {
    std::vector<std::string> found;
    const std::string prefix = path + "/";
    for (auto at = values_.lower_bound(prefix); at != values_.end() && at->first.starts_with(prefix); ++at) {
        const std::string name =
            at->first.substr(prefix.size(), at->first.find('/', prefix.size()) - prefix.size());
        if (found.empty() || found.back() != name) {
            found.push_back(name);
        }
    }
    return found;
}

std::vector<std::string> JsonValues::list(const std::string& path) const {
    std::vector<std::string> found;
    for (const std::string& name : names(path)) {
        found.push_back(text(std::format("{}/{}", path, name)));
    }
    return found;
}

}  // namespace boot
