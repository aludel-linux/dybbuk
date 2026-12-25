#!/usr/bin/env python3
"""Going back when the snapshots are in a subvolume of their own, mounted at /.snapshots: tests/vm/place.py WORKDIR BOOT.EFI
With ALM, the program alembique, it is also asked whether it sees what the menu has kept."""
import os, shutil, subprocess, sys
from machine import *

work, efi = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
here = work + "-place"
alm = os.environ.get("ALM")
MOUNTS = "mkdir -p /mnt /.snapshots; mount -o subvolid=5 /dev/vda /mnt; mount -o subvol=@snapshots /dev/vda /.snapshots"
PREPARE = f"""mkdir -p /mnt; mount -o subvolid=5 /dev/vda /mnt; btrfs subvolume create /mnt/@snapshots; U=$(findmnt -no UUID /)
echo "UUID=$U / btrfs subvol=/@gentoo 0 0" > /etc/fstab; echo "UUID=$U /.snapshots btrfs subvol=/@snapshots 0 0" >> /etc/fstab; {MOUNTS}
rmdir /mnt/.alm-snapshots; mkdir -p /.snapshots/.alm-snapshots/2; btrfs subvolume snapshot -r /mnt/@gentoo /.snapshots/.alm-snapshots/2/root
printf 'time 1766000000\\nwhy a test\\npart root @gentoo\\nkernel {A}\\n' > /.snapshots/.alm-snapshots/2/info
echo changed > /changed; sync; echo ready"""
LOOK = MOUNTS + """; cd /.snapshots/.alm-snapshots; echo "now: $(cat /changed 2>&1)"; echo "kept: $(cat 3/root/changed 2>&1)"; cat 3/info
echo "at the top: $(ls -d /mnt/.alm-snapshots 2>&1)"
if [ -b /dev/vdd ]; then mkdir -p /tools; mount -o ro /dev/vdd /tools; /tools/ld.so --library-path /tools /tools/alm snapshots; fi"""


def back(s):
    s.wait(KEYS)
    s.press(RIGHT + DOWN + "b")
    asked = s.wait("snapshot 3.")
    time.sleep(0.3)  # an answer counts only when the whole question has been drawn
    s.press_at_once("y")
    return asked


def power_goes(delay):
    enter(f"{here}-power-{delay}", efi, here + "-start")
    s = Start()
    back(s)
    time.sleep(float(delay))
    s.machine.kill()
    s.machine.wait()
    sound = subprocess.run(["btrfs", "check", "--readonly", "disk.img"], capture_output=True, text=True).returncode == 0
    s = Start(LOOK)
    s.wait(KEYS)
    s.press(ENTER)
    t = s.finish()
    whole = f"guest: kernel {A}\n" in t and "subvol=/@gentoo\n" in t
    old, new = "now: changed" in t, "now: cat: /changed: No such file" in t and "kept: changed" in t
    print(f"after {delay} s", "old" if old else "new" if new else "NEITHER", "whole" if whole else "BROKEN", "sound" if sound else "DAMAGED")
    if whole and sound and (old or new):
        shutil.rmtree(os.getcwd())
        sys.exit(0)
    sys.exit(t[-1500:])


if len(sys.argv) > 3:
    power_goes(sys.argv[3])

for name in (here, here + "-start"):
    shutil.rmtree(name, ignore_errors=True)
enter(here, efi, work)
s = Start(PREPARE)
s.wait(KEYS)
s.press(ENTER)
check("order: ready" in s.finish(), "a snapshot in @snapshots", s.text, needed=True)
shutil.copytree(here, here + "-start")
others = [subprocess.Popen([sys.executable, __file__, work, efi, d], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True) for d in ("0.02", "0.25")]
disks = ()
if alm:
    os.mkdir("tools")
    shutil.copy(alm, "tools/alm")
    for line in subprocess.run(["ldd", alm], capture_output=True, text=True, check=True).stdout.splitlines():
        words = [word for word in line.split() if word.startswith("/")]
        if words:
            shutil.copy(words[0] if "ld-linux" not in line else words[-1], "tools/ld.so" if "ld-linux" in line else "tools/")
    subprocess.run(["truncate", "-s", "300M", "tools.img"], check=True)
    subprocess.run(["mkfs.btrfs", "-q", "-L", "TOOLS", "--rootdir", "tools", "tools.img"], check=True)
    disks = ("tools.img",)

s = Start(LOOK, more_disks=disks)
s.wait(KEYS)
check(back(s), "it asks", s.text)
check(s.wait("What it was before is snapshot 3."), "it goes back", s.text)
s.wait(KEYS)
s.press(ENTER)
t = s.finish()
runs(t, A, "@gentoo", "the system starts")
check("now: cat: /changed: No such file" in t, "as it was in the snapshot", t)
check("kept: changed" in t and "why before going back to 2\n" in t and "part root @gentoo\n" in t, "the present one is kept in @snapshots", t)
check("at the top: ls: cannot access" in t, "and nothing at the top", t)
if alm:
    check("before going back to 2" in t[t.find("at the top:"):], "alembique sees it", t)
    print(t[t.find("at the top:"):][:900])
for other in others:
    said = other.communicate(timeout=90)[0]
    check(other.returncode == 0, "the power goes " + said.split("\n")[0], said)
summary()
