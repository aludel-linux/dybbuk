// Going back to a snapshot, and copies of one: first what has to be done, then doing it.
#pragma once

#include <ctime>
#include <string>
#include <vector>

#include "disks.hpp"
#include "store.hpp"
#include "systems.hpp"

namespace boot {

// The present system becomes a snapshot in a directory of its own, and a copy of the old one takes its place.
// All paths are from the top of the file system.
struct GoingBack {
    struct Part {
        std::string source;  // the subvolume in the snapshot
        std::string place;   // where the system has it
        std::string kept;    // where the present one goes
    };
    // A subvolume inside the system. No snapshot has those, so they move over.
    struct Inner {
        std::string from;
        std::string to;
    };
    std::string number;       // of the snapshot that the present system becomes
    std::string directory;    // of that snapshot
    std::string info;         // what alembique wants to read there
    std::vector<Part> parts;  // the root first
    std::vector<Inner> inner;
    bool takes_home_along = false;  // the files of the users are in the system itself
};
// Fails when the system would not be whole afterwards. The file system has to be mounted.
[[nodiscard]] Result<GoingBack> plan_going_back(const Filesystem& filesystem, const System& system,
                                                const System& snapshot, std::time_t now);
// Gives the inner subvolumes that stayed with the old system. After a failure all is as before.
[[nodiscard]] Result<std::vector<std::string>> go_back(SubvolumeStore& store, const GoingBack& plan);

// A new system beside the old one.
struct Copying {
    std::string source;
    std::string target;
    std::string fstab;  // empty: it can stay as it is
};
// `beside` is the subvolume of the system that the snapshot was made from.
[[nodiscard]] Result<Copying> plan_copy(const Filesystem& filesystem, const System& snapshot,
                                        const std::string& beside);
[[nodiscard]] Status make_copy(SubvolumeStore& store, const Copying& plan);

}  // namespace boot
