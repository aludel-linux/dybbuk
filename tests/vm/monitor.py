#!/usr/bin/env python3
"""The same menu on a monitor with an ordinary keyboard: tests/vm/monitor.py WORKDIR BOOT.EFI PICTURE.png
Works on copies of the disks that tests/vm/make.sh made."""
import os, shutil, socket, subprocess, sys, time

work, efi, picture = (os.path.abspath(a) for a in sys.argv[1:4])
here = work + "-monitor"
shutil.rmtree(here, ignore_errors=True)
os.makedirs(here + "/esp/EFI/BOOT")
shutil.copy(efi, here + "/esp/EFI/BOOT/BOOTX64.EFI")
subprocess.run(["cp", "--reflink=auto", work + "/disk.img", here + "/disk.img"], check=True)
shutil.copy("/usr/share/edk2/x64/OVMF_VARS.4m.fd", here + "/variables.fd")
os.chdir(here)
machine = subprocess.Popen(
    ["qemu-system-x86_64", "-enable-kvm", "-cpu", "host", "-smp", "2", "-m", "1200", "-no-reboot", "-display", "none", "-vga", "none", "-device", "VGA,edid=on,xres=1920,yres=1080,vgamem_mb=32",
     "-serial", "file:serial", "-monitor", "unix:monitor,server,nowait", "-net", "none",
     "-drive", "if=pflash,format=raw,readonly=on,file=/usr/share/edk2/x64/OVMF_CODE.4m.fd", "-drive", "if=pflash,format=raw,file=variables.fd",
     "-drive", "file=disk.img,format=raw,if=virtio,cache=unsafe", "-drive", "file=fat:esp,format=raw,if=virtio,readonly=on"])


def tell(command, pause=0.5):
    with socket.socket(socket.AF_UNIX) as s:
        s.connect("monitor")
        time.sleep(0.1)
        s.sendall(command.encode() + b"\n")
        time.sleep(pause)
        s.recv(65536)


def serial(text, most):
    for _ in range(most * 5):
        if text in open("serial", errors="replace").read():
            return True
        time.sleep(0.2)
    return False


time.sleep(0.5)
right = serial("switch off", 20)
for key in ("right", "down"):
    tell("sendkey " + key)
tell(f"screendump {picture} -f png")
for key in ("left", "down", "ret"):
    tell("sendkey " + key)
right = serial("guest: kernel 6.18.69-gentoo-second", 20) and right
machine.kill()
print("pass: monitor and keyboard" if right else "FAIL: monitor and keyboard")
sys.exit(not right)
