#include "snapshots.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

#include "text.hpp"

namespace boot {
namespace {

std::string xml_value(std::string_view text, const std::string& tag) {
    const std::string open = "<" + tag + ">";
    const std::size_t begin = text.find(open);
    if (begin == std::string_view::npos) {
        return {};
    }
    text.remove_prefix(begin + open.size());
    const std::size_t end = text.find("</" + tag + ">");
    return end == std::string_view::npos ? std::string() : std::string(trim(text.substr(0, end)));
}

// Signs that XML writes in another way.
std::string plain_text(std::string_view xml) {
    constexpr std::array<std::pair<std::string_view, char>, 5> signs = {
        {{"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}, {"&amp;", '&'}}};
    std::string result;
    while (!xml.empty()) {
        const auto* const sign =
            std::ranges::find_if(signs, [&](const auto& one) { return xml.starts_with(one.first); });
        result += sign == signs.end() ? xml.front() : sign->second;
        xml.remove_prefix(sign == signs.end() ? 1 : sign->first.size());
    }
    return result;
}

// "KEY value" on a line of its own.
std::string line_value(std::string_view text, std::string_view key) {
    for (const std::string_view line : split(text, '\n')) {
        if (line.starts_with(key) && line.substr(key.size()).starts_with(' ')) {
            return std::string(trim(line.substr(key.size())));
        }
    }
    return {};
}

// "part NAME SUBVOLUME"
std::vector<SnapshotPart> read_parts(std::string_view info) {
    constexpr std::string_view key = "part ";
    std::vector<SnapshotPart> parts;
    for (const std::string_view line : split(info, '\n')) {
        const std::string_view rest = line.starts_with(key) ? line.substr(key.size()) : std::string_view();
        const std::size_t space = rest.find(' ');
        if (space != std::string_view::npos && space > 0) {
            parts.push_back({.name = std::string(rest.substr(0, space)),
                             .subvolume = std::string(rest.substr(space + 1))});
        }
    }
    return parts;
}

// PLACE/NUMBER/snapshot: snapper, when its subvolume has another name than .snapshots, like @snapshots.
std::optional<SnapshotPlace> find_renamed_snapper(const std::string& path) {
    constexpr std::string_view end = "/snapshot";
    if (!path.ends_with(end)) {
        return std::nullopt;
    }
    const std::string directory = path.substr(0, path.size() - end.size());
    const std::size_t slash = directory.rfind('/');
    if (slash == std::string::npos || !to_number(directory.substr(slash + 1))) {
        return std::nullopt;
    }
    return SnapshotPlace{
        .keeper = Keeper::Snapper, .directory = directory, .number = directory.substr(slash + 1)};
}

}  // namespace

std::optional<SnapshotPlace> find_place(const std::string& path) {
    constexpr std::array<std::pair<std::string_view, Keeper>, 3> places = {{
        {".alm-snapshots/", Keeper::Alembique},
        {".snapshots/", Keeper::Snapper},
        {"timeshift-btrfs/snapshots/", Keeper::Timeshift},
    }};
    for (const auto& [name, keeper] : places) {
        const std::size_t at = path.rfind(name);
        if (at == std::string::npos || (at != 0 && path[at - 1] != '/')) {
            continue;
        }
        // PLACE/NUMBER/NAME or PLACE/NAME: what is deeper is something inside of a snapshot.
        const std::size_t begin = at + name.size();
        const std::size_t end = std::min(path.find('/', begin), path.size());
        if (path.find('/', end + 1) != std::string::npos) {
            continue;
        }
        return SnapshotPlace{
            .keeper = keeper, .directory = path.substr(0, end), .number = path.substr(begin, end - begin)};
    }
    return find_renamed_snapper(path);
}

SnapshotInfo parse_info(std::string_view text) {
    SnapshotInfo info;
    constexpr std::uint64_t last_second = 253402300799;  // of the year 9999
    const std::optional<std::uint64_t> time = to_number(line_value(text, "time"));
    if (time && *time <= last_second) {
        info.time = static_cast<std::time_t>(*time);
    }
    info.reason = line_value(text, "why");
    info.parts = read_parts(text);
    return info;
}

SnapshotInfo read_snapshot_info(const Tree& top, const SnapshotPlace& place) {
    if (place.keeper == Keeper::Alembique) {
        return parse_info(top.text(place.directory + "/info"));
    }
    SnapshotInfo info;
    if (place.keeper == Keeper::Snapper) {
        info.reason = plain_text(xml_value(top.text(place.directory + "/info.xml"), "description"));
    }
    return info;
}

std::string recorded_origin(const Tree& top, const std::string& path) {
    const std::optional<SnapshotPlace> place = find_place(path);
    const std::vector<SnapshotPart> parts =
        place ? read_snapshot_info(top, *place).parts : std::vector<SnapshotPart>();
    const auto root = std::ranges::find(parts, "root", &SnapshotPart::name);
    return root == parts.end() ? std::string() : root->subvolume;
}

}  // namespace boot
