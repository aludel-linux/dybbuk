#!/usr/bin/env python3
"""Encrypts a disk image without root: tests/vm/crypt.py PLAIN HEADER KEY OFFSET SECTOR-SIZE

HEADER is a file that `cryptsetup luksFormat` made, large enough; the data goes behind its OFFSET, as dm-crypt
would write it (aes-xts-plain64). Holes stay holes: nobody has written there, so nobody reads it."""
import os, sys
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

plain, header, key, offset, size = sys.argv[1], sys.argv[2], open(sys.argv[3], "rb").read(), int(sys.argv[4]), int(sys.argv[5])
cipher = algorithms.AES(key)
with open(plain, "rb") as source, open(header, "r+b") as target:
    end, at = os.fstat(source.fileno()).st_size, 0
    while at < end:
        try:
            at = os.lseek(source.fileno(), at, os.SEEK_DATA) // 4096 * 4096
        except OSError:
            break  # only a hole is left
        stop = min(end, -(-os.lseek(source.fileno(), at, os.SEEK_HOLE) // 4096) * 4096)
        while at < stop:
            data = os.pread(source.fileno(), min(1 << 20, stop - at), at)
            parts = []
            for i in range(0, len(data), size):
                number = (at + i) // 512  # in 512 bytes, whatever the sectors are
                parts.append(Cipher(cipher, modes.XTS(number.to_bytes(16, "little"))).encryptor().update(data[i:i + size]))
            os.pwrite(target.fileno(), b"".join(parts), offset + at)
            at += len(data)
