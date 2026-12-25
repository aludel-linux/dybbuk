#!/bin/bash
# Makes the EFI file: image/build.sh LINUX-SOURCES WORKDIR INIT
#   LINUX-SOURCES  a clean tree (nothing is written there), INIT  the static program
# The result is WORKDIR/BOOT.EFI. A second run with another INIT only links again.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); src=$(cd "$1" && pwd); mkdir -p "$2"; W=$(cd "$2" && pwd); init=$(readlink -f "$3")
command -v bc > /dev/null && bc --version 2> /dev/null | grep -q "^bc" || { echo "GNU bc is missing" >&2; exit 2; }
export ARCH=x86_64 KBUILD_BUILD_USER=boot KBUILD_BUILD_HOST=boot
file -b "$init" | grep -q 'static' || { echo "$init is not a static program" >&2; exit 2; }
O=$W/linux; mkdir -p "$O"
cat > "$W/init.new" <<L
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
dir /proc 0755 0 0
dir /sys 0755 0 0
dir /run 0755 0 0
file /init $init 0755 0 0
L
cmp -s "$W/init.new" "$W/init.list" || cp "$W/init.new" "$W/init.list"
if [[ ! -f $O/.config || $here/kernel.config -nt $O/.config ]]; then
	make -C "$src" O="$O" -s tinyconfig
	{ cat "$here/kernel.config"; echo "CONFIG_INITRAMFS_SOURCE=\"$W/init.list\""; echo CONFIG_INITRAMFS_COMPRESSION_ZSTD=y; } > "$W/fragment"
	(cd "$O" && "$src/scripts/kconfig/merge_config.sh" -m -O "$O" .config "$W/fragment" > "$W/merge.log")
	make -C "$src" O="$O" -s olddefconfig
	# what was asked for and did not come
	missing=$(grep -E '^CONFIG_' "$W/fragment" | grep -v '=n$' | grep -vxFf "$O/.config" || true)
	[[ -z $missing ]] || { echo "not in the kernel: $missing" >&2; rm "$O/.config"; exit 1; }
fi
make -C "$src" O="$O" -s -j"${JOBS:-$(nproc)}" bzImage
cp "$O/arch/x86/boot/bzImage" "$W/BOOT.EFI"
echo "$W/BOOT.EFI: $(du -h --apparent-size "$W/BOOT.EFI" | cut -f1), $(file -b "$W/BOOT.EFI" | grep -o 'version [^ ]*')"
