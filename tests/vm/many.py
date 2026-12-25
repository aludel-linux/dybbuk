#!/usr/bin/env python3
"""A thousand snapshots and more, and names and files as nobody sane makes them: tests/vm/many.py WORKDIR BOOT.EFI"""
import concurrent.futures, os, select, shutil, subprocess, sys
from machine import *

work, efi = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
here = work + "-many"
ORDINARY = r"""mkdir -p /mnt; mount -o subvolid=5 /dev/vda /mnt; cd /mnt; U=$(findmnt -no UUID /); K=6.18.69-gentoo
echo "UUID=$U / btrfs subvol=/@gentoo 0 0" > /etc/fstab
A=/mnt/.alm-snapshots; mkdir -p $A; btrfs subvolume create /.snapshots > /dev/null
for i in {1..700}; do mkdir $A/$i; btrfs subvolume snapshot -r /mnt/@gentoo $A/$i/root > /dev/null || echo lost $i
printf 'time %d\nwhy before change %d\npart root @gentoo\nkernel %s\n' $((1700000000 + i * 3600)) $i $K > $A/$i/info; done
for i in {1..300}; do mkdir /.snapshots/$i; btrfs subvolume snapshot -r /mnt/@gentoo /.snapshots/$i/snapshot > /dev/null || echo lost $i
echo "<snapshot><description>pacman &amp; co, no $i</description></snapshot>" > /.snapshots/$i/info.xml; done
"""
ODD = r"""S() { btrfs subvolume snapshot $3 /mnt/@gentoo "$1" > /dev/null || echo "lost ${2:-$1}"; }
mkdir /mnt/odd; cd /mnt/odd; L=$(printf 'n%.0s' {1..250})
for n in 'with space' 'comma,name' 'quo"te' $'new\nline' $'esc\e[2J\e[1;1Hhere' $'c1\xc2\x9b2J\xc2\x9b1;1Hhere' $'bad\xff\xfe\xc3' 日本語日本語日本語 😀😀😀 'back\slash' '$(reboot)' '%s%n' 'a=b' 'x]' $'e\xcc\x81\xcc\x81' "$L"; do S "./$n" "$n" -r; done
mkdir /mnt/deep; cd /mnt/deep; for i in {1..70}; do btrfs subvolume create n > /dev/null; cd n; [ $i = 40 -o $i = 70 ] && S ./sys$i sys$i -r; done
mkdir /mnt/long; cd /mnt/long; for i in {1..17}; do mkdir $L; cd ./$L; done; S ./far far -r; cd /mnt
S /mnt/@gone gone; echo lonely > /mnt/@gone/etc/hostname; btrfs subvolume snapshot -r /mnt/@gone /mnt/odd/of-gone > /dev/null; btrfs subvolume delete /mnt/@gone > /dev/null
last=/mnt/@gentoo; mkdir /mnt/chain; for i in {1..90}; do btrfs subvolume snapshot -r $last /mnt/chain/$i > /dev/null; last=/mnt/chain/$i; done
for i in {2..88}; do echo /mnt/chain/$i; done | xargs btrfs subvolume delete > /dev/null
N() { mkdir $A/$1; S $A/$1/root $1; printf 'time %d\nwhy odd %d\npart root @gentoo\n' $((1800000000 + $1)) $1 > $A/$1/info; }
for i in {1001..1022}; do N $i; done
head -c 2000000 /dev/zero | tr '\0' x > $A/1001/info; : > $A/1002/info; rm $A/1003/info; head -c 5000 /dev/urandom > $A/1004/info
rm $A/1005/info; ln -s /etc/hostname $A/1005/info; printf 'time 99999999999999999999999\nwhy much time\n' > $A/1006/info; printf 'time -5\nwhy little time\n' > $A/1007/info
printf 'time 1800001008\nwhy \xc2\x9b2J\xc2\x9b1;1Hbad\e[2J\x7f\x01\n' > $A/1008/info
printf 'time 1800001009\nwhy %s\n' 日本語のとても長い説明日本語のとても長い説明日本語のとても長い説明日本語のとても長い説明 > $A/1009/info
printf 'time 1800001010\nwhy %s\n' $(head -c 100000 /dev/zero | tr '\0' y) > $A/1010/info
printf 'time 1800001011\nwhy odd 1011\npart root ../../@second\n' > $A/1011/info; printf 'time 1800001012\nwhy odd 1012\npart root @second\n' > $A/1012/info
printf 'time 1800001013\nwhy odd 1013\npart root @gentoo\npart root @gentoo\n' > $A/1013/info
rm $A/1014/root/etc/os-release; awk 'BEGIN { exit }'; mkdir $A/1014/root/etc/os-release
rm -r $A/1015/root/boot; ln -s boot $A/1015/root/boot; rm -r $A/1016/root/boot/*; rm -r $A/1017/root/etc; : > $A/1018/root/boot/vmlinuz-$K
rm $A/1019/info; mkdir $A/1019/info; head -c 2000000 /dev/zero | tr '\0' z > $A/1020/root/etc/os-release
for i in {1..2000}; do : > $A/1021/root/boot/vmlinuz-9.$i; done; rm $A/1022/root/usr/bin/bash; mkdir -p $A/abc $A/00000; : > $A/5000
"""
PREPARE = ORDINARY + ODD + "cd /; sync; btrfs subvolume list /mnt | wc -l; echo ready"


