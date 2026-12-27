# A boot menu for btrfs

DYBBUK, "Didn't You Boot Btrfs Using Kexec?"; the command is `dybbuk`. Asked for on 2026-12-25: like ZFSBootMenu, with
`kexec`. The name was picked by the user on the same day.

## What it is

One EFI file. In it are a small kernel and one program. The firmware (or any boot loader) starts the file; the program finds
btrfs file systems, lists the systems and snapshots in them, and starts the chosen one with the kernel that lies inside it.
There is no list of entries anywhere, so nothing can be out of date.

    firmware -> BOOT.EFI [ small kernel + /init ] -> looks at disks -> menu -> kexec -> kernel of the chosen system

## Decisions

| Question | Decision | Why |
| --- | --- | --- |
| Jump | `kexec_file_load`, then `reboot(KEXEC)` | The menu is a Linux itself; this reaches the other kernel without the firmware. It takes files, so the kernel builds the memory layout, and passes on the screen, ACPI and the EFI runtime |
| Image | the kernel's own EFI stub, `/init` and the command line built in | One file, no systemd stub, no tool that puts parts together |
| Graphics | only what the firmware set up (`efifb`), no GPU driver | The next kernel finds the card as after any other boot loader |
| Modules | none, all drivers built in | One file, no udev, nothing to load |
| Language | C++23, one static program, standard library only | see below |
| User space | the program is `/init`; no shell, no busybox | Less that can break. A rescue shell is the one of the chosen system |
| Process 1 | only starts the menu, which is a process of its own | Linux stops the computer when process 1 ends, and cannot take its memory back. A menu that breaks begins anew; after two that broke, without looking at the disks |
| Disks | mounted read-only with `rescue=nologreplay` | A plain read-only mount of btrfs still writes: it replays the log. That would harm a hibernated system |
| Encryption | read by the program itself, no `libcryptsetup`; the data is read by the kernel (`dm-crypt`) | Only one thing is needed, from a password to a key. A wrong result cannot do harm: LUKS has a digest of the key, and it is compared before the disk is opened |
| Password for the next kernel | an initramfs behind the one of the system, in memory only | Nothing on the disk or in the arguments; every program that opens disks already looks into a file first |
| Look | one frame of text in the middle of a black screen, no pictures (the user, 2026-12-25) | It is the same on a monitor and on a serial line, and needs no library. On a monitor with many points the kernel's large letters are taken |
| Memory of choices | EFI variables of our own | "Once" has to be taken back before the start, and the disk is not to be written |

### Language

- **C++23** (chosen): most of what is needed exists in ALEMBIQUE in C++ (snapshots, kernels, the screen), one static file of
  about 2 MiB, the system calls (`kexec`, btrfs, `openat2`) are used directly
- Rust: safer when reading foreign data, but everything would have to be written again, and it is the only program in it.
  Instead: all that reads foreign data is tested with the sanitizers
- C: smaller by a megabyte, more code for the same
- Shell, as ZFSBootMenu has it: quick to write, needs a whole user space in the image, hard to test

## Parts

| File | Does | Tested |
| --- | --- | --- |
| `text`, `files` | words, lines, bytes with a known end; files, paths that cannot leave their system | unit test |
| `probe` | tells btrfs, LUKS and hibernated swap by their first bytes | unit test, damaged data |
| `subvolumes` | the list of subvolumes, from the kernel's tree search | parsing: unit test, damaged data; whole: virtual machine |
| `disks` | finds block devices, mounts file systems without writing | virtual machine |
| `settings` | files with shell variables, `fstab`, arguments of the kernel | unit test, damaged data |
| `kernels` | which kernels are in a `/boot`, which initramfs belongs to which | unit test, damaged data |
| `systems` | systems and their snapshots, from subvolumes. Needs only a directory, no real btrfs | unit test |
| `snapshots` | where programs keep snapshots, and what they write beside them | unit test |
| `rollback` | what has to be done to go back or to make a copy, and doing it in order, with the way back when a step fails | unit test: every step fails once, the power goes after every step |
| `store` | the single steps on a real btrfs | virtual machine |
| `shell` | the shell of the chosen system | virtual machine |
| `secret` | passwords and keys, wiped when they are not needed | unit test |
| `hash`, `argon2`, `aes`, `json` | what LUKS is made of | examples of the standards |
| `luks` | from a header and a password to the key | files made by `cryptsetup`, damaged data |
| `mapper`, `vault` | opens and closes disks in the kernel; which are open | virtual machine |
| `handover` | the password for the next kernel | unit test, virtual machine with real initramfs files of mkinitcpio and dracut |
| `choice` | default, once, time to wait: EFI variables | unit test, virtual machine |
| `guard` | process 1: starts the menu, and starts it again when it ends | unit test: ten ways to break; virtual machine: it takes all memory |
| `memory`, `copying` | how much memory there is and may be taken; copies that look at the size | unit test: every request refused once |
| `jump` | loads kernel, initramfs and arguments, and jumps | virtual machine |
| `menu`, `screen` | what a key does; what is seen. No terminal in either | unit test |
| `console` | monitor and serial line at once, keys | keys: unit test |
| `main`, `init`, `actions`, `commands` | process 1, and what it does after a key; the same program as a command of a running system | virtual machine |
| `image/` | settings of the small kernel, and the script that makes the EFI file | virtual machine |

