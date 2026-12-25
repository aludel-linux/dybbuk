#!/usr/bin/env python3
"""Starts the test machine again and again: tests/vm/run.py WORKDIR BOOT.EFI

Each start goes the whole way: firmware, the menu, kexec, the chosen system. Keys go in over the serial line.
Works on copies of the disks that tests/vm/make.sh made."""
import os, shutil, sys, time
from machine import *

work, efi = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
shutil.rmtree(work + "-run", ignore_errors=True)
enter(work + "-run", efi, work)
s = Start("""mkdir -p /mnt; mount -o subvolid=5 /dev/vda /mnt; mkdir -p /mnt/.alm-snapshots/2
btrfs subvolume snapshot -r /mnt/@gentoo /mnt/.alm-snapshots/2/root; btrfs subvolume snapshot /mnt/.alm-snapshots/2/root /mnt/.alm-snapshots/2/boot-root
printf 'time 1766000000\\nwhy a test\\n' > /mnt/.alm-snapshots/2/info; sync
dybbuk list; dybbuk default @second && dybbuk wait 1; echo "said $?"; dybbuk default @nothing; echo "said $?" """)
check(s.wait(KEYS), "the menu comes", s.text, needed=True)
menu_after = time.time() - s.began
check("Gentoo Linux  test  [@gentoo]" in s.text and "Aludel Linux  test  [@second]" in s.text, "both systems", s.text)
check("Starts in" not in s.text, "it waits when nothing was chosen before", s.text)
s.press(ENTER)
t = s.finish()
runs(t, A, "@gentoo", "the first system, with its own kernel")
check("rootfstype=btrfs" in t and "wrong" not in t, "arguments of its own, but our root", t)
check("order: @second" in t and "order: said 0" in t and "order: said 1" in t, "the command", t, needed=True)

before = sum_of("disk.img")
s = Start()
check(s.wait("Starts in"), "it counts", s.text)
s.press(UP)
check(s.wait(KEYS), "a key stops that", s.text)
s.press("p")
s.machine.wait(20)
check(sum_of("disk.img") == before, "nothing on the disk was changed, even with a log to replay")

t = Start("dybbuk once @gentoo; echo said $?").finish()
runs(t, B, "@second", "the default starts by itself, with the other kernel")
t = Start("dybbuk list").finish()
runs(t, A, "@gentoo", "once")
check("(once)" not in t and "order: @second  (default)" in t, "and it is forgotten", t)
t = Start("dybbuk once .alm-snapshots/2/boot-root; echo said $?").finish()
runs(t, B, "@second", "then the default again")
t = Start("dybbuk forget default; echo said $?").finish()
runs(t, A, ".alm-snapshots/2/boot-root", "a snapshot")

s = Start()
s.wait(KEYS)
s.press(RIGHT)
check(s.wait("a test"), "snapshots in the menu, with their reason", s.text)
s.press("e")
s.wait("Esc: back")
s.press(" added=1")
s.press(ENTER)
t = s.finish()
runs(t, A, "@gentoo", "with changed arguments")
check("added=1" in t, "they are there", t)

with open("swap.img", "r+b") as f:  # as a hibernated system leaves it
    f.seek(4086)
    f.write(b"S1SUSPEND\0")
s = Start("echo woken")
check(s.wait("A system is hibernated"), "a hibernated system is seen", s.text)
s.wait(KEYS)
s.press(ENTER)
check(s.wait("Go on?"), "it asks first", s.text)
s.press("n")
s.wait(KEYS)
s.press("e")
s.wait("Esc: back")
s.press(" noresume")  # the test system cannot wake up
s.press(ENTER)
s.wait("Go on?")
s.press("y")
runs(s.finish(), A, "@gentoo", "and starts after a yes")
summary(f"; the menu was there after {menu_after:.1f} s, firmware included")
