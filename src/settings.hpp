// Settings that a system keeps in text files: shell variables, fstab, the arguments of its kernel.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "subvolumes.hpp"

namespace boot {

// The variables of a file that is made for the shell, like /etc/default/grub. Nothing is run: a value with
// a command in it is left out.
class ShellVariables {
public:
    [[nodiscard]] static ShellVariables parse(std::string_view text);
    [[nodiscard]] std::string get(std::string_view name) const;  // empty when it is not there

private:
    void take_line(std::string_view line);
    [[nodiscard]] std::optional<std::string> expand(std::string_view value) const;
    std::map<std::string, std::string, std::less<>> values_;
};

// Does this name of a device mean the one with this UUID? "UUID=..." or "/dev/disk/by-uuid/..."
[[nodiscard]] bool means_uuid(std::string_view source, const std::string& uuid);

struct MountEntry {
    std::string source;
    std::string target;
    std::string type;
    std::vector<std::string> options;

    [[nodiscard]] std::string subvolume() const;  // of the option subvol=, without a slash in front
    [[nodiscard]] bool is_by_number() const;      // names its subvolume with subvolid=
};
[[nodiscard]] std::vector<MountEntry> parse_fstab(std::string_view text);

// The fstab of a system whose root was copied to another subvolume.
[[nodiscard]] std::string fstab_with_root(std::string_view text, const std::string& subvolume);

// A space between double quotes does not end an argument.
[[nodiscard]] std::vector<std::string> split_arguments(std::string_view line);
// The value of the last NAME=VALUE; empty when there is none.
[[nodiscard]] std::string argument_value(std::string_view line, std::string_view name);
// Arguments that start this subvolume: whatever says which root to use is taken out, ours is put in.
[[nodiscard]] std::string arguments_for_root(std::string_view given, const std::string& filesystem_uuid,
                                             const Subvolume& root);

}  // namespace boot
