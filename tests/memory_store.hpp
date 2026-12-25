// A store that is only in memory, where every step can fail and is remembered.
#pragma once

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "check.hpp"
#include "store.hpp"

namespace samples {

// What is under which path. Two of these are compared to see whether all is as before.
struct State {
    std::map<std::string, std::string> subvolumes;  // path, content
    std::set<std::string> directories;
    std::map<std::string, std::string> files;
    std::string standard;  // the content that is mounted by default
    bool operator==(const State&) const = default;
};

class MemoryStore final : public boot::SubvolumeStore {
public:
    explicit MemoryStore(State state) : state_(std::move(state)) {}
    void fail_at(int step) { failing_ = {step}; }
    void break_default() { is_default_broken_ = true; }
    void fail_at(int step, int another) { failing_ = {step, another}; }
    [[nodiscard]] const State& state() const { return state_; }
    [[nodiscard]] const std::vector<State>& history() const { return history_; }

    boot::Status make_directory(const std::string& path) override {
        return step([&] { state_.directories.insert(path); });
    }
    boot::Status make_new_directory(const std::string& path) override {
        return state_.directories.contains(path) ? std::unexpected("it is there") : make_directory(path);
    }
    boot::Status remove_directory(const std::string& path) override {
        const auto is_inside = [&](const auto& entry) { return entry.first.starts_with(path + "/"); };
        if (std::ranges::any_of(state_.subvolumes, is_inside) ||
            std::ranges::any_of(state_.files, is_inside)) {
            return std::unexpected("not empty");
        }
        return step([&] { state_.directories.erase(path); });
    }
    boot::Status write_text(const std::string& tree, const std::string& path,
                            std::string_view text) override {
        const std::string whole = tree + (path.starts_with('/') ? "" : "/") + path;
        return step([&] { state_.files[whole] = text; });
    }
    boot::Status remove_file(const std::string& path) override {
        return step([&] { state_.files.erase(path); });
    }
    boot::Status copy(const std::string& source, const std::string& target) override {
        test::check(state_.subvolumes.contains(source) && !state_.subvolumes.contains(target),
                    "copy " + target);
        return step([&] { state_.subvolumes[target] = "copy of " + state_.subvolumes[source]; });
    }
    boot::Status remove_subvolume(const std::string& path) override {
        return step([&] { state_.subvolumes.erase(path); });
    }
    boot::Status exchange(const std::string& left, const std::string& right) override {
        test::check(state_.subvolumes.contains(left) && state_.subvolumes.contains(right),
                    "exchange " + right);
        return step([&] {
            std::map<std::string, std::string> all;
            for (const auto& [path, content] : state_.subvolumes) {  // what is inside goes along
                all[replaced(path, left, right).value_or(replaced(path, right, left).value_or(path))] =
                    content;
            }
            state_.subvolumes = all;
        });
    }
    boot::Status move(const std::string& from, const std::string& to) override {
        test::check(state_.subvolumes.contains(from) && !state_.subvolumes.contains(to), "move " + to);
        return step([&] {
            state_.subvolumes[to] = state_.subvolumes[from];
            state_.subvolumes.erase(from);
        });
    }
    boot::Status hand_over_default(const std::string& before, const std::string& now) override {
        if (is_default_broken_) {
            return std::unexpected("it cannot be read");
        }
        return step([&] {
            if (state_.standard == state_.subvolumes[before]) {
                state_.standard = state_.subvolumes[now];
            }
        });
    }
    boot::Status write_out() override {
        return step([] {});
    }

private:
    static std::optional<std::string> replaced(const std::string& path, const std::string& from,
                                               const std::string& to) {
        const bool is_in = path == from || path.starts_with(from + "/");
        return is_in ? std::optional(to + path.substr(from.size())) : std::nullopt;
    }
    template <typename Change>
    boot::Status step(Change change) {
        if (failing_.contains(++steps_)) {
            return std::unexpected("step " + std::to_string(steps_) + " failed");
        }
        change();
        history_.push_back(state_);
        return {};
    }
    State state_;
    std::vector<State> history_;
    int steps_ = 0;
    bool is_default_broken_ = false;
    std::set<int> failing_;
};

}  // namespace samples
