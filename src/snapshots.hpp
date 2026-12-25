// Where the programs that make snapshots keep them, and what they write beside them.
#pragma once

#include <ctime>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "files.hpp"

namespace boot {

constexpr const char* alembique_directory = ".alm-snapshots";

enum class Keeper : std::uint8_t { Alembique, Snapper, Timeshift };

// A place where a program keeps snapshots: KEEPER/NUMBER/...
struct SnapshotPlace {
    Keeper keeper = Keeper::Alembique;
    std::string directory;  // the one that belongs to this snapshot
    std::string number;
};
[[nodiscard]] std::optional<SnapshotPlace> find_place(const std::string& path);

// A subvolume of the system that belongs to the snapshot too.
struct SnapshotPart {
    std::string name;       // its name in the directory of the snapshot
    std::string subvolume;  // where it was in the system
};
struct SnapshotInfo {
    std::optional<std::time_t> time;  // nothing when only the subvolume itself knows
    std::string reason;
    std::vector<SnapshotPart> parts;  // only alembique has more than the root
};
// The text of the file "info" of alembique.
[[nodiscard]] SnapshotInfo parse_info(std::string_view text);
[[nodiscard]] SnapshotInfo read_snapshot_info(const Tree& top, const SnapshotPlace& place);
// Where the system was that the snapshot under this path was made of; empty when nobody has written it down.
[[nodiscard]] std::string recorded_origin(const Tree& top, const std::string& path);

}  // namespace boot
