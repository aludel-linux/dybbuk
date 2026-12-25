#include "actions.hpp"

#include <algorithm>
#include <ctime>

#include "text.hpp"

namespace boot {
namespace {

constexpr const char* mount_directory = "/run/dybbuk-writing";

Result<Proposal> propose_going_back(const Filesystem& filesystem, const System& system,
                                    const System& snapshot) {
    Result<GoingBack> plan = plan_going_back(filesystem, system, snapshot, std::time(nullptr));
    if (!plan) {
        return std::unexpected("Going back is not possible: " + plan.error() + ".");
    }
    const std::string name = system.name + " [" + harmless(system.subvolume.path) + "]";
    std::string text =
        "Go back to " + snapshot.about + "? " + name + " as it is now becomes snapshot " + plan->number + ".";
    if (plan->takes_home_along) {
        text += " THE FILES IN ITS /home GO BACK TOO.";
    }
    Question question{.text = text, .yes = Action::Confirmed};
    return Proposal{
        .plan = std::move(*plan), .filesystem = filesystem, .name = name, .question = std::move(question)};
}

Result<Proposal> propose_copy(const Filesystem& filesystem, const System& snapshot,
                              const std::string& beside) {
    Result<Copying> plan = plan_copy(filesystem, snapshot, beside);
    if (!plan) {
        return std::unexpected("A copy is not possible: " + plan.error() + ".");
    }
    const std::string text = "Make a new system " + harmless(plan->target) + " out of " + snapshot.about +
                             "? Nothing else changes.";
    Question question{.text = text, .yes = Action::Confirmed};
    return Proposal{.plan = std::move(*plan),
                    .filesystem = filesystem,
                    .name = snapshot.name,
                    .question = std::move(question)};
}

Result<Proposal> propose_shell(const Filesystem& filesystem, const System& system, bool hibernated) {
    Result<ShellPlan> plan = plan_shell(filesystem, system);
    if (!plan) {
        return std::unexpected("No shell: " + plan.error() + ".");
    }
    Question question{.text = "A shell in " + system.name + " [" + harmless(system.subvolume.path) +
                              "] that can change everything?",
                      .yes = Action::Confirmed,
                      .only_look = Action::ConfirmedOnlyLook};
    if (hibernated) {
        question = {.text = "A shell in " + system.name + "? Only to look: a system is hibernated.",
                    .yes = Action::ConfirmedOnlyLook};
    }
    return Proposal{.plan = std::move(*plan),
                    .filesystem = filesystem,
                    .name = system.name,
                    .question = std::move(question)};
}

Result<Proposal> with_warning(Result<Proposal> proposal, const std::string& warning) {
    if (proposal) {
        proposal->question.text += warning;
    }
    return proposal;
}

std::string tell_going_back(BtrfsStore& store, const GoingBack& plan, const std::string& name) {
    const Result<std::vector<std::string>> left_behind = go_back(store, plan);
    if (!left_behind) {
        return "Something went wrong: " + left_behind.error();
    }
    std::string text =
        name + " is as it was in the snapshot. What it was before is snapshot " + plan.number + ".";
    for (const std::string& path : *left_behind) {
        text += " " + harmless(path) + " stayed there.";
    }
    return text;
}

std::string tell_copy(BtrfsStore& store, const Copying& plan) {
    const Status made = make_copy(store, plan);
    return made ? "The new system is " + harmless(plan.target) + "." : "The copy failed: " + made.error();
}

}  // namespace

Result<Proposal> propose(Action action, const Menu& menu, const Survey& survey) {
    const std::vector<Menu::Row> rows = menu.rows();
    if (menu.position() >= rows.size()) {
        return std::unexpected("There is no system.");
    }
    const Menu::Row& row = rows[menu.position()];
    const Filesystem* const filesystem = filesystem_of(survey, *row.system);
    if (filesystem == nullptr) {
        return std::unexpected("Its file system is not there.");
    }
    if (filesystem->devices.size() > filesystem->device_count) {
        return std::unexpected("There are two copies of this file system here, so nothing is written.");
    }
    const std::string warning =
        survey.has_hidden_swap
            ? " A system may sleep on a disk that is locked or missing: then this destroys it."
            : "";
    if (action == Action::Shell) {
        return with_warning(propose_shell(*filesystem, *row.system, survey.hibernated), warning);
    }
    if (survey.hibernated) {
        return std::unexpected("A system is hibernated, so nothing is written.");
    }
    const System& system = menu.installations()[row.installation].current;
    if (action == Action::Copy) {
        return with_warning(
            propose_copy(*filesystem, *row.system, row.is_snapshot ? system.subvolume.path : ""), warning);
    }
    return with_warning(propose_going_back(*filesystem, system, *row.system), warning);
}

std::string carry_out(Proposal& proposal, Access access, const std::string& terminal) {
    if (const ShellPlan* const shell = std::get_if<ShellPlan>(&proposal.plan)) {
        const Status ended = run_shell(*shell, access, terminal);
        return ended ? "" : "No shell: " + ended.error();
    }
    if (const Status mounted = mount_for_writing(proposal.filesystem, mount_directory); !mounted) {
        return "Nothing was changed: " + mounted.error();
    }
    std::string told;
    if (Result<Tree> top = Tree::at(proposal.filesystem.mounted_at); top) {
        BtrfsStore store(std::move(*top));
        const GoingBack* const going_back = std::get_if<GoingBack>(&proposal.plan);
        told = going_back != nullptr ? tell_going_back(store, *going_back, proposal.name)
                                     : tell_copy(store, std::get<Copying>(proposal.plan));
    } else {
        told = "Nothing was changed: " + top.error();
    }
    unmount_filesystem(proposal.filesystem);  // the store is closed by now
    return told;
}

}  // namespace boot
