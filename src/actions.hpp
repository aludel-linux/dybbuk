// What changes a disk or opens a shell: first a question for the human, then doing it.
#pragma once

#include <string>
#include <variant>

#include "menu.hpp"
#include "rollback.hpp"
#include "shell.hpp"
#include "survey.hpp"

namespace boot {

struct Proposal {
    std::variant<GoingBack, Copying, ShellPlan> plan;
    Filesystem filesystem;
    std::string name;  // of the system
    Question question;
};
// For Action::GoBack, Copy and Shell. Fails with the reason when it is not possible.
[[nodiscard]] Result<Proposal> propose(Action action, const Menu& menu, const Survey& survey);
// The file systems must not be mounted any more. Gives what to tell the human.
[[nodiscard]] std::string carry_out(Proposal& proposal, Access access, const std::string& terminal);

}  // namespace boot
