#!/bin/bash
# The two kernels of the test machine again, with what a jump into them needs: tests/vm/kernels.sh LINUX-SOURCES SYSTEM WORKDIR
# KEXEC_FILE brings KEXEC_CORE, without which a kernel does not take over the firmware from the one before.
# The drivers are built in, because the initramfs in SYSTEM has modules of the old build.
set -euo pipefail
src=$(cd "$1" && pwd); from=$(cd "$2" && pwd); mkdir -p "$3/kernels"; W=$(cd "$3/kernels" && pwd)
one() {
	local release=$1 O=$W/build-$1; mkdir -p "$O"
	cp "$from/boot/config-$release" "$O/.config"
	"$src/scripts/config" --file "$O/.config" -e KEXEC_FILE -e EFIVAR_FS -e VIRTIO_BLK -e BTRFS_FS -d MODULE_SIG_FORCE
	make -C "$src" O="$O" ARCH=x86_64 -s olddefconfig
	make -C "$src" O="$O" ARCH=x86_64 -s -j "${JOBS:-6}" bzImage
	cp "$O/arch/x86/boot/bzImage" "$W/vmlinuz-$release"; cp "$O/.config" "$W/config-$release"
	echo "$release: $(file -b "$W/vmlinuz-$release" | grep -o 'version [^ ]*')"
}
one 6.18.69-gentoo & a=$!; one 6.18.69-gentoo-second & b=$!
wait $a; wait $b
