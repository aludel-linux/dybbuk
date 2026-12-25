#include "shell.hpp"

#include <fcntl.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>

#include "memory.hpp"
#include "settings.hpp"

namespace boot {
namespace {

constexpr const char* mount_point = "/run/shell";
constexpr std::size_t longest_error = 4096;

Status mount_subvolume(const std::string& device, std::uint64_t subvolume, const std::string& target,
                       Access access) {
    // Reading only means that nothing at all is written, not even the log.
    const bool reads_only = access == Access::ReadOnly;
    const std::string options =
        "subvolid=" + std::to_string(subvolume) + (reads_only ? ",rescue=nologreplay" : "");
    const unsigned long flags = reads_only ? static_cast<unsigned long>(MS_RDONLY) : 0;
    if (::mount(device.c_str(), target.c_str(), "btrfs", flags, options.c_str()) != 0) {
        return system_error("mounting " + target);
    }
    return {};
}

void mount_kernel_directories() {
    struct Entry {
        const char* type;
        const char* target;
    };
    constexpr std::array<Entry, 7> entries = {{{.type = "devtmpfs", .target = "/dev"},
                                               {.type = "devpts", .target = "/dev/pts"},
                                               {.type = "proc", .target = "/proc"},
                                               {.type = "sysfs", .target = "/sys"},
                                               {.type = "efivarfs", .target = "/sys/firmware/efi/efivars"},
                                               {.type = "tmpfs", .target = "/run"},
                                               {.type = "tmpfs", .target = "/tmp"}}};
    static_cast<void>(::mkdir("/dev/pts", 0755));
    for (const Entry& entry : entries) {
        // A shell without one of them is better than none.
        static_cast<void>(::mount(entry.type, entry.target, entry.type, MS_NOSUID, nullptr));
    }
}

// The system becomes "/" for this process. Gives what could not be mounted in it.
Result<std::string> enter_system(const ShellPlan& plan, Access access) {
    if (::mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr) != 0) {
        return system_error("mounts of its own");
    }
    if (::mkdir(mount_point, 0700) != 0 && errno != EEXIST) {
        return system_error(mount_point);
    }
    if (const Status mounted = mount_subvolume(plan.device, plan.root, mount_point, access); !mounted) {
        return std::unexpected(mounted.error());
    }
    if (::chroot(mount_point) != 0 || ::chdir("/") != 0) {
        return system_error("going into the system");
    }
    // From here on a link in the system cannot lead out of it.
    mount_kernel_directories();
    std::string missing;
    for (const ShellPlan::Mount& mount : plan.mounts) {
        // Perhaps it is just what has to be repaired.
        if (const Status mounted = mount_subvolume(plan.device, mount.subvolume, mount.target, access);
            !mounted) {
            missing += mounted.error() + "\n";
        }
    }
    return missing;
}

Status take_terminal(const std::string& terminal) {
    const int descriptor = ::open(terminal.c_str(), O_RDWR | O_CLOEXEC);
    if (descriptor < 0) {
        return system_error(terminal);
    }
    if (::ioctl(descriptor, TIOCSCTTY, 0) != 0) {
        return system_error(terminal);
    }
    for (const int standard : {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO}) {
        if (::dup2(descriptor, standard) < 0) {
            return system_error(terminal);
        }
    }
    return {};
}

// Comes back only when there is no shell.
Status become_shell(const ShellPlan& plan, Access access, const std::string& terminal) {
    static_cast<void>(::prctl(PR_SET_PDEATHSIG, SIGKILL));  // it does not outlive the menu
    static_cast<void>(::setsid());
    lift_memory_limit();
    const Result<std::string> missing = enter_system(plan, access);
    if (!missing) {
        return std::unexpected(missing.error());
    }
    if (const Status taken = take_terminal(terminal); !taken) {
        return taken;
    }
    const std::string greeting = *missing + plan.name +
                                 (access == Access::ReadOnly ? ", only to look at." : ".") +
                                 " \"exit\" leads back to the menu.\n";
    static_cast<void>(::write(STDOUT_FILENO, greeting.data(), greeting.size()));
    std::string type = terminal.ends_with("tty1") ? "TERM=linux" : "TERM=vt220";
    std::string home = "HOME=/root";
    std::string path = "PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin";
    std::string language = "LANG=C.UTF-8";
    const std::array<char*, 5> environment = {type.data(), home.data(), path.data(), language.data(),
                                              nullptr};
    for (std::string shell : {"/bin/bash", "/usr/bin/bash", "/bin/sh", "/usr/bin/sh"}) {
        std::string login = "-l";
        const std::array<char*, 3> arguments = {shell.data(), login.data(), nullptr};
        ::execve(shell.c_str(), arguments.data(), environment.data());
    }
    return system_error("it has no shell");
}

Status wait_for(pid_t child) {
    while (true) {  // for as long as the human needs
        if (::waitpid(child, nullptr, 0) == child) {
            return {};
        }
        if (errno != EINTR) {
            return system_error("waiting for the shell");
        }
    }
}

}  // namespace

Result<ShellPlan> plan_shell(const Filesystem& filesystem, const System& system) {
    const Result<Tree> root = Tree::at(filesystem.mounted_at).and_then([&](const Tree& top) {
        return top.below("/" + system.subvolume.path);
    });
    if (!root) {
        return std::unexpected(root.error());
    }
    ShellPlan plan{
        .device = filesystem.devices.front(), .root = system.subvolume.id, .mounts = {}, .name = system.name};
    for (const MountEntry& entry : parse_fstab(root->text("/etc/fstab"))) {
        const auto subvolume = std::ranges::find(filesystem.subvolumes, entry.subvolume(), &Subvolume::path);
        const bool is_ours = entry.type == "btrfs" && filesystem.is_source(entry.source);
        if (is_ours && entry.target.size() > 1 && !entry.subvolume().empty() &&
            subvolume != filesystem.subvolumes.end()) {
            plan.mounts.push_back({.subvolume = subvolume->id, .target = entry.target});
        }
    }
    std::ranges::stable_sort(plan.mounts, {},
                             [](const ShellPlan::Mount& mount) { return mount.target.size(); });
    return plan;
}

Status run_shell(const ShellPlan& plan, Access access, const std::string& terminal) {
    std::array<int, 2> ends{};
    if (::pipe2(ends.data(), O_CLOEXEC) != 0) {
        return system_error("a pipe");
    }
    const File reading(ends[0]);
    File writing(ends[1]);
    // With processes and mounts of its own: when the shell ends, nothing of either is left.
    constexpr unsigned long flags = CLONE_NEWPID | CLONE_NEWNS | SIGCHLD;
    const auto child = static_cast<pid_t>(::syscall(SYS_clone, flags, nullptr, nullptr, nullptr, nullptr));
    if (child < 0) {
        return system_error("a new process");
    }
    if (child == 0) {
        const Status failed = become_shell(plan, access, terminal);
        ::_exit(!failed && write_all(writing, failed.error()) ? 1 : 2);
    }
    writing = File();
    // It ends when the shell has begun, for then the other end is closed.
    const Result<std::string> error = read_up_to(reading, longest_error);
    if (const Status ended = wait_for(child); !ended) {
        return ended;
    }
    if (error && !error->empty()) {
        return std::unexpected(*error);
    }
    return {};
}

}  // namespace boot
