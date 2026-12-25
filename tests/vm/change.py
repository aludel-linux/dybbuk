#!/usr/bin/env python3
"""What writes to a disk, on a real btrfs: tests/vm/change.py WORKDIR BOOT.EFI
Going back, copies and the shell; then the power goes while it goes back. Works on copies of the disks of make.sh."""
import os, shutil, subprocess, sys
from machine import *

work, efi = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
here = work + "-change"
SNAPSHOTS = f"""U=$(findmnt -no UUID /); echo "UUID=$U / btrfs subvol=@gentoo,noatime 0 0" > /etc/fstab
echo "UUID=$U /srv btrfs subvol=/@srv 0 0" >> /etc/fstab; mkdir -p /mnt /srv; mount -o subvolid=5 /dev/vda /mnt
btrfs subvolume create /mnt/@srv; echo served > /mnt/@srv/file; mkdir -p /mnt/.alm-snapshots/2 /home/me; echo mine > /home/me/file
btrfs subvolume snapshot -r /mnt/@gentoo /mnt/.alm-snapshots/2/root
printf 'time 1766000000\\nwhy a test\\npart root @gentoo\\nkernel {A}\\n' > /mnt/.alm-snapshots/2/info
sleep 1.1; btrfs subvolume create /.snapshots; mkdir /.snapshots/8; btrfs subvolume snapshot -r /mnt/@gentoo /.snapshots/8/snapshot
echo '<snapshot><description>by snapper</description></snapshot>' > /.snapshots/8/info.xml
btrfs subvolume set-default /mnt/@gentoo; echo changed > /changed; sync; echo ready"""
LOOK = """mkdir -p /mnt; mount -o subvolid=5 /dev/vda /mnt; cd /mnt; echo "now: $(cat /changed 2>&1)"
echo "kept: $(cat .alm-snapshots/3/root/changed 2>&1)"; cat .alm-snapshots/3/info; echo "inside: $(ls -d @gentoo/.snapshots/8/snapshot)"
btrfs subvolume get-default /mnt; btrfs subvolume list /mnt; echo "shell: $(cat /from-shell 2>&1)"; cat /etc/fstab"""


def going_back(s):
    """To the older snapshot, up to the question."""
    s.wait(KEYS)
    s.press(RIGHT + DOWN + DOWN)
    s.press("b")
    return s.wait("snapshot 3.")


def power_goes(delay):
    """The power goes so long after the yes. Whatever was done by then, the system has to be whole."""
    enter(f"{here}-power-{delay}", efi, here + "-start")
    s = Start()
    going_back(s)
    time.sleep(0.3)  # an answer counts only when the whole question has been drawn
    s.press_at_once("y")
    time.sleep(float(delay))
    s.machine.kill()
    s.machine.wait()
    sound = subprocess.run(["btrfs", "check", "--readonly", "disk.img"], capture_output=True, text=True)
    s = Start(LOOK)
    s.wait(KEYS)
    s.press(ENTER)
    t = s.finish()
    whole = f"guest: kernel {A}\n" in t and "subvol=/@gentoo\n" in t
    old, new = "now: changed" in t, "now: cat: /changed: No such file" in t
    kept = "kept: changed" in t
    print("old" if old else "new" if new else "NEITHER", "whole" if whole else "BROKEN", "sound" if sound.returncode == 0 else sound.stderr[-300:])
    inside = "inside: @gentoo/.snapshots/8/snapshot" in t
    good = whole and sound.returncode == 0 and inside and (old or (new and kept))
    if good:
        shutil.rmtree(os.getcwd())
    else:
        print(t[-1500:])
    sys.exit(not good)


if len(sys.argv) > 3:
    power_goes(sys.argv[3])

for name in (here, here + "-start"):
    shutil.rmtree(name, ignore_errors=True)
enter(here, efi, work)
s = Start(SNAPSHOTS)
s.wait(KEYS)
s.press(ENTER)
check("order: ready" in s.finish(), "two snapshots, one inside the system", s.text, needed=True)
shutil.copytree(here, here + "-start")
others = [subprocess.Popen([sys.executable, __file__, work, efi, d], stdout=subprocess.PIPE, text=True) for d in ("0", "0.02", "0.04", "0.06", "0.08", "0.10", "0.14", "0.25")]