LOOK = """mkdir -p /run/m; mount -o subvolid=5 /dev/vda /run/m; cd /run/m; echo "now: $(cat /mark)"
for k in 1023 5001; do echo "kept $k: $(cat .alm-snapshots/$k/root/mark 2>&1)"; done; echo "names: $(ls -d .alm-snapshots/*/root | wc -l)"; dybbuk list > /run/list 2>&1; echo "list $?"; grep -c . /run/list"""
MARK = "echo present > /mark; sync; "
# Path in the words of bash, and whether the memory of the firmware can hold it.
STARTS = [("'odd/with space'", 1), ("'odd/comma,name'", 1), ("""'odd/quo"te'""", 1), ("$'odd/new\\nline'", 0), ("$'odd/c1\\xc2\\x9b2J\\xc2\\x9b1;1Hhere'", 1),
          ("$'odd/bad\\xff\\xfe\\xc3'", 1), ("'odd/日本語日本語日本語'", 1), ("'odd/$(reboot)'", 1), ("'odd/back\\slash'", 1), ("odd/$(printf 'n%.0s' {1..250})", 1),
          ("deep/$(printf 'n/%.0s' {1..40})sys40", 1), (".alm-snapshots/700/root", 1), ("@gentoo/.snapshots/300/snapshot", 1)]


def settle(s, quiet=0.12):
    """Until nothing more is drawn."""
    while select.select([s.machine.stdout], [], [], quiet)[0]:
        s.read()
    return s.screen.rows()


def snapshots_seen(rows):
    return [row.strip(" │") for row in rows if re.search(r"^ *│ [ *] ?[├└] ", row)]