## How the code is written

Asked for by the user: simple, readable, and of a standard NASA would not be ashamed of. The base is "The Power of Ten"
(G. Holzmann, JPL), with one exception:

1. Plain control flow: no `goto`, no recursion
2. Every loop has a limit that can be seen. Endless are only those that wait for a human: the menu and the shell
3. **Exception:** memory is taken while running. The rule is there for programs that run for years; this one runs for seconds.
   `new` and `delete` themselves are replaced in one place (`secret.cpp`), so that all memory is overwritten when it goes
4. A function fits on a page: 60 lines at most, one statement on a line
5. What has to be true is checked where it is used, in the finished program too, not only while testing
6. Data lives in the smallest scope, `const` where it can be
7. Every result is looked at. What can fail returns `Result<T>` (`std::expected`) and is `[[nodiscard]]`; no exceptions of our own
8. No macros besides what the system's headers need
9. No owning pointers, no pointer arithmetic on foreign data: bytes from a disk are read with `read_little`, which knows the end
10. No braces in braces for what owns memory, unless they name their type (GCC PR c++/125771), no copy without a size: `tests/check.sh` looks for both
11. No warnings with everything switched on, checked by clang-tidy as well, tests under the sanitizers, and what reads foreign
    data is also fed with damaged data

`tests/check.sh` checks all of it.

## Rules

- **A system** is a subvolume with an `os-release` and a kernel in `/boot` that is really a kernel (the header is read, names
  are not trusted). `/boot` may be a subvolume of its own on the same file system; on another partition it is said, not started
- **A snapshot** is a read-only subvolume, or one in a place where snapshots are kept (`.alm-snapshots`, `.snapshots`,
  `timeshift-btrfs`). It is listed below the system it was made from. Of `alm` the writable copy (`boot-root`) is started
- **Paths inside a system** are followed inside it only (`openat2`, `RESOLVE_IN_ROOT`): a link to `/boot/x` means its own
- **The list** is in the order of the names: going back gives a system another number, and it must not change its place then.
  Snapshots are in the order of the time that is shown, the newest first
- **Text from a disk** is shown without anything a terminal would obey. A character that takes two places on the screen, or none,
  is shown as `?`: it would push the frame aside, and the letters of the console have no picture for it anyway
- **Too deep**: a subvolume more than 64 subvolumes down, or with a path of more than about 4000 bytes, is not listed
- **A name that cannot be remembered** (a line break in it, or too long for a variable of the firmware) is refused with a message
- **A key** pressed before a question is there does not answer it
- **Kernels**: newest first; `.old`, and those without modules, are started only when a human picks them; copies of one release count once
- **The kernel that is started** has to be built with `CONFIG_KEXEC_FILE`. Without it (more exactly without `KEXEC_CORE`)
  it starts, but does not take over the firmware: no EFI variables in it, so no `efibootmgr` and no `dybbuk once`.
  Distributions have it; for a kernel of one's own the menu says when `/boot/config-RELEASE` shows that it is missing
- **Arguments**: `/etc/kernel/cmdline`, else `GRUB_CMDLINE_LINUX*` of `/etc/default/grub`. `root=` and the subvolume are always
  ours, so a snapshot starts itself and not what it was copied from. A subvolume with an unusual name is given by its number
