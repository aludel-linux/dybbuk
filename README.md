# DYBBUK

*Didn't You Boot Btrfs Using Kexec?* A dybbuk is a spirit that takes over the body of somebody else.

A boot menu for btrfs, in the way of ZFSBootMenu: one EFI file, a small Linux with a menu, that finds the systems and
snapshots on btrfs file systems and starts one of them with the kernel that lies inside it. No list of entries is kept
anywhere, so none has to be kept up to date.

State: a prototype. Nearly all tests ran in virtual machines. On 2026-12-26 it started an Aludel with an NVIDIA card on a real
laptop, from a btrfs that holds a second system, too; going back, copies and encrypted disks were not tried there yet. It writes
to a disk only after a question: when it goes back to a snapshot, makes a new system out of one, or opens a shell. What starts by itself is kept in the memory of the firmware (EFI
variables). The order of work, the decisions and the rules for the code are in [DESIGN.md](DESIGN.md), what is tested and what is
not in [PLAN-TESTOW.md](PLAN-TESTOW.md).

![The menu](menu.png)

Only text, so a serial line shows the same.

## In the menu

| Key | Does |
| --- | --- |
| Enter | starts the chosen system |
| Right, Left | shows its snapshots, hides them |
| `k` | the next kernel of that system |
| `e` | changes the arguments, for this start only |
| `d` | this one starts by itself from now on |
| `b` | goes back to the chosen snapshot; the present system becomes a snapshot itself, as with `alm snapshots back` |
| `c` | makes a new system beside the old one out of the chosen snapshot |
| `s` | a shell of the chosen system, with it as `/`; `r` at the question: one that cannot write |
| `o` | opens an encrypted disk |
| `u` | looks at the disks again |
| `r`, `p` | restarts, switches off |

When the menu itself has broken twice, it opens without looking at the disks, and says so; `u` looks at them.

It starts something by itself only when that was chosen before, or when there is just one system. A hibernated system stops that, unless it is
the only one, and nothing is written then. There is always most of a second to press a key, also with `wait 0`.

When the files of the users are in the same subvolume as the system, they go back too. The question says so.

## What a system needs

- `/boot` on the same btrfs file system: a directory of the system, or a subvolume of its own
- a kernel built with `CONFIG_KEXEC_FILE`, as distributions have it. Without it the system starts, but does not see EFI variables
- its arguments in `/etc/kernel/cmdline`, or in `/etc/default/grub`. `root=` and the subvolume are always put in by the menu

## Encrypted disks

LUKS1 and LUKS2 with a password. The menu asks at the start when what starts by itself is on a locked disk, or when nothing else is
there; one password is tried on all locked disks. The system does not ask again: its kernel gets the password through memory, at the places
where the usual programs look (systemd, the `encrypt` hook of mkinitcpio, dracut). When they do not find it there, they ask as always.

- The keyboard is an American one in the menu, and a password can only have letters that are on it
- Not known here: other ciphers than `aes-xts-plain64`, key files, TPM, FIDO, LVM. The menu says so and leaves the disk alone
- With an encrypted swap that is still locked nobody can tell whether a system is hibernated, unless systemd left its note in the
  firmware; before anything is written the menu says that

## Next to GRUB

    sudo image/grub-entry.sh install BOOT.EFI                      # one more entry; GRUB and its default stay
    sudo image/grub-entry.sh remove                                # as it was before, to the byte

A way to try it that loses nothing. [LAPTOP.md](LAPTOP.md) (in Polish) has the steps in a safe order.

## In a running system

Containers of podman and docker are systems in subvolumes too; they are not shown. A kernel without an initramfs in `/boot` is marked, and never picked by itself while another one has its own. `dybbuk list` also shows the arguments and the initramfs each system would be started with.

The same program, as root: `dybbuk list`, `default SYSTEM [KERNEL]`, `once SYSTEM [KERNEL]`, `forget default|once`, `wait SECONDS`.