def walk():
    """Every page of the list; then what a line break in a name does."""
    s = Start()
    check(s.wait(KEYS, 30), f"the menu is there after {time.time() - s.began:.1f} s", s.text, needed=True)
    rows = settle(s, 0.5)
    number = int(re.search(r"(\d+) snapshots", "\n".join(rows)).group(1))
    check(number > 1030, f"{number} snapshots")
    s.press_at_once(RIGHT)
    rows, seen, bad, began = settle(s, 0.4), [], [], time.time()
    for _ in range(number):
        bad += s.screen.broken()
        seen += [row for row in snapshots_seen(rows) if row not in seen]
        before = rows
        s.press_at_once("\x1b[6~")
        rows = settle(s)
        if rows == before:
            break
    check(not bad, "the frame holds on every page", "\n".join(map(str, bad[:5])))
    dates = [row[2:18] for row in seen]
    check(dates == sorted(dates, reverse=True), "the newest is first, by the time that is shown", "\n".join(seen[:40]))
    check(len(seen) >= number - 12, f"each has its line: {len(seen)}, in {time.time() - began:.0f} s", "\n".join(seen))  # equal lines count once
    check(any("pacman & co, no 7" in row for row in seen) and any("odd/new?line" in row for row in seen), "their descriptions")
    s.press_at_once("\x1b[H")
    top = settle(s, 0.4)
    check(re.search(r"─ 1-\d+ of \d+ ─", top[0]), "Home", top[0])
    at = next(i for i, row in enumerate(seen) if "odd/new?line" in row)
    s.press_at_once(DOWN * (at + 1))  # hundreds of keys at once
    settle(s, 0.6)
    s.press("d")
    check(s.wait("cannot be written there"), "a name with a line break cannot be remembered, and it says so", "\n".join(s.screen.rows()))
    s.press("b")
    check(s.wait("Go back to") and "odd/new?line" in " ".join(settle(s)), "but it can be gone back to", "\n".join(s.screen.rows()))
    s.press("y")
    check(s.wait("What it was before is snapshot"), "and it is", s.text)
    s.wait(KEYS, 30)
    s.press(ENTER)
    runs(s.finish(), A, "@gentoo", "the system starts")


def back(delay=""):
    """To the oldest of them all. With a delay the power goes so long after the yes."""
    s = Start(MARK)
    s.wait(KEYS, 30)
    s.press(ENTER)
    s.finish()
    s = Start(LOOK)
    s.wait(KEYS, 30)
    s.press(RIGHT + "\x1b[F" + UP + UP)
    settle(s, 0.4)
    s.press("b")
    check(s.wait("before change 1?") and s.wait("becomes snapshot 5001."), "to the oldest; the next number is free", s.text)
    time.sleep(0.4)
    began = time.time()
    s.press_at_once("y")
    if delay:
        time.sleep(float(delay))
        s.machine.kill()
        s.machine.wait()
        s = Start(LOOK)
    else:
        check(s.wait("What it was before is snapshot 5001."), f"back in {time.time() - began:.2f} s", s.text)
    s.wait(KEYS, 30)
    s.press(ENTER)
    t = s.finish()
    runs(t, A, "@gentoo", "the system starts")
    old, new = "now: present" in t, "now: \n" in t and "kept 5001: present" in t
    check(new or (delay and old), "as it was, or as it is" if delay else "as it was, and the present one is kept", t)
    check("list 0" in t, "the command lists them all", t)
    sound = subprocess.run(["btrfs", "check", "--readonly", "disk.img"], capture_output=True, text=True)
    check(sound.returncode == 0, "btrfs finds no error", sound.stderr)


def full():
    """No room is left on the disk."""
    s = Start(MARK + "for z in 1000000 100000 4096 100; do i=0; while head -c $z /dev/urandom > /fill-$z-$i; do i=$((i + 1)); done; done 2> /dev/null; sync; df / | tail -1; echo filled")
    s.wait(KEYS, 30)
    s.press(ENTER)
    check("filled" in s.finish(), "the disk is full", s.text)
    s = Start(LOOK)
    s.wait(KEYS, 30)
    s.press(RIGHT + "\x1b[F" + UP + UP)
    settle(s, 0.4)
    s.press("b")
    s.wait("becomes snapshot 5001.")
    time.sleep(0.4)
    s.press("y")
    s.wait(KEYS, 40)
    said = " ".join(s.screen.rows())
    good = "What it was before is snapshot 5001." in s.flat
    check(good or "Everything is as it was." in s.flat or "Nothing was changed" in s.flat, "it goes back, or says that nothing changed", said)
    s.press(ENTER)
    t = s.finish()
    runs(t, A, "@gentoo", "the system starts from a full disk")
    check(("now: \n" in t and "kept 5001: present" in t) if good else "now: present" in t, "went back" if good else "nothing changed", t)


