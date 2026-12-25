// What is to be started without a human, kept in variables of the firmware: no disk is written for it.
#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "files.hpp"

namespace boot {

struct Choice {
    std::string system;   // its id
    std::string release;  // of the kernel; empty: always the newest
    bool operator==(const Choice&) const = default;
};
[[nodiscard]] std::string write_choice(const Choice& choice);
[[nodiscard]] std::optional<Choice> parse_choice(std::string_view text);

class FirmwareMemory {
public:
    explicit FirmwareMemory(std::string directory) : directory_(std::move(directory)) {}

    [[nodiscard]] std::optional<Choice> get_default() const;
    [[nodiscard]] std::optional<Choice> get_once() const;
    // Forgets it first and says it then. Nothing when it could not be forgotten: otherwise a kernel that
    // hangs would be started again and again.
    [[nodiscard]] std::optional<Choice> take_once() const;
    [[nodiscard]] int wait_seconds() const;
    // systemd writes here where it has hibernated to, also when no argument of the kernel says so.
    [[nodiscard]] bool knows_of_hibernation() const;

    [[nodiscard]] Status set_default(const Choice& choice) const;
    [[nodiscard]] Status set_once(const Choice& choice) const;
    [[nodiscard]] Status set_wait_seconds(int seconds) const;
    [[nodiscard]] Status forget_default() const;
    [[nodiscard]] Status forget_once() const;

private:
    [[nodiscard]] std::string path_of(std::string_view name) const;
    [[nodiscard]] std::string get(std::string_view name) const;  // empty when it is not there
    [[nodiscard]] Status set_choice(std::string_view name, const Choice& choice) const;
    [[nodiscard]] Status set(std::string_view name, std::string_view value) const;
    [[nodiscard]] Status forget(std::string_view name) const;
    std::string directory_;
};

}  // namespace boot
