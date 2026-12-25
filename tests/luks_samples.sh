#!/bin/bash
# Encrypted files made by the real cryptsetup, with the keys that have to come out: tests/luks_samples.sh DIRECTORY
# Needs no root. Made once, and only when they are not there yet.
set -euo pipefail
mkdir -p "$1"; cd "$1"; [[ -f done ]] && exit
command -v cryptsetup > /dev/null || { echo "no cryptsetup here: LUKS is not compared with it"; exit; }
printf 'correct horse' > first; printf 'another ż' > second
sample() { # NAME OPTIONS...
	local name=$1 time=(--iter-time 100); shift; [[ $* == *force-iterations* ]] && time=()
	truncate -s 0 "$name.luks"; truncate -s 32M "$name.luks"
	cryptsetup luksFormat -q --key-file first "${time[@]}" "$@" "$name.luks"
	cryptsetup luksDump -q --dump-volume-key --volume-key-file "$name.key" --key-file first "$name.luks" > /dev/null
}
sample argon2id --type luks2 --pbkdf-memory 65536 --sector-size 4096 &
sample argon2i --type luks2 --pbkdf argon2i --pbkdf-memory 32768 --pbkdf-parallel 1 --sector-size 512 &
sample pbkdf2 --type luks2 --pbkdf pbkdf2 --hash sha512 --key-size 256 &
sample first256 --type luks1 --hash sha256 &
sample first1 --type luks1 --hash sha1 --key-size 256 &
sample full --type luks2 --pbkdf-memory 1048576 --pbkdf-force-iterations 4 --pbkdf-parallel 4 &
sample serpent --type luks2 --cipher serpent-xts-plain64 --pbkdf pbkdf2 &
for job in $(jobs -p); do wait "$job"; done
# A second password in another slot, and a first copy of the header that is damaged.
cryptsetup luksAddKey -q --key-file first --pbkdf-memory 65536 --iter-time 100 argon2id.luks second
cp argon2id.luks damaged.luks; cp argon2id.key damaged.key; printf x | dd of=damaged.luks bs=1 seek=5000 conv=notrunc status=none
touch done
