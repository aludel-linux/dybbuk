#!/usr/bin/env python3
"""Encrypted disks: tests/vm/luks.py WORKDIR BOOT.EFI, with the disks of tests/vm/make_luks.sh

The password is typed once, in the menu. Then the real initramfs of Arch Linux has to open the disk without a word."""
import os, shutil, subprocess, sys
from machine import *

work, efi = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
shutil.rmtree(work + "-run", ignore_errors=True)
enter(work + "-run", efi, work, ("disk.img", "other.img", "swap.img", "variables.fd"))
first_uuid = open(work + "/uuids").read().split()[0][2:]
KERNEL = os.path.basename([n for n in os.listdir(work) if n.startswith("systemd-") and n.endswith(".img")][0])[8:-4]
ONE, TWO, ASKS = "correct horse", "battery staple", "Password for the encrypted disk"
# Where a password must not be found once the system runs. The pattern does not find itself.
LEAKS = """echo "leaks: $(grep -rl -e 'correct hors[e]' -e 'battery stapl[e]' /etc /var /tmp /run /root /proc/cmdline /sys/firmware/efi/efivars 2>/dev/null | tr '\\n' ' ')"
dmesg | grep -c -e 'correct hors[e]' -e 'battery stapl[e]'; ls -la /etc/cryptsetup-keys.d /crypto_keyfile.bin 2>&1 | head -3; dybbuk list; """


def start(orders="", disks=("other.img",)):
    return Start(LEAKS + orders, disks, 3000)


def is_clean(text, what):
    check("order: leaks: \n" in text and "order: 0\n" in text, what + ": the password is nowhere in the running system", text)


def asked_again(text):
    return "passphrase" in text.lower() or "password is required" in text or "Please enter" in text


before = sum_of("disk.img"), sum_of("other.img")
s = start()
check(s.wait(ASKS + "s"), "it asks for the password, as nothing else is there", s.text, needed=True)
s.press("wrong horse" + ENTER)
check(s.wait("This password opens nothing", 40), "a wrong one", s.text)
s.press(ONE)
check(ONE not in s.text, "it is not shown", s.text)
s.press(ENTER)
check(s.wait("Hook Linux", 40) and s.wait("Systemd Linux") and s.wait(KEYS), "the systems of that disk", s.text, needed=True)
check("Third Linux" not in s.text and "1 encrypted disk is locked" in s.text, "the other disk stays locked", s.text)
s.press("o" + TWO + ENTER)
check(s.wait("Third Linux", 40) and s.wait(KEYS), "the second password opens the second disk", s.text)
s.press("p")
s.machine.wait(20)
check((sum_of("disk.img"), sum_of("other.img")) == before, "nothing on the disks was changed")

s = start()
s.wait(ASKS)
s.press(ONE + ENTER)
s.wait("Systemd Linux", 40), s.wait(KEYS)
s.press("\x1b[F" + ENTER)  # the last of the list
t = s.finish()
runs(t, KERNEL, "@sd", "systemd opens the disk")
check(not asked_again(t), "and does not ask again", t)
is_clean(t, "systemd")
check("order: @sd" in t and f"/dev/mapper/root" not in t.split("guest: arguments")[-1].split("\n")[0], "the menu's own command knows the opened disk", t)

has_dracut = os.path.exists(f"{work}/dracut-{KERNEL}.img")
if has_dracut:
    s = start()
    s.wait(ASKS)
    s.press(ONE + ENTER)
    check(s.wait("Dracut Linux", 40) and s.wait(KEYS), "dracut without systemd", s.text)
    s.press(ENTER)
    t = s.finish()
    runs(t, KERNEL, "@dracut", "it opens the disk")
    check(not asked_again(t), "and does not ask again", t)
    is_clean(t, "dracut")
else:
    print("no dracut here: not tried")

s = start("dybbuk default @hook; dybbuk wait 1")
s.wait(ASKS)
s.press(ONE + ENTER)
s.wait("Hook Linux", 40), s.wait(KEYS)
s.press((DOWN if has_dracut else "") + ENTER)
t = s.finish()
runs(t, KERNEL, "@hook", "the script of mkinitcpio opens the disk")
check(not asked_again(t), "and does not ask again", t)
is_clean(t, "encrypt")

s = start()
check(s.wait(ASKS), "what starts by itself is on a locked disk: it asks", s.text)
s.press(ONE + ENTER)
check(s.wait("Starts in", 40), "then it counts", s.text)
t = s.finish()
runs(t, KERNEL, "@hook", "and starts by itself")

s = start()
s.wait(ASKS)
s.press(TWO + ENTER)
check(s.wait("Third Linux", 40) and s.wait(KEYS), "LUKS1, and no second question though something else is the default", s.text)
s.press(ENTER)
t = s.finish()
runs(t, KERNEL, "@third", "a disk without a name of its own")
check(not asked_again(t), "and does not ask again", t)

with open("swap.img", "r+b") as f:
    f.seek(4086)
    f.write(b"S1SUSPEND\0")
before = sum_of("disk.img")
s = start()
s.wait(ASKS)
s.press(ONE + ENTER)
s.wait("Hook Linux", 40), s.wait(KEYS)
s.press("p")
s.machine.wait(20)
check(sum_of("disk.img") == before, "with a hibernated system nothing is written, encrypted or not")

for name in ("disk.img", "other.img", "swap.img", "variables.fd"):
    data = open(name, "rb").read()
    check(ONE.encode() not in data and TWO.encode() not in data, f"no password in {name}")
summary()
