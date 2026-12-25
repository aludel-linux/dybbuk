#!/usr/bin/env python3
"""DYBBUK started by GRUB: tests/vm/grub.py WORKDIR BOOT.EFI, with the disks of tests/vm/make.sh

A real GRUB starts first, as on a computer that has it, and the entry is made by image/grub-entry.sh itself."""
import os, shutil, subprocess, sys
from machine import *

here = os.path.dirname(os.path.abspath(__file__))
work, efi = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
shutil.rmtree(work + "-grub", ignore_errors=True)
enter(work + "-grub", efi, work)
os.makedirs("esp/grub")
with open("embedded.cfg", "w") as f:
    f.write("insmod part_msdos\ninsmod fat\nsearch --no-floppy --file --set=root /grub/grub.cfg\nset prefix_dir=($root)/grub\nconfigfile ($root)/grub/grub.cfg\n")
subprocess.run(["grub-mkstandalone", "-O", "x86_64-efi", "-o", "esp/EFI/BOOT/BOOTX64.EFI", "boot/grub/grub.cfg=embedded.cfg"], check=True)
with open("esp/grub/grub.cfg", "w") as f:  # the way custom.cfg is read is the one of grub-mkconfig
    f.write("serial --unit=0 --speed=115200\nterminal_input serial console\nterminal_output serial\nset timeout=20\nset default=0\n"
            "menuentry 'Usual entry' {\n\techo usual entry starts\n\tsleep 2\n\thalt\n}\n"
            + subprocess.run(["sh", "/etc/grub.d/41_custom"], capture_output=True, text=True, check=True).stdout)
# QEMU's disk made of a directory always has this number
settings = dict(os.environ, DYBBUK_ESP=os.path.abspath("esp"), DYBBUK_GRUB=os.path.abspath("esp/grub"), DYBBUK_UUID="FABE-1AFD")
subprocess.run([here + "/../../image/grub-entry.sh", "install", efi], env=settings, check=True)
MENU, FILE = "DYBBUK (boot menu for btrfs)", "esp/EFI/dybbuk/dybbuk.efi"
NEXT = "\x0e"  # Control-N: the arrow comes in pieces over the serial line, and GRUB takes the first one for Escape


def choose(**how):
    s = Start(**how)
    check(s.wait(MENU, 40), "GRUB shows the new entry", s.text, needed=True)
    for _ in range(3):  # a key that comes over the serial line while GRUB still draws can be lost
        s.press(NEXT)
        if s.wait("*" + MENU, 4):
            break
    check("*" + MENU in s.text, "and it can be chosen", s.text, needed=True)
    s.press(ENTER)
    return s


s = Start()
check(s.wait("usual entry starts", 60), "GRUB's usual entry is still the default", s.text)
s.machine.kill()

s = choose()
check(s.wait(KEYS, 40), "GRUB starts DYBBUK", s.text, needed=True)
s.press(ENTER)
t = s.finish()
runs(t, A, "@gentoo", "and DYBBUK the system")
check("grub" not in t.lower().split("guest: arguments")[-1].split("\n")[0], "with nothing of GRUB in its arguments", t)

s = choose(may_restart=True)
s.wait(KEYS, 40)
s.press("r")
check(s.wait(MENU, 40), "a restart in DYBBUK leads back to GRUB", s.text)
s.machine.kill()

# image/grub-entry.sh never leaves a file that is cut, but a bad disk could
for what, spoil in (("cut in the middle", lambda: os.truncate(FILE, os.path.getsize(FILE) // 2)), ("not there", lambda: os.remove(FILE))):
    spoil()
    s = choose()
    check(s.wait("error", 30), f"a file that is {what}: GRUB says so", s.text)
    s.press(ENTER)
    check(s.wait("*Usual entry", 20), "and shows its menu again", s.text)
    s.press(ENTER)
    check(s.wait("usual entry starts", 20), "where the usual entry still starts", s.text)
    s.machine.kill()
summary()
