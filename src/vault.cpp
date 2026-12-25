#include "vault.hpp"

#include <fcntl.h>

#include <optional>
#include <string_view>
#include <utility>

#include "luks.hpp"
#include "mapper.hpp"
#include "text.hpp"

namespace boot {
namespace {

constexpr std::string_view prefix = "dybbuk-";  // of the names of the mappings

// False: it is another password.
Result<bool> open_disk(const Device& device, const std::string& name, const Secret& password) {
    const Result<File> file = open_file(device.path, O_RDONLY);
    if (!file) {
        return std::unexpected(file.error());
    }
    const Result<LuksHeader> header = read_luks(*file);
    if (!header) {
        return std::unexpected(header.error());
    }
    const Result<std::optional<Secret>> key = find_disk_key(*file, *header, password.view());
    if (!key) {
        return std::unexpected(key.error());
    }
    if (!*key) {
        return false;
    }
    return open_mapping(name, device.path, *header, **key).transform([](const std::string&) { return true; });
}

}  // namespace

Vault::Attempt Vault::open(const std::vector<Device>& locked, const Secret& password) {
    Attempt attempt;
    for (const Device& device : locked) {
        const std::string name = std::string(prefix) + device.content.uuid;
        const Result<bool> opened = open_disk(device, name, password);
        if (!opened) {
            attempt.problem = device.path + ": " + opened.error();
        } else if (*opened) {
            disks_.push_back({.uuid = device.content.uuid, .name = name, .password = password.copy()});
            ++attempt.opened;
        }
    }
    return attempt;
}

Status Vault::close_all() {
    Status all;
    for (const Disk& disk : disks_) {
        if (const Status closed = close_mapping(disk.name); !closed) {
            all = closed;
        }
    }
    disks_.clear();
    return all;
}

Status Vault::close_forgotten() {
    const std::string directory = "/class/block/";
    const Result<Tree> kernel = Tree::at("/sys");
    if (!kernel) {
        return std::unexpected(kernel.error());
    }
    Status all;
    for (const std::string& device : kernel->names(directory)) {
        const std::string name(trim(kernel->text(directory + device + "/dm/name")));
        if (name.starts_with(prefix)) {
            if (Status closed = close_mapping(name); !closed) {
                all = std::move(closed);
            }
        }
    }
    return all;
}

}  // namespace boot
