// What the menu knows, and what a key does to it. Nothing here touches a disk or a terminal.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "choice.hpp"
#include "keys.hpp"
#include "secret.hpp"
#include "systems.hpp"

namespace boot {

// What the program has to do after a key.
enum class Action : std::uint8_t {
    None,
    Start,
    SetDefault,
    GoBack,  // this and the next two are asked about first
    Copy,
    Shell,
    Confirmed,  // what was asked about last
    ConfirmedOnlyLook,
    Unlock,  // take_password() has it
    LookAgain,
    Restart,
    SwitchOff
};

// Something that needs a yes.
struct Question {
    std::string text;
    Action yes = Action::None;
    Action only_look = Action::None;  // for the key r, when there is this third answer
};

// One that is just being typed.
struct TypedPassword {
    Secret typed;
    bool is_visible = false;
};

class Menu {
public:
    // A line that can be chosen.
    struct Row {
        const System* system = nullptr;
        std::size_t installation = 0;  // which one it belongs to
        bool is_snapshot = false;
    };

    void set_installations(std::vector<Installation> installations);
    void set_notes(std::vector<std::string> notes) { notes_ = std::move(notes); }
    void set_hibernated(bool hibernated) { hibernated_ = hibernated; }
    void set_default(std::optional<Choice> choice) { default_ = std::move(choice); }
    void set_message(std::string message) { message_ = std::move(message); }
    void set_countdown(std::optional<int> seconds) { countdown_ = seconds; }
    void set_locked(std::size_t disks) { locked_ = disks; }
    void set_looked(bool looked) { has_looked_ = looked; }  // at the disks
    void ask_password() { password_.emplace(); }
    [[nodiscard]] Secret take_password();
    void ask(Question question) { question_ = std::move(question); }
    // Moves to this system or snapshot, and to its kernel. False: it is not there or cannot be started.
    [[nodiscard]] bool choose(const Choice& choice);

    [[nodiscard]] Action press(const KeyPress& press);

    [[nodiscard]] std::vector<Row> rows() const;
    [[nodiscard]] std::size_t position() const { return position_; }
    [[nodiscard]] const System* chosen_system() const;
    [[nodiscard]] const Kernel* chosen_kernel() const;  // null when it cannot be started
    [[nodiscard]] std::size_t kernel_position() const { return kernel_; }
    [[nodiscard]] std::string arguments() const;  // as they are changed, or as the system has them
    [[nodiscard]] const std::vector<Installation>& installations() const { return installations_; }
    [[nodiscard]] const std::vector<std::string>& notes() const { return notes_; }
    [[nodiscard]] const std::optional<Choice>& default_choice() const { return default_; }
    [[nodiscard]] const std::string& message() const { return message_; }
    [[nodiscard]] const std::optional<Question>& question() const { return question_; }
    [[nodiscard]] std::size_t locked() const { return locked_; }  // encrypted disks that are not open
    [[nodiscard]] bool has_looked() const { return has_looked_; }
    [[nodiscard]] const std::optional<TypedPassword>& password() const { return password_; }
    [[nodiscard]] std::optional<int> countdown() const { return countdown_; }
    [[nodiscard]] bool is_editing() const { return edited_.has_value(); }
    [[nodiscard]] std::size_t cursor() const { return cursor_; }

private:
    void move_to(std::size_t position);
    void move_by(std::ptrdiff_t steps);
    void open_snapshots();
    void close_snapshots();
    [[nodiscard]] Action start();
    [[nodiscard]] Action press_letter(char letter);
    [[nodiscard]] Action press_on_snapshot(Action action);
    [[nodiscard]] Action press_in_list(const KeyPress& press);
    [[nodiscard]] Action press_in_password(TypedPassword& password, const KeyPress& press);
    [[nodiscard]] Action press_in_editor(std::string& text, const KeyPress& press);

    std::vector<Installation> installations_;
    std::vector<std::string> notes_;
    std::optional<Choice> default_;
    std::optional<std::size_t> open_;  // the installation whose snapshots are shown
    std::size_t position_ = 0;         // in rows()
    std::size_t kernel_ = 0;           // of the chosen system
    std::optional<int> countdown_;     // seconds
    std::optional<std::string> edited_;
    std::size_t cursor_ = 0;  // in edited_
    std::string message_;
    std::optional<Question> question_;  // the next key answers it
    std::optional<TypedPassword> password_;
    std::size_t locked_ = 0;
    bool has_looked_ = true;
    bool hibernated_ = false;
};

}  // namespace boot