## Building

    cmake -S . -B build -G Ninja && cmake --build build            # the program, one static file
    image/build.sh LINUX-SOURCES WORKDIR build/dybbuk          # WORKDIR/BOOT.EFI, needs GNU bc

## Checking

    tests/check.sh                                                 # warnings, clang-tidy, layout, tests, sanitizers
    tests/vm/check.sh LINUX-SOURCES SYSTEM build/dybbuk WORKDIR   # the whole way, in a virtual machine

`tests/vm/make.sh` says what SYSTEM is; `tests/vm/kernels.sh` builds the kernels for it.

Why the program does what it says, and does not break its memory, is argued step by step at the end: [The proof](#the-proof).

## Licence

GNU General Public License, version 2 only (`LICENSE`, `GPL-2.0-only`), like Linux. The EFI file is a Linux kernel with DYBBUK
inside: whoever passes it on has to offer the sources of both, that is this directory and the kernel it was built from, with
`image/kernel.config`.

## The proof

### What exactly it proves

**If** Linux, btrfs and the hardware do what the assumptions A1 to A9 say, **then** the part of DYBBUK that is written on top of Linux
(everything in `src/`) keeps these ten promises:

| | Promise |
| --- | --- |
| T1 | Every system and every snapshot is in the list, exactly once |
| T2 | What starts is exactly what was chosen, or nothing starts and the menu says why |
| T3 | Nothing starts by itself but what was set to; "once" works at most once; a key always stops it |
| T4 | No disk is written before `y` was pressed at the question about just that change |
| T5 | A hibernated system is not destroyed without a question |
| T6 | Going back is done as a whole or not at all, and the present system is never lost |
| T7 | A copy changes nothing that was there before |
| T8 | A password never comes to a disk, into the firmware or into the arguments of a kernel |
| T9 | It always comes back to the menu, or jumps |
| T10 | **Memory:** it does not write outside of its memory, does not lose any, does not take all there is; and if it broke all the same, only the menu would end and begin anew, not the computer |

It does **not** prove that Linux, a driver, the firmware or the hardware is without faults, that the started system reaches its desktop, or
that a graphics card survives `kexec`. The full list is [below](#what-it-does-not-cover).

What kind of proof it is: an argument on paper, kept beside the code, with the names of the functions it speaks of. No proof checker has
read it. Where there is a finite number of cases, a program goes through all of them; those places are marked **[counted]**, and
`tests/check.sh` counts again each time. The same in Polish: [DOWOD.md](DOWOD.md).

### Assumptions

| | Assumed | Because |
| --- | --- | --- |
| A1 | System calls do what their description says, and give an error when they did not. Compiler and standard library are right | the ground everything stands on. One fault of the compiler was found and is avoided, see T10 |
| A2 | Nobody else changes the disks while the menu runs | the small kernel starts nothing but `/init` |
| A3 | btrfs mounted with `ro,rescue=nologreplay` writes nothing | `check_ro_option` in `fs/btrfs/super.c`; the tests compare the sum of the whole disk |
| A4 | One exchange of names, one renaming, making or removing is one transaction of btrfs each. After a loss of power the disk has the state after some number of **first** operations, never half of one | `btrfs_rename_exchange` in `fs/btrfs/inode.c`: one transaction handle |
| A5 | A disk that says it has written has written | hardware |
| A6 | When memory runs out, Linux ends an ordinary process and never process 1; from a process that has ended it takes back all memory, files and mounts | `oom_unkillable_task` in `mm/oom_kill.c`, `do_exit` |
| A7 | `kexec_file_load` takes the very bytes it was given, and `reboot(KEXEC)` jumps to them | interface of Linux |
| A8 | Kernel and initramfs of the chosen system work, and obey `root=` and `rootflags=` | no longer our program |
| A9 | What a system mounts is in its `/etc/fstab`; that it sleeps is told by its swap, `resume=` or `HibernateLocation` | custom of the distributions |

### T1. Every system is in the list exactly once

Every subvolume with an `os-release` (not empty, up to 1 MiB) is there once. Left out are the layers of containers, a part of a snapshot
beside which there is a `boot-root` (that one is listed), what is more than 64 subvolumes deep, and paths of more than about 4000 bytes.

1. `search_tree` asks btrfs for its items in the order of their keys. `advance_key` gives the very next key (object, type, offset): it adds one
   to the last field that is not at its largest, and sets the lower ones to zero. There is no key in between, so nothing is skipped
2. It ends when the answer is empty or there is no next key. After 100 000 questions there is an **error**, not a shorter list
3. `full_path` goes up from the subvolume by its back reference. Each has exactly one, so there is one path
4. `find_installations` takes each subvolume once and puts it in one place: systems or snapshots. Each snapshot then goes below one system
   (`find_origin` gives one), or among those without a system, which stand alone. ∎

### T2. What was chosen is what starts

With system S and kernel K chosen, either the jump goes to the image K out of the `/boot` of S, with its initramfs and with arguments that the
kernel reads as "the root is S", or there is a message and no jump.

1. *The choice is valid.* `chosen_kernel()` gives a kernel only when the system has no `problem` and the number is smaller than the number of
   kernels. Without one, `start()` gives `None` **[counted]**
2. *The files are the right ones.* They are opened below the directory of S by `openat2` with `RESOLVE_IN_ROOT`, so no link leads out of S.
   Between looking and opening nothing has changed (A2, and the mount is read-only)
3. *They are whole.* `append` reads to the end; every error of reading or writing and every empty file is an error. Between the parts there
   are zeros up to a multiple of 4 and 4 more, which the kernel skips
4. *The arguments* are right by Lemma A. Those that are too long are refused by the kernel itself
5. Each step gives a `Result`, and `jump()` can be reached only after `load_kernel` succeeded. The rest is A7. ∎

**Lemma A.** In what `arguments_for_root` gives, the kernel sees one `root=`, one `rootfstype=`, one `rootflags=` with one subvolume, and one of
`ro` and `rw`; and they point to S.

- Ours stand in front. Of the arguments of the system all those are dropped that begin with these names once their quotation marks are off
- `split_arguments` cuts where the kernel does: at blanks outside of quotation marks. The kernel also takes `\v`, `\f` and the byte 0xA0 for a
  blank. One more cut in the rest does not touch ours, which stand before it
- A path is written by name only when it has nothing but ASCII letters, digits and `_@/.-+:`, none of which means anything to the kernel or to
  the scripts of an initramfs. Any other is given by its number
- **[counted]** 54 241 rows of up to 4 out of 15 difficult arguments, and 65 025 names, which is every pair of bytes, read as `next_arg` in
  `lib/cmdline.c` reads them

Arguments that a human changed with `e` go as they were typed. An argument of the system with 0xA0 right before `root=` would give the kernel
a second one, as it would without DYBBUK.

### T3. Starting without a human

While nothing is hibernated (for that see T5): (a) without a key only this starts: what was asked for once, else the default, else the only system.
(b) "Once" works at most once. (c) It can always be stopped. (d) After a start that failed, or a menu that broke, nothing starts by itself.

- (a) `ask` gives `Start` without a key only while it counts, and it counts only when `begin` gave a number of seconds. That needs
  `menu.choose` to have found the system with a kernel, and the choice comes from `automatic_choice`, in this order
- (b) `take_once` deletes the variable, then **reads it again**, and gives the choice only when it is gone. Whatever happens later finds
  it deleted
- (c) Between showing the menu and starting there are at least 0.7 seconds, also with `wait 0`. Any key ends the counting **[counted]**
- (d) `may_start_by_itself` is set to false before every `finish`, and in every menu that is not the first one. ∎

### T4. No disk is written without a yes

1. All places in `src/` that open for writing, mount, make or remove are of four kinds: (i) `/run`, `/dev`, terminals and the device mapper, which
   is memory; (ii) EFI variables; (iii) mounts that are read-only with `nologreplay` (A3); (iv) `mount_for_writing` and the shell that may
   write. Block devices are only ever opened with `O_RDONLY`
2. Kind (iv) can be reached only from `carry_out`, and that only when the action is `Confirmed` and there is a proposal.
   `ConfirmedOnlyLook` gives `ReadOnly`, which is kind (iii) again
3. The menu gives `Confirmed` only when a question stood there and the last key was `y` **[counted]**: 69 905 rows of up to 4 out of 16 keys, with
   one and with two systems. In general: `press` takes the question away at any key, and `Confirmed` is only in the field `yes` of a question
4. The answer is to the question that is seen: every new question replaces the proposal, keys from before it was shown are thrown away, and
   so is the rest of the keys that came together. ∎

EFI variables are changed by `d` and by "once" (T3). That is said, and it is no disk.

### T5. A hibernated system

When it can be seen that a system sleeps (A9), nothing but waking the only system goes without a question, and the menu writes to no disk.

- Swap: `recognize` looks for the mark on every device. A swap file: by `resume_offset=`; a device named in a way that is not known means looking at
  all of them. systemd: the EFI variable
- `propose` then gives an error for going back and for a copy, and the shell gets `yes = ConfirmedOnlyLook`
- `start()` leaves out the question only for the only system, never for a snapshot of it **[counted]**. Without a human `choice_to_wake` decides,
  which chooses none of several
- A swap that is locked or missing cannot be looked into: the question then carries a warning. ∎

### T6. Going back: all or nothing

A plan has parts i = 1..n, each with a source sᵢ (the snapshot), a place pᵢ (where the system is) and a place kᵢ where the present one is kept. At
first pᵢ holds Oᵢ, the present system, and sᵢ holds Mᵢ, the snapshot. What the plan makes sure of (`check_places`, `plan_going_back`):

- W1. All places are different, all sources are different, no place is a source
- W2. No place is inside another; p₁ is the chosen system and s₁ is the part `root`
- W3. All kᵢ are in a new directory D that is not there yet (else `make_new_directory` fails), outside of every pⱼ, with different names

**(a) When nothing fails,** pᵢ holds a copy of Mᵢ in the end, and kᵢ holds Oᵢ. All copies are made before the first exchange, so each is a copy of Mᵢ.
Exchange i touches only pᵢ and kᵢ, and by W1 and W3 no other one touches these. Subvolumes inside pᵢ went along to kᵢ, and `move` brings them
back to their path; one that cannot move stays in kᵢ and is named in the message. ∎ **[counted]** 9724 descriptions of a snapshot, all rows of up to
three parts out of three names and seven places: this result, or a refusal.

**(b) When one step fails,** all is as before. After each step that succeeded `WayBack` gets its reverse, and goes through them from the last one,
so each finds just the state after its own step; by induction the first state comes back. Only an empty `.alm-snapshots` may stay. Tested for
each step. ∎

**(c) When taking back fails too,** the present system is not lost. The only step that removes content is `remove_subvolume(kᵢ)`. It was noted
**before** the exchanges, so it comes after all of them are taken back, and `go` stops at the first failure. So it is reached only when every kᵢ holds
the copy again and not Oᵢ. Tested for each pair of steps. ∎

**(d) When the power goes,** the disk has the state after some first operations (A4).

- *One part:* p₁ changes in one operation, so it is always the whole old or the whole new system. This needs nothing more
- *Several parts, subvolumes inside, the default subvolume:* between two exchanges the state would be mixed. It comes to the disk only when btrfs commits
  just there. The last copy ends a transaction, so the new one is a fraction of a second old, and the clock of btrfs waits 30 seconds; but a
  lack of space or a `balance` that goes on may make it earlier. **This is not proved, only unlikely.** Nothing is lost then: all is in D
- After the message of success it is on the disk: `syncfs` came before (A5)

**(e) The system is of one age.** The plan refuses when `/usr`, `/etc`, `/opt` or the only list of packages is not in the snapshot: on another disk, in
another subvolume of the `fstab` (`check_mounts`), or in a subvolume inside the system (`check_inside`). **[counted]** for 14 directories.

### T7. A copy

`make_copy` makes one new path. `plan_copy` refuses one that is taken, and btrfs overwrites none. Only the `fstab` inside the copy is changed.
When a step fails, just this copy is removed. No other path is ever a target, so what was there stays as it was. The two share nothing, as a
system in several parts is refused. ∎

### T8. Passwords

- Only the making of a key, `Vault` and `make_handover` read a password. What the last one gives goes only into `/run/initramfs`, which is memory,
  and from there to `kexec`. Disks are mounted read-only at that time, and nobody switches swap on
- A system gets only the passwords of disks it lies on, or that it names itself
- The file is overwritten and deleted once it was taken, after an error too. The keys in the device mapper are closed before the jump. ∎

This is about the ways a password takes. It does not say that no trace is left in memory, on the stack or in the buffer of a terminal.

### T9. It does not stop

- Every loop has a limit, or makes a finite text shorter each time. Three wait without end: the menu for a key, the shell for a human, process 1 for
  the menu. There is no recursion (clang-tidy checks that)
- `run_menu` comes back with a message or jumps, and is then called again. If it throws or breaks, T10 brings it back. ∎

A driver that hangs, on a dying disk for example, makes the program wait too.

### T10. Memory

**(a) It does not read or write outside of its memory.**

1. Clang lists every place where memory is used through a pointer without a known end (`-Wunsafe-buffer-usage`). In all of `src/` there is **one**:
   the arguments the kernel gives to `main`. `tests/check.sh` fails when there is a second one
2. So all other access goes through containers, and in the finished program too each of them compares the index with its size
   (`_GLIBCXX_ASSERTIONS`). A wrong index ends the menu instead of touching foreign memory; then (e) holds
3. Copying into a buffer of a fixed size is done by `copy_into` only, which compares the sizes in the same way
4. System calls get the address and the size from the same object. The device mapper is told 4096, the size of its buffer
5. Foreign data is read by `slice` and `read_little`, which know the end, and hundreds of thousands of damaged samples go through the sanitizers
6. Only the hash Argon2 has several threads. Each writes its own lane, and reads of others only the quarters that all have finished; they are waited
   for after each quarter. The thread sanitizer sees nothing else

One kind of mistake is not excluded by these steps alone: to use a view or an iterator after its text or list is gone. Against that there are the
warnings of Clang (`-Wdangling`), a review, and all tests under the address sanitizer, which found none. That is evidence and not a proof; the proof
for that case is (e). ∎

**(b) It gives everything back, once.** There is no `new` and no `delete` in the program: each piece has one owner that gives it back at its end, also
when an error goes past. **[counted]** Six kinds of work, which are lists, headers, keys, plans, the menu and the passwords, make 1810 requests for memory
together. Each one was refused in turn: every time all that was taken came back, and the same work was right afterwards. After 300 rounds
nothing more is taken than after one. ∎

This met a known fault of the compiler, [PR c++/125771](https://gcc.gnu.org/bugzilla/show_bug.cgi?id=125771): GCC 12 to 16 give a piece back twice
when memory runs out inside of braces in braces that do not name their type. The code no longer has that form, and `tests/check.sh` has Clang look for it.

**(c) It does not take everything.** Before anything else `limit_memory` allows the menu 7/8 of what is free (`RLIMIT_DATA`, which Linux keeps). A
request beyond that is an error in the program and takes nothing. A password that needs more, and a kernel with an initramfs that would not fit three times,
are refused with the number of MiB; a file system with more in it than fits is left out of the list. The stack: nothing calls itself, so all functions
of the program together, each once, are an upper bound for it; that is 274 KiB of 8 MiB, and 12 of 256 KiB in the threads. ∎

**(d) No change to a disk is left half done for want of memory.** Before the first step `has_room_for` really takes more than all steps need, and gives
it back. Nobody else in the process takes memory meanwhile, so each step gets its own. **[counted]** With every amount of memory in small steps, 2676 tries:
either nothing was changed, or all of it. ∎

**(e) If it broke all the same, the computer goes on.** Say there is a mistake in the menu that nothing above excludes.

1. The menu is an ordinary process. Process 1 is only `keep_running`: it calls `fork`, `waitpid` and `nanosleep` in a loop. It takes no memory, reads
   no foreign data and has no way out of the loop, so it neither ends nor breaks
2. A process cannot write into the memory of another one, so a mistake in the menu cannot reach process 1
3. When memory runs out, Linux ends the menu and not process 1 (A6). Before this was split, the whole computer would have stopped with it
4. With the menu go its memory, its files, its mounts, which are in a name space of its own, and the shell. What Linux keeps, opened encrypted
   disks, the next menu closes first
5. The new menu starts nothing by itself (T3d), and it says what happened
6. When two have ended, the next ones do not look at the disks until `u` is pressed (`run_menus`). So something on a disk that breaks the menu each time
   cannot keep it from the screen: it still reads the variables of the firmware and
   the names of opened disks, and draws an empty list ∎

What this cannot give: a system on a disk that breaks the menu each time cannot be started from it. The menu can then restart the computer or switch it
off, and the system has to be started in another way, as with GRUB beside it.

Tested with ten ways to break, among them writing where it may not, `abort`, a stack without end and `kill -9`; and in a virtual machine with the real
`/init`, where one menu breaks while it looks at the disks and another takes all memory of the computer. Each time the menu is there again, the disk is unchanged, and a system starts.

A menu that breaks in the middle of a change is like a loss of power: T6 (d) holds, with its one exception.

### What writing it down has found

Each was first shown by a test and then corrected.

| Step | What was wrong | What could have come of it |
| --- | --- | --- |
| T10e | the whole menu was process 1 | any mistake in it, or a lack of memory, would have stopped the computer |
| T10b | braces in braces, a fault of GCC 12 to 16 (PR c++/125771) | memory given back twice when it runs out |
| T10d | a change did not look for memory first | a system half changed |
| W1, W2 | a snapshot could name one place twice, or no `root` | a copy of `/usr` where the system was; the old one was kept |
| W3 | `.alm-snapshots` itself could be a part | a failure half way, taken back; now a refusal before the question |
| T6e | a subvolume inside the system, `/usr/` with a slash, and lines of the `fstab` without options were not looked at | old programs with a new list of packages |
| Lemma A | `"root=/x"` in quotation marks stayed | the kernel would have taken a foreign root |
| Lemma A | a name with the byte 0xA0, as in `à`, was written as it is | a kernel without an initramfs would have cut it |

### What it does not cover

- Linux, btrfs, the firmware, GRUB and the hardware (A1 to A9): among them faults in the memory of Linux itself, and broken memory chips
- What happens after the jump: whether the system reaches its desktop, whether the graphics card survives `kexec`
- Memory used after it was given back: tested and not proved (T10a). If it happened, the computer would go on, but the menu could break, show
  something wrong or, right in the middle of a change that was agreed to, make a wrong one
- What a human does in the shell, being root there, also in the one that is only to look
- Several parts at a loss of power (T6d), and traces of passwords in memory (T8)
- Whether the ciphers are right: known examples and the real `cryptsetup` test that
- Changes of the code after 2026-12-25. Whoever changes a function that is named here reads its point again
