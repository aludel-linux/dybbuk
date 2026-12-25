// JSON as a flat list: "keyslots/0/kdf/type" is "argon2id". Enough for the settings of LUKS2.
#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "files.hpp"

namespace boot {

class JsonValues {
public:
    // Fails when it is not JSON, or is deeper or longer than settings are.
    [[nodiscard]] static Result<JsonValues> parse(std::string_view text);

    [[nodiscard]] std::string text(const std::string& path) const;      // empty when it is not there
    [[nodiscard]] std::uint64_t number(const std::string& path) const;  // also from a text; 0: not there
    [[nodiscard]] std::vector<std::string> names(const std::string& path) const;  // what is right below it
    [[nodiscard]] std::vector<std::string> list(const std::string& path) const;   // the values of an array

private:
    std::map<std::string, std::string> values_;
};

}  // namespace boot
