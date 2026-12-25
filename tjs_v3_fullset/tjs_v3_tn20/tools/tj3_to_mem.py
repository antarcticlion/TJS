#!/usr/bin/env python3
"""
tj3_to_mem.py — Convert a TJS V3-ISA binary (.tj3) to Verilog $readmemh files
  - code.hex : 1 byte per line (padded to --code-bytes, default 16384)
  - data.hex : 24-bit hex word per line (padded to --data-words, default 4096)
Validates TJV3 magic, ISA v3.0 header, bounds, and payload CRC-32.
"""
import argparse, os, struct, zlib

def main():
    ap = argparse.ArgumentParser(description="Convert .tj3 binary to code.hex / data.hex for Tang Nano 20K")
    ap.add_argument("input_tj3", help="Input .tj3 binary")
    ap.add_argument("--code-out", default="code.hex", help="Output code hex path")
    ap.add_argument("--data-out", default="data.hex", help="Output data hex path")
    ap.add_argument("--code-bytes", type=int, default=16384, help="Code BSRAM size in bytes")
    ap.add_argument("--data-words", type=int, default=4096, help="Data BSRAM size in 24-bit words")
    args = ap.parse_args()

    blob = open(args.input_tj3, "rb").read()
    if len(blob) < 64:
        raise SystemExit(f"Error: {args.input_tj3} too small ({len(blob)} bytes)")

    magic, maj, mn, hsz, flags, entry, coff, csz, doff, dwords, crc = struct.unpack_from("<4sBBHIIIIIII", blob, 0)
    if magic != b"TJV3" or maj != 3 or mn != 0 or hsz != 64:
        raise SystemExit(f"Error: invalid TJV3 header (magic={magic!r}, v{maj}.{mn}, hsz={hsz})")
    if entry != 0:
        raise SystemExit(f"Error: non-zero entry_off={entry} not supported by flat boot ROM")
    if csz > args.code_bytes:
        raise SystemExit(f"Error: code_size ({csz}B) exceeds CODE_BYTES ({args.code_bytes}B)")
    if dwords > args.data_words:
        raise SystemExit(f"Error: data_words ({dwords}W) exceeds DATA_WORDS ({args.data_words}W)")

    calc_crc = zlib.crc32(blob[64:]) & 0xFFFFFFFF
    if crc != 0 and calc_crc != crc:
        raise SystemExit(f"Error: CRC-32 mismatch (header=0x{crc:08X}, calc=0x{calc_crc:08X})")

    code = blob[coff : coff + csz]
    data_raw = blob[doff : doff + dwords * 4]
    words = [struct.unpack_from("<I", data_raw, i * 4)[0] & 0xFFFFFF for i in range(dwords)]

    with open(args.code_out, "w", encoding="utf-8") as fc:
        for b in code:
            fc.write(f"{b:02X}\n")
        for _ in range(args.code_bytes - len(code)):
            fc.write("00\n")

    with open(args.data_out, "w", encoding="utf-8") as fd:
        for w in words:
            fd.write(f"{w:06X}\n")
        for _ in range(args.data_words - len(words)):
            fd.write("000000\n")

    prog_name = blob[0x24:0x40].split(b"\x00", 1)[0].decode("ascii", errors="replace")
    print(f"[tj3_to_mem] '{prog_name}': code={csz}/{args.code_bytes}B -> {args.code_out}, "
          f"data={dwords}/{args.data_words}W -> {args.data_out} (CRC32=0x{calc_crc:08X} OK)")

if __name__ == "__main__":
    main()
