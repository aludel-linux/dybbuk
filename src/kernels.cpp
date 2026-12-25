#include "kernels.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <tuple>

#include "text.hpp"

namespace boot {
namespace {

using namespace std::string_view_literals;

// How an image is called: vmlinuz-STEM, perhaps with .old behind it.
struct ImageName {
    std::string stem;    // empty for just "vmlinuz"
    std::string backup;  // ".old", ".bak" or nothing
};

std::optional<ImageName> parse_image_name(std::string_view name) {
    constexpr std::array prefixes = {"vmlinuz"sv, "kernel"sv, "bzImage"sv, "linux"sv};
    for (const std::string_view prefix : prefixes) {
        if (!name.starts_with(prefix)) {
            continue;
        }
        std::string_view rest = name.substr(prefix.size());
        ImageName parsed;
        if (rest.ends_with(".old") || rest.ends_with(".bak")) {
            parsed.backup = rest.substr(rest.size() - 4);
            rest.remove_suffix(4);
        }
        if (rest.empty() || rest.starts_with('-')) {
            parsed.stem = rest.substr(rest.empty() ? 0 : 1);
            return parsed;
        }
    }
    return std::nullopt;
}

// All names the programs that make an initramfs would give it.
std::vector<std::string> initramfs_names(const std::string& stem, const std::string& backup) {
    if (stem.empty()) {
        return {"initramfs.img" + backup, "initrd.img" + backup, "initramfs" + backup, "initrd" + backup};
    }
    return {"initramfs-" + stem + ".img" + backup,
            "initramfs-" + stem + backup + ".img",
            "initramfs-" + stem + backup,
            "initrd-" + stem + ".img" + backup,
            "initrd-" + stem + backup,
            "initrd.img-" + stem + backup};
}

std::vector<std::string> find_initramfs(const Tree& boot, const ImageName& name, const std::string& release) {
    std::vector<std::string> candidates = initramfs_names(name.stem, name.backup);
    if (name.backup.empty()) {  // beside a backup, the one with only the release may be of the new kernel
        const std::vector<std::string> more = initramfs_names(release, "");
        candidates.insert(candidates.end(), more.begin(), more.end());
    }
    const auto found =
        std::ranges::find_if(candidates, [&](const std::string& file) { return boot.has_file(file); });
    if (found == candidates.end()) {
        return {};
    }
    std::vector<std::string> files;
    for (const char* const microcode :
         {"amd-uc.img", "amd-ucode.img", "intel-uc.img", "intel-ucode.img", "early_ucode.cpio"}) {
        if (boot.has_file(microcode)) {
            files.emplace_back(microcode);
        }
    }
    files.push_back(*found);
    return files;
}

bool has_modules(const Tree& root, const std::string& release) {
    const std::string directory = "/lib/modules/" + release;
    return root.has_file(directory + "/modules.dep") || root.has_file(directory + "/modules.dep.bin");
}

// False as well when nobody kept the settings the kernel was built with.
bool is_built_without_kexec(const Tree& root, const Tree& boot, const std::string& release) {
    std::string settings = boot.text("/config-" + release);
    if (settings.empty()) {
        settings = root.text("/lib/modules/" + release + "/config");
    }
    return !settings.empty() && !settings.contains("\nCONFIG_KEXEC_CORE=y\n");
}

// Of two images of the same release, the better one: not a backup, with an initramfs, named after it.
bool is_better(const Kernel& left, const Kernel& right) {
    const int order = compare_releases(left.release, right.release);
    if (order != 0) {
        return order > 0;
    }
    const auto worth = [](const Kernel& kernel) {
        return std::tuple(!kernel.is_backup, !kernel.initramfs.empty(),
                          kernel.image.ends_with(kernel.release));
    };
    return worth(left) > worth(right);
}

std::string_view take_number(std::string_view& text) {
    const std::size_t end = std::min(text.find_first_not_of("0123456789"), text.size());
    std::string_view number = text.substr(0, end);
    text.remove_prefix(end);
    number.remove_prefix(std::min(number.find_first_not_of('0'), number.size()));
    return number;
}

int compare_numbers(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) {
        return left.size() < right.size() ? -1 : 1;
    }
    return left.compare(right);
}

// The place of a character in the order: the end of the text first, then marks, then digits.
int rank(std::string_view text) {
    if (text.empty()) {
        return 0;
    }
    return is_digit(text.front()) ? 2 : 1;
}

}  // namespace

