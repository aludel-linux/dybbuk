#!/bin/bash
# Makes the disks of the test machine: tests/vm/make.sh SYSTEM DYBBUK WORKDIR
#   SYSTEM  a directory with a small Linux and two kernels in its /boot. It is only read
# One btrfs file system with two systems on it, @gentoo and @second, each with one kernel of its own.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); from=$(cd "$1" && pwd); program=$(readlink -f "$2"); mkdir -p "$3"; cd "$3"
first=6.18.69-gentoo; second=6.18.69-gentoo-second
if [[ -e fs ]]; then mv fs "fs.old.$$"; rm -r "fs.old.$$"; fi
mkdir -p fs/.alm-snapshots
system() { # SUBVOLUME NAME KERNEL-TO-KEEP KERNEL-TO-LEAVE-OUT
	local root=fs/$1
	cp -a --reflink=auto "$from" "$root"
	rm -r "$root/usr/lib/modules/$4"; rm "$root"/boot/*"-$4" "$root/boot/initramfs-$4.img"
	if [[ -d ../kernels ]]; then cp "../kernels/vmlinuz-$3" "../kernels/config-$3" "$root/boot/"; fi # tests/vm/kernels.sh
	install -m 755 "$here/guest.sh" "$root/usr/bin/guest"; install -m 755 "$program" "$root/usr/bin/dybbuk"
	ln -sfn kmod "$root/usr/bin/modprobe"
	printf 'NAME=%s\nPRETTY_NAME="%s Linux"\n' "$2" "$2" > "$root/etc/os-release"; echo test > "$root/etc/hostname"
	: > "$root/etc/fstab"; mkdir -p "$root/etc/kernel"
	echo "root=/dev/wrong rootflags=subvol=@wrong init=/usr/bin/guest console=ttyS0 panic=-1 quiet" > "$root/etc/kernel/cmdline"
}
system @gentoo Gentoo "$first" "$second"
system @second Aludel "$second" "$first"
rm -f disk.img; truncate -s 1500M disk.img; unshare -r mkfs.btrfs -q -L TEST --rootdir fs --subvol rw:@gentoo --subvol rw:@second disk.img
truncate -s 0 swap.img; truncate -s 64M swap.img; mkswap -q swap.img
cp /usr/share/edk2/x64/OVMF_VARS.4m.fd variables.fd
