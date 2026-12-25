"""The test machine: starts it, reads its serial line, presses keys. It works in the current directory."""
import atexit, codecs, hashlib, os, re, select, subprocess, sys, time, unicodedata

passed = failed = 0
UP, DOWN, RIGHT, ENTER = "\x1b[A", "\x1b[B", "\x1b[C", "\r"
A, B = "6.18.69-gentoo", "6.18.69-gentoo-second"


def check(right, what, seen="", needed=False):
    global passed, failed
    passed, failed = passed + bool(right), failed + (not right)
    print(("pass: " if right else "FAIL: ") + what + ("" if right else "\n" + seen[-1800:]), flush=True)
    if needed and not right:
        sys.exit("the rest depends on that")


class Screen:
    """What a terminal shows after all that was written to it: 80 columns, 24 lines, wide characters take two."""
    def __init__(self, columns=80, lines=24):
        self.columns, self.lines, self.x, self.y = columns, lines, 0, 0
        self.cells = [[" "] * columns for _ in range(lines)]

    def take(self, text):
        text = text.replace("\x9b", "\x1b[")  # one character that means the same
        for sequence, letter in re.findall(r"\x1b\[([0-9;?=]*[A-Za-z])|(.)", text, re.DOTALL):
            if sequence.endswith("H"):
                line, column = (sequence[:-1].split(";") + ["1"])[:2] if sequence != "H" else ("1", "1")
                self.y, self.x = min(int(line), self.lines) - 1, min(int(column), self.columns) - 1
            elif sequence == "2J":
                self.cells = [[" "] * self.columns for _ in range(self.lines)]
            elif letter and not unicodedata.category(letter).startswith(("C", "M")):
                wide = 2 if unicodedata.east_asian_width(letter) in "WF" else 1
                for cell in (letter, "")[:wide]:
                    if self.x >= self.columns:
                        self.y, self.x = min(self.y + 1, self.lines - 1), 0
                    self.cells[self.y][self.x] = cell
                    self.x += 1

    def rows(self):
        return ["".join(line).rstrip() for line in self.cells]

    def broken(self):
        """Lines where the frame is not where it has to be."""
        rows = [line for line in self.cells if any(cell not in (" ", "") for cell in line)]
        edges = {(line.index("│") if "│" in line else line.index("├") if "├" in line else 0,
                  max(i for i, cell in enumerate(line) if cell != " ")) for line in rows if line}
        return ["".join(line) for line in rows if not re.match(r"^ *[┌│├└].*[┐│┤┘] *$", "".join(line))] or (len(edges) > 2 and rows and ["the edges are at " + str(edges)]) or []


class Start:
    def __init__(self, orders="", more_disks=(), memory=1200, may_restart=False):
        with open("orders.img", "wb") as f:
            orders = orders.encode()
            f.write(orders.ljust((len(orders) // 4096 + 1) * 4096, b"\0"))
        disk = lambda name: ["-drive", f"file={name},format=raw,if=virtio,cache=unsafe"]
        self.began, self.text, self.flat, self.at = time.time(), "", "", 0
        self.screen = Screen()
        self.decoder, self.rest = codecs.getincrementaldecoder("utf-8")("replace"), ""
        self.machine = subprocess.Popen(
            ["qemu-system-x86_64", "-enable-kvm", "-cpu", "host", "-smp", "2", "-m", str(memory), *([] if may_restart else ["-no-reboot"]), "-display", "none",
             "-serial", "stdio", "-monitor", "none", "-net", "none",
             "-drive", "if=pflash,format=raw,readonly=on,file=/usr/share/edk2/x64/OVMF_CODE.4m.fd",
             "-drive", "if=pflash,format=raw,file=variables.fd",
             *disk("disk.img"), *disk("swap.img"), *disk("orders.img"),
             *[word for name in more_disks for word in disk(name)],
             "-drive", "file=fat:esp,format=raw,if=virtio,readonly=on"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        atexit.register(self.machine.kill)  # none is left behind when a test gives up

    def wait(self, wanted, most=20):
        """Until the text has come since the last wait. False when it does not. How it is wrapped does not matter."""
        end = time.time() + most
        while wanted not in self.flat[self.at:]:
            if time.time() > end or not self.read():
                return False
        self.at = self.flat.index(wanted, self.at) + len(wanted)
        return True

    def read(self):
        if select.select([self.machine.stdout], [], [], 0.5)[0]:
            data = os.read(self.machine.stdout.fileno(), 65536)
            new = self.rest + self.decoder.decode(data)
            cut = re.search(r"\x1b[^A-Za-z]*$", new)  # the rest of this sequence is still to come
            new, self.rest = (new[:cut.start()], cut.group()) if cut else (new, "")
            self.screen.take(new)
            new = re.sub(r"\x1b\[[0-9;]*H", "\n", new)
            self.text += re.sub(r"\x1b\[[0-9;?=]*[A-Za-z]", "", new).replace("\r", "")
            self.flat = re.sub(r"[│\s]+", " ", self.text)
            return bool(data)
        return self.machine.poll() is None

    def press_at_once(self, keys):
        self.machine.stdin.write(keys.encode())
        self.machine.stdin.flush()

    def press(self, keys):
        self.press_at_once(keys)
        time.sleep(0.3)

    def finish(self):
        """What the system said, to its end."""
        self.wait("guest: end")
        try:
            self.machine.wait(15)
        except subprocess.TimeoutExpired:
            self.machine.kill()
        while self.read() and self.machine.poll() is None:
            pass
        return self.text[self.text.find("guest: kernel"):] if "guest: kernel" in self.text else self.text


def sum_of(name):
    return hashlib.file_digest(open(name, "rb"), "sha256").hexdigest()


def runs(text, kernel, subvolume, what):
    check(f"guest: kernel {kernel}\n" in text and f"subvol=/{subvolume}\n" in text, what, text)


def enter(directory, efi, disks_of=None, disks=("disk.img", "swap.img", "variables.fd")):
    """Works in this directory from now on, with this EFI file, and perhaps with copies of the disks of another one."""
    os.makedirs(directory + "/esp/EFI/BOOT", exist_ok=True)
    subprocess.run(["cp", efi, directory + "/esp/EFI/BOOT/BOOTX64.EFI"], check=True)
    if disks_of:
        for name in disks:
            subprocess.run(["cp", "--reflink=auto", f"{disks_of}/{name}", f"{directory}/{name}"], check=True)
    os.chdir(directory)


def summary(more=""):
    print(f"{passed} passed, {failed} failed{more}")
    sys.exit(failed > 0)


KEYS = "switch off"
