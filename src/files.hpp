// Files, and paths that cannot lead out of the system they belong to.
#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace boot {

// What can fail says why, in words for the screen.
template <typename Value>
using Result = std::expected<Value, std::string>;
using Status = Result<void>;

// "what: No such file or directory", from errno.
[[nodiscard]] std::unexpected<std::string> system_error(std::string_view what);

// Owns an open file.
class File {
public:
    File() = default;
    explicit File(int descriptor) : descriptor_(descriptor) {}
    File(File&& other) noexcept;
    File& operator=(File&& other) noexcept;
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    ~File();

    [[nodiscard]] int get() const { return descriptor_; }
    [[nodiscard]] bool is_open() const { return descriptor_ >= 0; }

private:
    int descriptor_ = -1;
};

[[nodiscard]] Result<File> open_file(const std::string& path, int flags);
// At most `most` bytes from where the file stands.
[[nodiscard]] Result<std::string> read_up_to(const File& file, std::size_t most);
// Exactly from this place; shorter when the file ends before.
[[nodiscard]] Result<std::string> read_at(const File& file, std::uint64_t offset, std::size_t length);
[[nodiscard]] Result<std::uint64_t> size_of(const File& file);
[[nodiscard]] Status write_all(const File& file, std::string_view data);

// A directory that is the root for every path below it: neither ".." nor a link leads out.
class Tree {
public:
    explicit Tree(File directory) : directory_(std::move(directory)) {}

    [[nodiscard]] static Result<Tree> at(const std::string& path);
    [[nodiscard]] Result<Tree> below(const std::string& path) const;
    [[nodiscard]] Result<File> open(const std::string& path) const;
    [[nodiscard]] Result<File> open_directory(const std::string& path) const;
    // Replaces what is in the file, or makes a new one that only root can read.
    [[nodiscard]] Status write(const std::string& path, std::string_view text) const;
    // Text of an ordinary file; empty when there is none, or it is larger than any settings are.
    [[nodiscard]] std::string text(const std::string& path) const;
    [[nodiscard]] std::vector<std::string> names(const std::string& path) const;  // sorted
    [[nodiscard]] bool has_file(const std::string& path) const;                   // ordinary, not empty

private:
    [[nodiscard]] Result<File> open_with(const std::string& path, int flags) const;
    File directory_;
};

}  // namespace boot