def copies():
    """A hundred systems beside each other, and one more."""
    s = Start("mkdir -p /mnt; mount -o subvolid=5 /dev/vda /mnt; cd /mnt; btrfs subvolume snapshot @gentoo @gentoo-from-1 > /dev/null; for i in {2..99}; do btrfs subvolume snapshot @gentoo @gentoo-from-1-$i > /dev/null; done; sync; echo made")
    s.wait(KEYS, 30)
    s.press(ENTER)
    check("made" in s.finish(), "ninety-nine copies", s.text)
    s = Start("cat /etc/fstab")
    check(s.wait("of 102 ─", 30), "all are systems of their own", s.text)
    s.wait(KEYS)
    s.press(RIGHT + "\x1b[F")
    s.press(UP * 101)
    settle(s, 0.4)
    s.press("c")
    check(s.wait("Make a new system @gentoo-from-1-100 out of"), "the next name", "\n".join(s.screen.rows()))
    time.sleep(0.4)
    s.press("y")
    check(s.wait("The new system is @gentoo-from-1-100."), "one more", s.text)
    s.wait(KEYS, 30)
    s.press(DOWN * 3)
    s.press(ENTER)
    t = s.finish()
    check("guest: root subvol=/@gentoo-from-1-100\n" in t, "it starts", t)


def little():
    s = Start(memory=300)
    check(s.wait(KEYS, 30), "300 MB of memory are enough for the list", s.text)
    s.press(RIGHT + "\x1b[F" + UP + UP)
    s.press(ENTER)
    t = s.finish()
    check("subvol=/.alm-snapshots/1/root\n" in t, "and to start the oldest", t)


def start(number):
    path, fits = STARTS[int(number)]
    s = Start(f"dybbuk once {path}; echo once $?; dybbuk default {path}; echo default $?")
    s.wait(KEYS, 30)
    s.press(ENTER)
    t = s.finish()
    if not fits:
        check("once 1\n" in t and "default 1\n" in t and "cannot be written there" in t, f"{path} is refused", t)
        return
    check("once 0\n" in t and "default 0\n" in t, f"{path} is remembered", t)
    t = Start().finish()  # nobody presses a key
    line = re.search(r"guest: root subvol=/(.*)", t)
    literal = subprocess.run(["bash", "-c", f"printf %s {path}"], capture_output=True).stdout
    shown = line.group(1).encode() if line else b""
    check(line and (shown == literal or re.sub(rb"\\x..", b"", shown) == bytes(c for c in literal if c < 0x80)), f"{path} starts by itself, once", t)
    s = Start(LOOK)
    s.wait("Starts in", 30)  # it is the chosen one now, as the default
    s.press("c")
    asked = s.wait("Make a new system", 5)
    time.sleep(0.4)
    s.press("y")
    made = s.wait("The new system is", 10)
    refused = "The copy failed" in s.flat and "File name too long" in s.flat
    check(asked and (made or (len(literal) > 200 and refused)), f"{path} {'is copied' if made else 'is refused as a copy'}", "\n".join(s.screen.rows()))


PARTS = ["walk", "back", "full", "copies", "little", "back 0.02", "back 0.06", "back 0.12"] + [f"start {i}" for i in range(len(STARTS))]

if len(sys.argv) > 3:
    enter(here + "-" + "-".join(sys.argv[3:]), efi, here)
    globals()[sys.argv[3]](*sys.argv[4:])
    if not failed:
        shutil.rmtree(os.getcwd())
    summary()

shutil.rmtree(here, ignore_errors=True)
enter(here, efi, work)
s = Start(PREPARE)
s.wait(KEYS)
s.press(ENTER)
check("order: ready" in s.finish(), f"more than a thousand snapshots, in {time.time() - s.began:.0f} s", s.text, needed=True)


def run_part(name):
    return subprocess.run([sys.executable, __file__, work, efi, *name.split()], capture_output=True, text=True, timeout=300)


with concurrent.futures.ThreadPoolExecutor(12) as pool:
    for name, done in zip(PARTS, pool.map(run_part, PARTS)):
        check(done.returncode == 0, f"{name}\n    " + "\n    ".join(done.stdout.strip().split("\n")), done.stderr)
summary()
