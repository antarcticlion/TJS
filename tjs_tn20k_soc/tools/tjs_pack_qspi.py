#!/usr/bin/env python3
"""
tjs_pack_qspi.py — Tang Nano 20K 8MB QSPI NOR Flash Image Packer & Verifier

Layout on Tang Nano 20K 64Mbit (8 MB) QSPI NOR Flash:
  0x000000 .. 0x0FFFFF (1 MB) : Gowin GW2AR-18 Bitstream (optional --bitstream)
  0x100000 .. 0x7FFFFF (7 MB) : TJS User Partition (BootROM reads XIP 0x3010_0000)
                                Starts with 256-byte "TJS0" header + .code payload!

Usage:
  # 1. Flash TJS user image directly at QSPI offset 0x100000 (keeps existing bitstream):
  openFPGALoader -b tangnano20k --external-flash -o 0x100000 firmware/tjsbeatos_tn20k_kernel/tjsbeatos_tn20k.tjs

  # 2. Or combine FPGA bitstream (.bin) + .tjs into a single factory image:
  python3 tools/tjs_pack_qspi.py --tjs firmware/tjsbeatos_tn20k_kernel/tjsbeatos_tn20k.tjs \
      --bitstream impl/pnr/project.bin -o tn20k_full_qspi.bin --verify
"""
import argparse, struct, sys, zlib

USER_OFFSET = 0x100000  # 1 MB boundary (XIP 0x3010_0000)

def validate_tjs(blob):
    if len(blob) < 256 or blob[:4] != b"TJS0":
        raise ValueError("Invalid .tjs image: missing 256-byte 'TJS0' header")
    if blob[6:8] != bytes([0, 7]):
        raise ValueError(f".tjs is for ISA v{blob[6]}.{blob[7]}, but v0.7 is required; rebuild it")
    entry_off, code_off, code_size = struct.unpack_from("<III", blob, 0x0C)
    hdr_crc_exp, pay_crc_exp = struct.unpack_from("<II", blob, 0x50)
    core1_pc = struct.unpack_from("<I", blob, 0x70)[0]

    hdr_tmp = bytearray(blob[:256])
    hdr_tmp[0x50:0x54] = b"\x00\x00\x00\x00"
    hdr_crc_got = zlib.crc32(hdr_tmp) & 0xFFFFFFFF
    pay_crc_got = zlib.crc32(blob[256:]) & 0xFFFFFFFF
    if hdr_crc_exp != 0 and hdr_crc_got != hdr_crc_exp:
        raise ValueError(f"Header CRC-32 mismatch: got 0x{hdr_crc_got:08X}, exp 0x{hdr_crc_exp:08X}")
    if pay_crc_exp != 0 and pay_crc_got != pay_crc_exp:
        raise ValueError(f"Payload CRC-32 mismatch: got 0x{pay_crc_got:08X}, exp 0x{pay_crc_exp:08X}")
    if core1_pc != 0:
        raise ValueError(f".tjs starts a second core at 0x{core1_pc:08X}, but this SoC has one; rebuild it")
    return entry_off, code_off, code_size

def main():
    ap = argparse.ArgumentParser(description="Pack Tang Nano 20K QSPI NOR Flash image")
    ap.add_argument("--tjs",       required=True, help="Input .tjs bootable image (256B TJS0 header)")
    ap.add_argument("--bitstream", help="Optional FPGA bitstream binary at offset 0x000000 (<= 1MB)")
    ap.add_argument("-o", "--out", required=True, help="Output QSPI flash binary")
    ap.add_argument("--verify",    action="store_true", help="Verify CRC-32 and BootROM layout after packing")
    args = ap.parse_args()

    tjs_blob = open(args.tjs, "rb").read()
    entry_off, code_off, code_size = validate_tjs(tjs_blob)

    if args.bitstream:
        bit_blob = open(args.bitstream, "rb").read()
        if len(bit_blob) > USER_OFFSET:
            sys.exit(f"Error: bitstream ({len(bit_blob)}B) exceeds 1 MB boundary (0x{USER_OFFSET:X})")
        img = bytearray(b"\xFF" * (USER_OFFSET + len(tjs_blob)))
        img[0:len(bit_blob)] = bit_blob
        img[USER_OFFSET:USER_OFFSET + len(tjs_blob)] = tjs_blob
        base_desc = f"Full QSPI (bitstream {len(bit_blob)}B @ 0x0 + TJS {len(tjs_blob)}B @ 0x100000)"
    else:
        img = bytearray(tjs_blob)
        base_desc = f"User Partition Only ({len(tjs_blob)}B for flash offset 0x100000)"

    with open(args.out, "wb") as f:
        f.write(img)

    if args.verify:
        chk = open(args.out, "rb").read()
        off = USER_OFFSET if args.bitstream else 0
        validate_tjs(chk[off:])

    print(f"Packed {args.out}: {len(img):,} bytes | {base_desc}")
    print(f"  TJS0 verified: code={code_size}B @ +0x{code_off:X}, entry=0x{0x20000000+entry_off:08X}")

if __name__ == "__main__":
    main()
