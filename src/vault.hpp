// The encrypted disks that were opened, and their passwords: the next kernel needs them once more.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "disks.hpp"
#include "secret.hpp"

namespace boot {

class Vault {
public:
    struct Disk {
        std::string uuid;  // of LUKS
        std::string name;  // of the mapping
        Secret password;
    };
    struct Attempt {
        std::size_t opened = 0;
        std::string problem;  // why another disk could not even be tried
    };
    Vault() = default;
    explicit Vault(std::vector<Disk> disks) : disks_(std::move(disks)) {}
    // Tries the password on all of them: a file system may lie on several.
    [[nodiscard]] Attempt open(const std::vector<Device>& locked, const Secret& password);
    [[nodiscard]] const std::vector<Disk>& disks() const { return disks_; }
    // Nothing may be mounted from them any more.
    [[nodiscard]] Status close_all();
    // Those of a menu before this one, which ended without closing them. Their passwords are gone.
    [[nodiscard]] static Status close_forgotten();

private:
    std::vector<Disk> disks_;
};

}  // namespace boot
