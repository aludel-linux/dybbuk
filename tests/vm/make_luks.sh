#!/bin/bash
# Makes encrypted disks for the test machine: tests/vm/make_luks.sh SYSTEM DYBBUK WORKDIR
# Needs no root, but an Arch Linux: the systems get its kernel, with an initramfs that its real mkinitcpio made.
#   disk.img   LUKS2, argon2id with 1 GiB as cryptsetup likes it, "correct horse": @sd (systemd opens it) @hook (a script does) and @dracut
#   other.img  LUKS1, "battery staple": @third
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); from=$(cd "$1" && pwd); program=$(readlink -f "$2"); mkdir -p "$3"; cd "$3"
kernel=/boot/vmlinuz-linux-cachyos
release=$(grep -lx linux-cachyos /usr/lib/modules/*/pkgbase | head -1 | cut -d/ -f5)
initramfs() { # NAME HOOKS COMPRESSION: made once for each kernel
	[[ -f $1-$release.img ]] && return
	printf 'MODULES=(virtio_pci virtio_blk btrfs dm_crypt)\nHOOKS=(%s)\nCOMPRESSION=%s\n' "$2" "$3" > "$1.conf"
	mkinitcpio -k "$release" -c "$1.conf" -g "$PWD/new-$1.img" > "$1.log" 2>&1 || true
	# mount.nfs may be read by root only, and nothing here needs it
	if grep -E 'ERROR|annot|denied' "$1.log" | grep -v mount.nfs; then return 1; fi
	mv "new-$1.img" "$1-$release.img"
}
# dracut without systemd; DRACUT is the root of a Gentoo that has it. Without one, this system is left out.
dracut() {
	[[ -f dracut-$release.img || ! -d ${DRACUT:-} ]] && return
	local drivers="virtio_pci virtio_blk btrfs dm_crypt"; mkdir -p empty tmp
	dracutbasedir=$DRACUT/usr/lib/dracut bash "$DRACUT/usr/bin/dracut" --force --kver "$release" --no-hostonly --no-early-microcode --conf /dev/null \
		--confdir "$PWD/empty" --tmpdir "$PWD/tmp" -m "base kernel-modules udev-rules rootfs-block dm crypt btrfs" \
		--drivers "$drivers" --add-drivers "$drivers" --zstd "$PWD/dracut-$release.img" > dracut.log 2>&1
}
initramfs systemd "base systemd keyboard block sd-encrypt filesystems" zstd & one=$!
initramfs encrypt-lz4 "base udev keyboard block encrypt filesystems" lz4 & two=$!  # lz4 tells its end in another way
dracut
wait $one; wait $two
if [[ -e fs ]]; then mv fs "fs.old.$$"; rm -r "fs.old.$$"; fi
printf 'correct horse' > first; printf 'battery staple' > second
rm -f ./*.luks ./*.key ./*.plain
header() { # NAME PASSWORD OPTIONS...
	truncate -s 1520M "$1.luks"; cryptsetup luksFormat -q --key-file "$2" "${@:3}" "$1.luks"
	cryptsetup luksDump -q --dump-volume-key --volume-key-file "$1.key" --key-file "$2" "$1.luks" > /dev/null
}
header disk first --type luks2 --pbkdf-memory 1048576 --pbkdf-force-iterations 4 --pbkdf-parallel 4 --sector-size 4096 & one=$!
header other second --type luks1 --iter-time 200 & two=$!
wait $one; wait $two
A=$(cryptsetup luksUUID disk.luks); B=$(cryptsetup luksUUID other.luks); echo "A=$A B=$B" > uuids
system() { # DISK SUBVOLUME NAME INITRAMFS ARGUMENTS
	local root=fs/$1/$2; mkdir -p "fs/$1"
	cp -a --reflink=auto "$from" "$root"; rm -r "$root"/usr/lib/modules/* "$root"/boot/*
	mkdir -p "$root/usr/lib/modules/$release" "$root/etc/kernel"; echo x > "$root/usr/lib/modules/$release/modules.dep"
	cp "$kernel" "$root/boot/"; cp "$4-$release.img" "$root/boot/initramfs-linux-cachyos.img"
	install -m 755 "$here/guest.sh" "$root/usr/bin/guest"; install -m 755 "$program" "$root/usr/bin/dybbuk"
	printf 'NAME=%s\nPRETTY_NAME="%s Linux"\n' "$3" "$3" > "$root/etc/os-release"; echo test > "$root/etc/hostname"; : > "$root/etc/fstab"
	echo "$5 rootflags=subvol=@wrong rw init=/usr/bin/guest console=ttyS0 panic=-1 quiet" > "$root/etc/kernel/cmdline"
}
system disk @sd Systemd systemd "rd.luks.name=$A=root root=/dev/mapper/root"
system disk @hook Hook encrypt-lz4 "cryptdevice=UUID=$A:cryptroot root=/dev/mapper/cryptroot"
if [[ -f dracut-$release.img ]]; then system disk @dracut Dracut dracut "rd.luks.uuid=$A root=/dev/mapper/luks-$A"; else mkdir -p fs/disk/@dracut; fi
system other @third Third systemd "rd.luks.uuid=$B root=/dev/mapper/luks-$B"
image() { # NAME OFFSET SECTOR-SIZE SUBVOLUMES...
	truncate -s 1500M "$1.plain"; unshare -r mkfs.btrfs -q -L "$1" --rootdir "fs/$1" "${@:4}" "$1.plain"
	"$here/crypt.py" "$1.plain" "$1.luks" "$1.key" "$2" "$3"; mv "$1.luks" "$1.img"; rm "$1.plain"
}
offset() { cryptsetup luksDump "$1.luks" | awk '/offset: .*bytes/ { print $2; exit } /Payload offset/ { print $3 * 512; exit }'; }
image disk "$(offset disk)" 4096 --subvol rw:@sd --subvol rw:@hook --subvol rw:@dracut & one=$!
image other "$(offset other)" 512 --subvol rw:@third & two=$!
wait $one; wait $two
truncate -s 0 swap.img; truncate -s 64M swap.img; mkswap -q swap.img
cp /usr/share/edk2/x64/OVMF_VARS.4m.fd variables.fd