- **Why this is right** is argued step by step in the [README](README.md#the-proof), in Polish in [DOWOD.md](DOWOD.md); what can be
  counted there is counted by `tests/exhaustive.cpp` and `tests/memory.cpp`
- **By itself** it starts only: what was asked for once; else the default; else the only system there is. When that is not
  there, or a hibernated system was found and there are several systems, it waits for a human. For a disk that is asked for
  and not there yet it waits a few seconds first
- **Hibernated** is told by the swap itself, by the swap file that `resume=` and `resume_offset=` name, and by the EFI variable
  `HibernateLocation` that systemd leaves
- **Once** is deleted first and started then. If it cannot be deleted, it is not used
- **A disk is written** only for what is described below, each time after a question, and never while a system is hibernated

## Passwords

- They are in the memory of the menu, in the initramfs that is put together in memory (`/run`, overwritten and deleted when the kernel has
  taken it), and in the next kernel until its initramfs is thrown away. Never on a disk, in an EFI variable or in arguments
- A system gets the passwords of the disks that it lies on, and of those that its own `crypttab` or arguments name. No others.
  So a system on somebody else's disk that names yours gets its password, when you open both and start that system
- A disk is closed before the jump and before a restart, so the kernel of the menu forgets its key
- All memory that the program gives back is overwritten first (`secret.cpp`): passwords also go through texts of the library
- A header may ask for no more than some minutes of work and no more memory than there is; otherwise the menu says so
- The menu does not protect against somebody who can change the EFI file: that would be Secure Boot
- Names out of a `crypttab` become file names: only letters, digits and `_-.` are taken

## Writing

- **Going back** (`b` on a snapshot) leaves the same on the disk as `alm snapshots back`: the present system becomes snapshot N
  in `.alm-snapshots/N`, with an `info`, whoever made the snapshot. That directory is where `alm` looks for it afterwards: in the
  subvolume that the `fstab` of the snapshot mounts at `/.snapshots` (`@snapshots`), else beside the snapshot itself, else at the top
  of the file system. Order: a writable copy of the snapshot is made in N; then
  copy and system change places in one step (`RENAME_EXCHANGE`); then subvolumes inside the system (`.snapshots`, containers)
  move over; then all is written out. Whenever the power goes, there is a whole system under its name.
  With `/usr` or `/etc` in a subvolume of its own there are several such steps, right after one another; they reach the disk
  together unless btrfs writes just between them
- A subvolume inside that cannot move over (a read-only one that is not in a subvolume like `.snapshots`) stays with the old
  system, and the menu says so
- When `/home` is in the same subvolume as the system, the files of the users go back too. The question says so
- When a step fails, everything before it is taken back, the last one first. When that fails too, it stops there: nothing is
  deleted that might be the only copy
- With two copies of one file system (a disk and its image) nothing is written: nobody knows which one is meant
- It refuses, before the question: when the snapshot has no kernel that fits it; when `/usr`, `/etc`, `/opt` or the list of
  packages is in a subvolume that the snapshot does not have (one inside the system counts too), or on another file system; when
  one part is inside another, or two parts have the same place; when
  the system is the top of the file system; when `/etc/fstab` names the subvolume by its number
- **A copy** (`c` on a snapshot) is a new system beside the old one, `@gentoo-from-8`, that can be written to. Its `fstab` is
  changed to name itself. Only for systems in one subvolume; otherwise the two would share the rest
- **The shell** (`s`) is the one of the chosen system, with that system as `/`: no tools of our own to keep up. It asks whether
  it may write; while a system is hibernated it may not. No network: the small kernel has none
- For writing, the file system is mounted again in the ordinary way, so its log is replayed

## Order of work

1. *Prototype*: find, menu, default, once, edit arguments, kexec; in a virtual machine
2. *Done on 2026-12-25:* going back, copies, the shell
3. *Done on 2026-12-25:* LUKS, with one password; an entry in GRUB; the frame
4. What is different between two snapshots (packages, kernels), from what `alm` wrote down
5. *Begun on 2026-12-26:* on the laptop, by its user, in the order of [LAPTOP.md](LAPTOP.md). The first system started
6. `alm kernel boot default|next` and HUSK know it

Not planned: Secure Boot (whoever wants it signs the file and the kernels), ZFS, other file systems for the system itself.
