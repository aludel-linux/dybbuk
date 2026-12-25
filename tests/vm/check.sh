#!/bin/bash
# The whole way in a virtual machine: tests/vm/check.sh LINUX-SOURCES SYSTEM DYBBUK WORKDIR [TEST...]
# The encrypted systems need an Arch Linux; DRACUT, the root of a system with dracut, adds one more. With ALM, the
# program alembique, it is asked whether it sees what the menu has kept.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); W=$4; tests=("${@:5}"); [[ ${#tests[@]} -gt 0 ]] || tests=(run change place many monitor grub luks crash)
"$here/make.sh" "$2" "$3" "$W/vm" & disks=$!
"$here/make_luks.sh" "$2" "$3" "$W/vmluks" & encrypted=$!
# The same, with a menu that breaks.
src=$here/../../src; g++ -std=c++23 -O2 -static -D_GLIBCXX_ASSERTIONS -I"$src" "$here/crash.cpp" $(ls "$src"/*.cpp | grep -v main.cpp) -o "$W/crash-init"
"$here/../../image/build.sh" "$1" "$W/img" "$W/crash-init"; cp "$W/img/BOOT.EFI" "$W/CRASH.EFI"
"$here/../../image/build.sh" "$1" "$W/img" "$3"
wait $disks; wait $encrypted
declare -A on=([run]=vm [change]=vm [place]=vm [many]=vm [monitor]=vm [grub]=vm [luks]=vmluks [crash]=vm) running
for t in "${tests[@]}"; do # each one works on copies of its own
	"$here/$t.py" "$W/${on[$t]}" "$W/$([[ $t == crash ]] && echo CRASH || echo img/BOOT).EFI" $([[ $t == monitor ]] && echo "$W/menu.png") > "$W/$t.txt" 2>&1 & running[$t]=$!
done
bad=0
for t in "${tests[@]}"; do
	wait "${running[$t]}" || bad=1
	grep -v '^ *pass:' "$W/$t.txt" | sed "s/^/$t: /" || true
done
exit $bad
