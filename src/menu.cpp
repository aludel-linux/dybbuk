#include "menu.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace boot {
namespace {

constexpr std::ptrdiff_t page = 10;
constexpr const char* cannot_start = "This one cannot be started.";

}  // namespace

void Menu::set_installations(std::vector<Installation> installations) {
    installations_ = std::move(installations);
    open_.reset();
    edited_.reset();
    question_.reset();
    move_to(0);
}

std::vector<Menu::Row> Menu::rows() const {
    std::vector<Row> rows;
    for (std::size_t i = 0; i < installations_.size(); ++i) {
        rows.push_back({.system = &installations_[i].current, .installation = i, .is_snapshot = false});
        if (open_ != i) {
            continue;
        }
        for (const System& snapshot : installations_[i].snapshots) {
            rows.push_back({.system = &snapshot, .installation = i, .is_snapshot = true});
        }
    }
    return rows;
}

const System* Menu::chosen_system() const {
    const std::vector<Row> all = rows();
    return position_ < all.size() ? all[position_].system : nullptr;
}

const Kernel* Menu::chosen_kernel() const {
    const System* const system = chosen_system();
    const bool can_start = system != nullptr && system->problem.empty() && kernel_ < system->kernels.size();
    return can_start ? &system->kernels[kernel_] : nullptr;
}

std::string Menu::arguments() const {
    if (edited_) {
        return *edited_;
    }
    const System* const system = chosen_system();
    return system == nullptr ? std::string() : system->arguments;
}

bool Menu::choose(const Choice& choice) {
    const System* const wanted = find_by_id(installations_, choice.system);
    if (wanted == nullptr) {
        return false;
    }
    const auto owner = std::ranges::find_if(installations_, [&](const Installation& installation) {
        return std::ranges::contains(installation.snapshots, choice.system, &System::id);
    });
    if (owner != installations_.end()) {
        open_ = static_cast<std::size_t>(std::distance(installations_.begin(), owner));
    }
    const std::vector<Row> all = rows();
    const auto row = std::ranges::find(all, wanted, &Row::system);
    move_to(static_cast<std::size_t>(std::distance(all.begin(), row)));
    const Kernel* const kernel = wanted->find_kernel(choice.release);
    if (kernel == nullptr || !wanted->problem.empty()) {
        return false;
    }
    kernel_ = static_cast<std::size_t>(std::distance(wanted->kernels.data(), kernel));
    return true;
}

void Menu::move_to(std::size_t position) {
    const std::size_t count = rows().size();
    position_ = count == 0 ? 0 : std::min(position, count - 1);
    kernel_ = 0;
    const System* const system = chosen_system();
    const Kernel* const kernel = system == nullptr ? nullptr : system->find_kernel("");
    if (kernel != nullptr) {
        kernel_ = static_cast<std::size_t>(std::distance(system->kernels.data(), kernel));
    }
}

void Menu::move_by(std::ptrdiff_t steps) {
    const auto wanted = static_cast<std::ptrdiff_t>(position_) + steps;
    move_to(static_cast<std::size_t>(std::max<std::ptrdiff_t>(wanted, 0)));
}

void Menu::open_snapshots() {
    const std::vector<Row> all = rows();
    if (position_ >= all.size() || all[position_].is_snapshot) {
        return;
    }
    const std::size_t installation = all[position_].installation;
    if (installations_[installation].snapshots.empty()) {
        message_ = "It has no snapshots.";
        return;
    }
    // The snapshots of another one close, so the place in the list becomes the place among the installations.
    open_ = installation;
    move_to(installation);
}

void Menu::close_snapshots() {
    if (open_) {
        const std::size_t system = *open_;
        open_.reset();
        move_to(system);
    }
}

Action Menu::start() {
    if (chosen_kernel() == nullptr) {
        message_ = cannot_start;
        return Action::None;
    }
    // Only the system that sleeps may be woken without asking, and with one system it is that one.
    const bool is_the_only_one =
        installations_.size() == 1 && chosen_system() == &installations_.front().current;
    if (hibernated_ && !is_the_only_one) {
        question_ = {.text = "A system is hibernated. Starting another one can destroy its data. Go on?",
                     .yes = Action::Start};
        return Action::None;
    }
    return Action::Start;
}

