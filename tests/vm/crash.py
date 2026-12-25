#!/usr/bin/env python3
"""The menu breaks three times: while it looks at the disks, by writing where it may not, and by taking all the memory. The
computer goes on, after two times without looking at the disks, and in the end starts a system: tests/vm/crash.py DIRECTORY EFI-FILE, which has tests/vm/crash.cpp in it."""
import sys
from machine import *

base, efi = map(os.path.abspath, sys.argv[1:3])
enter(base + "-crash", efi, base)
before = sum_of("disk.img")
s = Start()
check(s.wait("had ended by a mistake, and began anew", 40), "the first broke while it looked at the disks, and the menu is there", s.text, needed=True)
check(s.wait(KEYS) and "[@gentoo]" in s.flat, "it has looked at them again", s.text)  # the list is above the message
check(s.wait("so it did not look at the disks", 40) and s.wait(KEYS), "after a second mistake it is there without looking", s.text)
check("were not looked at" in s.flat and "No system was found" not in s.flat, "and says so", s.text)
seen = s.at
check(s.wait("so it did not look at the disks", 60) and s.wait(KEYS), "the same after it took all the memory", s.text)
check("[@gentoo]" not in s.flat[seen:], "and it has not looked", s.text)
check("panic" not in s.text, "Linux did not stop", s.text)
time.sleep(5)
check("ended by a mistake" not in s.flat[s.at:], "and now it stays", s.text)
check(s.machine.poll() is None, "the computer was not started anew", s.text)
s.press(ENTER + "bcsdk")  # nothing is there to do it with
check(not s.wait("Something went wrong", 1) and s.machine.poll() is None, "keys that need a system do nothing", s.text)
s.press("u")
check(s.wait("[@gentoo]") and s.wait(KEYS), "u looks at the disks", s.text)
check(sum_of("disk.img") == before, "nothing was written")
s.press(ENTER)
end = s.finish()
check("guest: kernel" in end, "a system starts after all that", end)
summary()
