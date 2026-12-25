// The single steps of changing subvolumes. Paths are from the top of the file system.
#pragma once

#include <string>
#include <string_view>

#include "files.hpp"

namespace boot {

// An interface, so that a test can let every step fail.
class SubvolumeStore {
public:
    SubvolumeStore() = default;
    SubvolumeStore(const SubvolumeStore&) = delete;
    SubvolumeStore& operator=(const SubvolumeStore&) = delete;
    SubvolumeStore(SubvolumeStore&&) = delete;
    SubvolumeStore& operator=(SubvolumeStore&&) = delete;
    virtual ~SubvolumeStore() = default;

    [[nodiscard]] virtual Status make_directory(const std::string& path) = 0;  // no failure when it is there
    [[nodiscard]] virtual Status make_new_directory(const std::string& path) = 0;  // fails when it is there
    [[nodiscard]] virtual Status remove_directory(const std::string& path) = 0;    // an empty one
    // A file below `tree`; a link in it cannot lead out of there.
    [[nodiscard]] virtual Status write_text(const std::string& tree, const std::string& path,
                                            std::string_view text) = 0;
    [[nodiscard]] virtual Status remove_file(const std::string& path) = 0;  // no failure when it is not there
    [[nodiscard]] virtual Status copy(const std::string& source, const std::string& target) = 0;  // writable
    [[nodiscard]] virtual Status remove_subvolume(const std::string& path) = 0;
    [[nodiscard]] virtual Status exchange(const std::string& left,
                                          const std::string& right) = 0;  // in one step
    // An empty directory at `to` makes room.
    [[nodiscard]] virtual Status move(const std::string& from, const std::string& to) = 0;
    // When `before` is what is mounted if nobody names a subvolume, `now` becomes that.
    [[nodiscard]] virtual Status hand_over_default(const std::string& before, const std::string& now) = 0;
    [[nodiscard]] virtual Status write_out() = 0;  // to the disk
};

// The real one.
class BtrfsStore final : public SubvolumeStore {
public:
    explicit BtrfsStore(Tree top) : top_(std::move(top)) {}

    [[nodiscard]] Status make_directory(const std::string& path) override;
    [[nodiscard]] Status make_new_directory(const std::string& path) override;
    [[nodiscard]] Status remove_directory(const std::string& path) override;
    [[nodiscard]] Status write_text(const std::string& tree, const std::string& path,
                                    std::string_view text) override;
    [[nodiscard]] Status remove_file(const std::string& path) override;
    [[nodiscard]] Status copy(const std::string& source, const std::string& target) override;
    [[nodiscard]] Status remove_subvolume(const std::string& path) override;
    [[nodiscard]] Status exchange(const std::string& left, const std::string& right) override;
    [[nodiscard]] Status move(const std::string& from, const std::string& to) override;
    [[nodiscard]] Status hand_over_default(const std::string& before, const std::string& now) override;
    [[nodiscard]] Status write_out() override;

private:
    // The directory something is in, and its name there.
    struct Place {
        File directory;
        std::string name;
    };
    [[nodiscard]] Result<Place> place_of(const std::string& path) const;
    [[nodiscard]] Result<std::uint64_t> id_of(const std::string& path) const;
    [[nodiscard]] Status rename(const std::string& from, const std::string& to, unsigned int flags) const;
    Tree top_;
};

}  // namespace boot