int compare_releases(std::string_view left, std::string_view right) {
    while (!left.empty() || !right.empty()) {
        const bool left_candidate = left.starts_with("-rc");
        const bool right_candidate = right.starts_with("-rc");
        if (left_candidate != right_candidate) {
            return left_candidate ? -1 : 1;
        }
        if (rank(left) != rank(right)) {
            return rank(left) - rank(right);
        }
        if (is_digit(left.front())) {
            const int order = compare_numbers(take_number(left), take_number(right));
            if (order != 0) {
                return order;
            }
            continue;
        }
        if (left.front() != right.front()) {
            return left.front() < right.front() ? -1 : 1;
        }
        left.remove_prefix(1);
        right.remove_prefix(1);
    }
    return 0;
}

std::string image_release(std::string_view image) {
    // Documentation/arch/x86/boot.rst of the kernel
    constexpr std::size_t magic_offset = 0x202;
    constexpr std::size_t protocol_offset = 0x206;
    constexpr std::size_t version_pointer_offset = 0x20e;
    constexpr std::size_t load_flags_offset = 0x236;
    constexpr std::uint16_t first_protocol_with_flags = 0x020c;
    constexpr std::size_t longest_release = 64;  // __NEW_UTS_LEN
    const auto protocol = read_little<std::uint16_t>(image, protocol_offset).value_or(0);
    const auto load_flags = read_little<std::uint16_t>(image, load_flags_offset).value_or(0);
    const auto pointer = read_little<std::uint16_t>(image, version_pointer_offset).value_or(0);
    const bool for_64_bits = protocol >= first_protocol_with_flags && (load_flags & 1U) != 0;
    if (slice(image, magic_offset, 4) != "HdrS" || !for_64_bits || pointer == 0) {
        return {};
    }
    std::string_view text = slice(image, std::size_t{pointer} + 0x200, longest_release + 1);
    text = text.substr(0, text.find_first_of(" \n\0"sv));
    const bool printable =
        std::ranges::all_of(text, [](char c) { return c > ' ' && c < '\x7f' && c != '/'; });
    if (text.empty() || text.size() > longest_release || !is_digit(text.front()) || !printable) {
        return {};
    }
    return std::string(text);
}

std::vector<Kernel> find_kernels(const Tree& root, const Tree& boot) {
    constexpr std::size_t header_size = 0x200 + 0x10000 + 64;  // as far as the version can be
    std::vector<Kernel> kernels;
    for (const std::string& file : boot.names("/")) {
        const std::optional<ImageName> name = parse_image_name(file);
        if (!name) {
            continue;
        }
        const Result<File> image = boot.open(file);
        if (!image) {
            continue;
        }
        Kernel kernel;
        kernel.release = image_release(read_at(*image, 0, header_size).value_or(""));
        if (kernel.release.empty()) {
            continue;
        }
        kernel.image = file;
        kernel.initramfs = find_initramfs(boot, *name, kernel.release);
        kernel.has_modules = has_modules(root, kernel.release);
        kernel.is_backup = !name->backup.empty();
        kernel.loses_firmware = is_built_without_kexec(root, boot, kernel.release);
        kernels.push_back(std::move(kernel));
    }
    std::ranges::stable_sort(kernels, is_better);
    const auto same_release = std::ranges::unique(kernels, {}, &Kernel::release);
    kernels.erase(same_release.begin(), same_release.end());
    return kernels;
}

}  // namespace boot
