#!/bin/bash
# Puts DYBBUK next to GRUB, as one more entry in GRUB's menu, or takes it away again:
#   sudo image/grub-entry.sh install BOOT.EFI
#   sudo image/grub-entry.sh remove
# It writes one file on the EFI partition and one marked piece in GRUB's custom.cfg. GRUB itself, its settings,
# its default entry and the order in the firmware stay as they are. Everything is looked at before anything is written.
set -euo pipefail
say() { echo "dybbuk: $*" >&2; }
fail() { say "$*"; say "nothing was changed"; exit 1; }
begin='# >>> dybbuk'; end='# <<< dybbuk'

action=${1:-}; [[ $action == install && $# == 2 || $action == remove && $# == 1 ]] || { sed -n '2,6s/^# \{0,1\}//p' "$0"; exit 2; }

# Where things are. The two variables are for the tests.
esp=${DYBBUK_ESP:-}; grub=${DYBBUK_GRUB:-}
if [[ -z $esp ]]; then
	for place in /efi /boot/efi /boot; do
		ls "$place" > /dev/null 2>&1 || true # systemd may mount it only now
		[[ $(findmnt -no FSTYPE -M "$place" | tail -1) == vfat && -d $place/EFI ]] && { esp=$place; break; }
	done
fi
if [[ -z $grub ]]; then for place in /boot/grub /boot/grub2; do [[ -f $place/grub.cfg ]] && { grub=$place; break; }; done; fi
[[ -n $esp && -d $esp/EFI ]] || fail "the EFI partition is not mounted at /efi, /boot/efi or /boot"
[[ -n $grub && -r $grub/grub.cfg ]] || fail "GRUB's grub.cfg cannot be read (are you root?)"
[[ -w $esp && -w $grub ]] || fail "no right to write to $esp and $grub"
custom=$grub/custom.cfg; target=$esp/EFI/dybbuk/dybbuk.efi

# What custom.cfg is without our piece, to the byte.
without_ours() {
	[[ -f $custom ]] || return 0
	python3 - "$custom" "$begin" "$end" <<-'P'
	import sys
	data, begin, end = open(sys.argv[1], "rb").read(), sys.argv[2].encode(), sys.argv[3].encode()
	at = data.find(begin)
	if at >= 0:
	    stop = data.index(end, at) + len(end) + 1
	    before = data[:at]
	    if data[at:stop].startswith(begin + b", the line before had no end"):
	        before = before[:-1]
	    data = before + data[stop:]
	sys.stdout.buffer.write(data)
	P
}
# Whole or not at all, also when the power goes away.
put() { # FILE [WHAT-IT-HAS-TO-BE], from the input
	cat > "$1.dybbuk-new"; if [[ -f $1 ]]; then chmod --reference="$1" "$1.dybbuk-new"; fi
	if [[ $# == 2 ]] && ! cmp -s "$1.dybbuk-new" "$2"; then rm "$1.dybbuk-new"; fail "the copy at $1 is not the same as $2"; fi
	sync "$1.dybbuk-new"; mv "$1.dybbuk-new" "$1"; sync "$(dirname "$1")"
}
count() { [[ -f $custom ]] && grep -cF -- "$1" "$custom" || true; }
[[ $(count "$begin") == "$(count "$end")" && $(count "$begin") -le 1 ]] || fail "our marks in $custom are damaged; look at it yourself"

work=$(mktemp -d); trap 'rm -r "$work"' EXIT
without_ours > "$work/rest"

if [[ $action == remove ]]; then
	if [[ -f $custom ]] && ! cmp -s "$work/rest" "$custom"; then
		if [[ -s $work/rest || $(count "$begin, and this file") == 0 ]]; then put "$custom" < "$work/rest"; else rm "$custom"; fi
	fi
	rm -f "$target" "$target.dybbuk-new" "$custom.dybbuk-new" # the last two when the power went while it was copied
	if [[ -d ${target%/*} ]]; then rmdir "${target%/*}" 2> /dev/null || say "there is something else in ${target%/*}, it stays"; fi
	say "removed; GRUB is as it was before"; exit
fi

file=$2
[[ -f $file && $(head -c 2 "$file") == MZ && $(tail -c +515 "$file" | head -c 4) == HdrS ]] || fail "$file is not the EFI file of DYBBUK"
grep -qF custom.cfg "$grub/grub.cfg" || fail "GRUB does not read $custom: its grub.cfg has no line for it (grub-mkconfig puts it in)"
if od -An -tu1 -j4 -N1 /sys/firmware/efi/efivars/SecureBoot-* 2> /dev/null | grep -q 1; then fail "Secure Boot is on, and the file is not signed"; fi
uuid=${DYBBUK_UUID:-$(findmnt -no UUID -M "$esp" | tail -1)}; [[ $uuid =~ ^[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}$ ]] || fail "the UUID of $esp is not known"
need=$(($(stat -c %s "$file") / 1024 + 1024)); free=$(df -Pk "$esp" | awk 'NR == 2 { print $4 }')
((free > need)) || fail "$esp has $free KiB free, $need are needed"
rm -f "$target.dybbuk-new"
if [[ -e ${target%/*} && ! -f $target ]] && [[ -n $(ls -A "${target%/*}") ]]; then fail "${target%/*} is there already, and it is not ours"; fi

mkdir -p "${target%/*}"; put "$target" "$file" < "$file"
mark=$begin
if [[ ! -f $custom || $(count "$begin, and this file") == 1 ]]; then mark="$begin, and this file is ours too"; fi
if [[ -s $work/rest && -n $(tail -c 1 "$work/rest") ]]; then mark="$begin, the line before had no end"; echo >> "$work/rest"; fi
cat >> "$work/rest" <<E
$mark
menuentry 'DYBBUK (boot menu for btrfs)' --id dybbuk {
	insmod part_gpt
	insmod part_msdos
	insmod fat
	insmod chain
	insmod search_fs_uuid
	search --no-floppy --fs-uuid --set=root $uuid
	chainloader /EFI/dybbuk/dybbuk.efi
}
$end
E
put "$custom" < "$work/rest"
say "ready: choose \"DYBBUK\" in GRUB's menu. The usual entry stays the default."
default=$(sed -n 's/^GRUB_DEFAULT=//p' "${DYBBUK_SETTINGS:-/etc/default/grub}" 2> /dev/null | tail -1 | tr -d "\"'" || true)
if [[ $default =~ [1-9] && $default =~ ^[0-9\>]+$ ]]; then say "note: GRUB_DEFAULT=$default counts entries, and there is one more now. Look whether the right one is chosen."; fi
