#!/bin/bash
# image/grub-entry.sh in directories that only look like the real ones: tests/grub_entry.sh. Needs no root.
set -uo pipefail
script=$(cd "$(dirname "$0")/.." && pwd)/image/grub-entry.sh; W=$(mktemp -d); trap 'rm -r "$W"' EXIT; cd "$W" || exit 2
export DYBBUK_ESP=$W/esp DYBBUK_GRUB=$W/grub DYBBUK_UUID=F903-EA91 DYBBUK_SETTINGS=$W/settings; passed=0; failed=0
check() { if [[ $1 == 0 ]]; then passed=$((passed + 1)); else failed=$((failed + 1)); echo "FAIL $2"; fi; }
state() { (cd "$W" && find esp grub -printf '%p %y %s\n' | sort; find esp grub -type f -exec sha256sum {} + | sort); }
fresh() { rm -rf esp grub; mkdir -p esp/EFI/cachyos grub; echo g > esp/EFI/cachyos/grubx64.efi; echo 'source custom.cfg' > grub/grub.cfg; }
run() { "$script" "$@" > out 2>&1; }
{ printf MZ; head -c 512 /dev/zero; printf HdrS; head -c 90000 /dev/urandom; } > good.efi; echo GRUB_DEFAULT=0 > settings
others=("" $'menuentry "mine" { true }\n' $'menuentry "mine" { true }' $'\n\n' $'# żółć\nset x=1\n\n')
for other in none "${others[@]}"; do
	fresh; [[ $other == none ]] || printf %s "$other" > grub/custom.cfg
	before=$(state)
	run install good.efi; check $? "install: $(cat out)"; once=$(state)
	cmp -s good.efi esp/EFI/dybbuk/dybbuk.efi; check $? "the file is there"
	run install good.efi; check $? "install again"; [[ $(state) == "$once" ]]; check $? "a second time changes nothing ($other)"
	[[ $(grep -c "^menuentry 'DYBBUK" grub/custom.cfg) == 1 ]]; check $? "one entry"
	[[ $other == none || $(head -c ${#other} < grub/custom.cfg | wc -c) -ge 0 ]] && [[ $other == none || $(cat grub/custom.cfg) == "$other"* ]]; check $? "what was there stays in front"
	if command -v grub-script-check > /dev/null; then grub-script-check grub/custom.cfg; check $? "GRUB can read it"; fi
	run remove; check $? "remove: $(cat out)"; [[ $(state) == "$before" ]]; check $? "as before, to the byte ($other)"
	run remove; check $? "nothing to remove"; [[ $(state) == "$before" ]]; check $? "and nothing changes"
done
refuses() { local before; before=$(state); run "${@:2}"; [[ $? != 0 && $(state) == "$before" ]]; check $? "refuses without a change: $1"; }
fresh; echo nothing > grub/grub.cfg; refuses "GRUB does not read custom.cfg" install good.efi
fresh; echo text > bad.efi; refuses "another file" install bad.efi; refuses "no file" install missing.efi
fresh; rm -r esp/EFI; refuses "no EFI partition" install good.efi
fresh; mkdir -p esp/EFI/dybbuk; echo x > esp/EFI/dybbuk/other; refuses "a foreign directory" install good.efi
fresh; printf '# >>> dybbuk\nmenuentry x { true }\n' > grub/custom.cfg; refuses "damaged marks" install good.efi; refuses "damaged marks, remove" remove
fresh; DYBBUK_UUID=wrong refuses "no UUID" install good.efi
fresh; chmod a-w grub; refuses "no right to write" install good.efi; chmod u+w grub
fresh; echo "GRUB_DEFAULT='2>1'" > settings; run install good.efi; grep -q 'counts entries' out; check $? "warns when the default is a number"
fresh; echo secret > grub/custom.cfg; chmod 600 grub/custom.cfg; run install good.efi; run remove; [[ $(stat -c %a grub/custom.cfg) == 600 ]]; check $? "who may read custom.cfg stays"
fresh; mkdir -p esp/EFI/dybbuk; echo half > esp/EFI/dybbuk/dybbuk.efi.dybbuk-new; run install good.efi; check $? "after a copy that was cut"
fresh; before=$(state); mkdir -p esp/EFI/dybbuk; echo half > esp/EFI/dybbuk/dybbuk.efi.dybbuk-new; run remove; [[ $(state) == "$before" ]]; check $? "what was cut is removed too"
fresh; rm settings; run install good.efi; check $? "without /etc/default/grub"
echo "$passed passed, $failed failed"; exit $((failed > 0))
