// A directory that looks like the top of a file system with systems in it.
#pragma once

#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "disks.hpp"
#include "samples.hpp"

namespace samples {

namespace fs = std::filesystem;

// A directory of its own, gone at the end.
class Scratch {
public:
    Scratch() {
        std::string pattern = (fs::temp_directory_path() / "dybbuk-XXXXXX").string();
        path_ = ::mkdtemp(pattern.data());
    }
    ~Scratch() { fs::remove_all(path_); }
    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;
    [[nodiscard]] std::string path() const { return path_.string(); }
    void write(const std::string& name, const std::string& data) const {
        fs::create_directories((path_ / name).parent_path());
        std::ofstream(path_ / name, std::ios::binary) << data;
    }
    void link(const std::string& name, const std::string& target) const {
        fs::create_directories((path_ / name).parent_path());
        fs::create_symlink(target, path_ / name);
    }
    void add_kernel(const std::string& root, const std::string& release,
                    const std::string& ending = "") const {
        write(root + "/boot/vmlinuz-" + release + ending, samples::kernel_image(release));
        write(root + "/boot/initramfs-" + release + ".img" + ending, "initramfs");
        write(root + "/usr/lib/modules/" + release + "/modules.dep", "x");
        if (!fs::exists(path_ / root / "lib")) {
            link(root + "/lib", "usr/lib");
        }
    }
    void add_system(const std::string& root, const std::string& name, const std::string& release) const {
        write(root + "/etc/os-release", "NAME=x\nPRETTY_NAME=\"" + name + "\"\n");
        write(root + "/etc/hostname", "laptop\n");
        add_kernel(root, release);
    }

private:
    fs::path path_;
};

inline const std::string uuid = "11111111-1111-1111-1111-111111111111";

inline boot::Subvolume subvolume(std::uint64_t id, const std::string& path, const std::string& own = "",
                                 const std::string& parent = "", bool read_only = false,
                                 std::time_t created = 0) {
    return {.id = id,
            .path = path,
            .uuid = own,
            .parent_uuid = parent,
            .read_only = read_only,
            .created = created};
}

inline boot::Filesystem filesystem(const Scratch& scratch, std::vector<boot::Subvolume> subvolumes) {
    boot::Filesystem result;
    result.uuid = uuid;
    result.label = "DATA";
    result.devices = {"/dev/sda2"};
    result.mounted_at = scratch.path();
    result.subvolumes = std::move(subvolumes);
    return result;
}

}  // namespace samples