before = sum_of("disk.img")
s = Start()
s.wait(KEYS)
s.press("b")
check(s.wait("This is for a snapshot"), "a system does not go back to itself", s.text)
s.press(RIGHT + DOWN)
check(s.wait("by snapper"), "both kinds of snapshots", s.text)
s.press(DOWN + "b")
check(s.wait("snapshot 3.") and s.wait("THE FILES"), "it asks, and warns", s.text)
s.press("n")
s.wait(KEYS)
s.press("s")  # the answer has to come after the question; keys pressed before it do not count
s.press("r")
check(s.wait("only to look at"), "a shell that only looks", s.text)
time.sleep(0.5)
s.press("echo pid $$; touch /x; echo at $(findmnt -no OPTIONS / | cut -c1-2)\r")
check(s.wait("pid 1") and s.wait("Read-only file system") and s.wait("at ro"), "it cannot write", s.text)
s.press("exit\r")
check(s.wait(KEYS), "and back in the menu", s.text)
s.press("p")
s.machine.wait(20)
check(sum_of("disk.img") == before, "nothing was written until now")

s = Start(LOOK)
s.wait(KEYS)
s.press("s")
check(s.wait("that can change everything?"), "it asks for a shell", s.text)
time.sleep(0.3)
s.press("y")
s.wait("leads back")
time.sleep(0.5)
s.press("printf '#!/bin/sh\\necho a script says $((40+2))\\n' > /run/x; chmod +x /run/x; env /run/x\r")
check(s.wait("a script says 42"), "programs in the shell can run scripts", s.text)
s.press("sleep 1000 & echo repaired > /from-shell; cat /srv/file; echo home of $(ls /home) at $(readlink /proc/self/fd/0)\r")
check(s.wait("served ") and s.wait("home of me at /dev/ttyS0"), "a shell that can write", s.text)
s.press("exit\r")  # not together: Linux drops what a serial line has not sent yet when its shell ends
check(s.wait(KEYS), "the menu comes although something still ran", s.text)
check(going_back(s), "again the question", s.text)
time.sleep(0.3)
began = time.time()
s.press_at_once("y")
check(s.wait("What it was before is snapshot 3."), f"it goes back, in {time.time() - began:.2f} s", s.text)
s.wait(KEYS)
s.press(ENTER)
t = s.finish()
runs(t, A, "@gentoo", "the system starts")
check("now: cat: /changed: No such file" in t, "as it was in the snapshot", t)
check("kept: changed" in t and "why before going back to 2\n" in t and "part root @gentoo\n" in t, "the present one is kept", t)
check("inside: @gentoo/.snapshots/8/snapshot" in t, "what was inside moved over", t)
check(re.search(r"ID \d+ gen.* path @gentoo\norder: ID", t), "the default subvolume went along", t)
check("shell: cat: /from-shell: No such file" in t, "what the shell wrote went away with it", t)

s = Start(LOOK)
s.wait(KEYS)
s.press(RIGHT + DOWN + "c")
check(s.wait("Make a new system @gentoo-from-"), "a copy is asked about", s.text)
s.press("y")
check(s.wait("The new system is @gentoo-from-"), "and made", s.text)
s.wait(KEYS)
s.press(DOWN)  # between the two others
s.press(ENTER)
t = s.finish()
check("guest: root subvol=/@gentoo-from-" in t and "subvol=/@gentoo-from-" in t[t.find("shell:"):], "it starts, and its fstab names it", t)

with open("swap.img", "r+b") as f:  # as a hibernated system leaves it
    f.seek(4086)
    f.write(b"S1SUSPEND\0")
before = sum_of("disk.img")
s = Start()
s.wait(KEYS)
s.press(RIGHT + DOWN + "b")
check(s.wait("nothing is written"), "not while a system is hibernated", s.text)
s.press("s")
check(s.wait("Only to look"), "only a shell to look", s.text)
s.press("y")
s.wait("leads back")
time.sleep(0.5)
s.press("ls /; exit\r")
s.wait(KEYS)
s.press("p")
s.machine.wait(20)
check(sum_of("disk.img") == before, "and it was not")
for other in others:
    said = other.communicate(timeout=90)[0]
    check(other.returncode == 0, "the power goes: " + said.split("\n")[0], said)
summary()
