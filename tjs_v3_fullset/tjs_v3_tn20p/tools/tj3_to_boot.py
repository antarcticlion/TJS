#!/usr/bin/env python3
"""tj3_to_boot.py PROG.tj3 OUT.hex [BOOT_AW] - turn a .tj3 file into the contents of the boot ROM (2^BOOT_AW bytes, default 14)"""
import struct, sys, zlib
if len(sys.argv) < 3: sys.exit(__doc__)
f = open(sys.argv[1], "rb").read(); size = 1 << int(sys.argv[3] if len(sys.argv) > 3 else 14)
if f[:4] != b"TJV3" or len(f) < 64: sys.exit("%s: not a .tj3 file" % sys.argv[1])
if len(f) > size: sys.exit("%s: %d bytes, the boot ROM has %d" % (sys.argv[1], len(f), size))
crc = struct.unpack_from("<I", f, 32)[0]
if crc and zlib.crc32(f[64:]) != crc: sys.exit("%s: wrong CRC-32" % sys.argv[1])
open(sys.argv[2], "w").write("".join("%02X\n" % b for b in f.ljust(size, b"\0")))