Action Menu::press(const KeyPress& press) {
    countdown_.reset();
    message_.clear();
    if (const std::optional<Question> question = std::exchange(question_, std::nullopt)) {
        const char answer = press.key == Key::Text ? press.letter : '\0';
        if (answer == 'r') {
            return question->only_look;
        }
        return answer == 'y' ? question->yes : Action::None;
    }
    if (password_) {
        return press_in_password(*password_, press);
    }
    return edited_ ? press_in_editor(*edited_, press) : press_in_list(press);
}

Action Menu::press_in_list(const KeyPress& press) {
    switch (press.key) {
        case Key::Up:
            move_by(-1);
            break;
        case Key::Down:
            move_by(1);
            break;
        case Key::PageUp:
            move_by(-page);
            break;
        case Key::PageDown:
            move_by(page);
            break;
        case Key::Home:
            move_to(0);
            break;
        case Key::End:
            move_to(rows().size());
            break;
        case Key::Right:
        case Key::Tab:
            open_snapshots();
            break;
        case Key::Left:
        case Key::Escape:
            close_snapshots();
            break;
        case Key::Enter:
            return start();
        case Key::Text:
            return press_letter(press.letter);
        case Key::Backspace:
        case Key::Delete:
        case Key::Unknown:
            break;
    }
    return Action::None;
}

Action Menu::press_on_snapshot(Action action) {
    const std::vector<Row> all = rows();
    const bool is_there = position_ < all.size();
    // A snapshot whose system is gone stands for itself. There is nothing to go back with, but it can be
    // copied.
    const bool is_orphan = is_there && !all[position_].is_snapshot && !all[position_].system->about.empty();
    if (is_there && (all[position_].is_snapshot || (is_orphan && action == Action::Copy))) {
        return action;
    }
    message_ = is_orphan ? "Its system is gone. A copy (c) makes a new one of it."
                         : "This is for a snapshot. Right shows them.";
    return Action::None;
}

Action Menu::press_letter(char letter) {
    const bool can_start = chosen_kernel() != nullptr;
    switch (letter) {
        case 'u':
            return Action::LookAgain;
        case 'r':
            return Action::Restart;
        case 'p':
            return Action::SwitchOff;
        case 'b':
            return press_on_snapshot(Action::GoBack);
        case 'c':
            return press_on_snapshot(Action::Copy);
        case 'o':
            if (locked_ > 0) {
                ask_password();
            } else {
                message_ = "Nothing here is locked.";
            }
            break;
        case 's':
            return chosen_system() == nullptr ? Action::None : Action::Shell;
        case 'k':
            if (can_start) {
                kernel_ = (kernel_ + 1) % chosen_system()->kernels.size();
            }
            break;
        case 'e':
            if (can_start) {
                edited_ = chosen_system()->arguments;
                cursor_ = edited_->size();
            } else {
                message_ = cannot_start;
            }
            break;
        case 'd':
            if (can_start) {
                return Action::SetDefault;
            }
            message_ = cannot_start;
            break;
        default:
            break;
    }
    return Action::None;
}

Secret Menu::take_password() {
    Secret password = password_ ? std::move(password_->typed) : Secret();
    password_.reset();
    return password;
}

Action Menu::press_in_password(TypedPassword& password, const KeyPress& press) {
    switch (press.key) {
        case Key::Enter:
            return password.typed.empty() ? Action::None : Action::Unlock;
        case Key::Escape:
            password_.reset();
            break;
        case Key::Tab:
            password.is_visible = !password.is_visible;
            break;
        case Key::Backspace:
            password.typed.remove_last();
            break;
        case Key::Text:
            password.typed.add(press.letter);
            break;
        default:
            break;
    }
    return Action::None;
}

Action Menu::press_in_editor(std::string& text, const KeyPress& press) {
    switch (press.key) {
        case Key::Enter:
            return start();
        case Key::Escape:
            edited_.reset();
            break;
        case Key::Left:
            cursor_ -= cursor_ > 0 ? 1 : 0;
            break;
        case Key::Right:
            cursor_ = std::min(cursor_ + 1, text.size());
            break;
        case Key::Home:
            cursor_ = 0;
            break;
        case Key::End:
            cursor_ = text.size();
            break;
        case Key::Backspace:
            if (cursor_ > 0) {
                --cursor_;
                text.erase(cursor_, 1);
            }
            break;
        case Key::Delete:
            if (cursor_ < text.size()) {
                text.erase(cursor_, 1);
            }
            break;
        case Key::Text:
            text.insert(cursor_, 1, press.letter);
            ++cursor_;
            break;
        default:
            break;
    }
    return Action::None;
}

}  // namespace boot
