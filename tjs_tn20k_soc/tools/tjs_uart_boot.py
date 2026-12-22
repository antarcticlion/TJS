#!/usr/bin/env python3
"""
tjs_uart_boot.py — Host PC Uploader for Tang Nano 20K TJS BootROM (UART0 / BL616)

Protocol (115200 8N1):
  Host -> Tang Nano 20K:
    [0..1]   'T', 'J'             (2-byte sync)
    [2..5]   load_addr (uint32 LE)
    [6..9]   byte_len  (uint32 LE)
    [10..13] entry_pc  (uint32 LE)
    [14..17] core1_pc  (uint32 LE, 0 = single-core, non-zero = auto-release Core 1)
    [18..]   payload   (byte_len bytes)

Usage:
  python3 tools/tjs_uart_boot.py --port /dev/ttyUSB1 --file program.tjs
  python3 tools/tjs_uart_boot.py --port /dev/ttyUSB1 --raw code.bin --addr 0x20000000 --core1 0x10000800
"""
import argparse, struct, sys, time

def parse_tjs_image(blob):
    if len(blob) < 256 or blob[:4] != b"TJS0":
        raise ValueError("Not a valid .tjs file (missing 'TJS0' 256B header)")
    if blob[6:8] != bytes([0, 6]):
        raise ValueError(f".tjs is for ISA v{blob[6]}.{blob[7]}, but v0.6 is required; rebuild it")
    entry_off, code_off, code_size = struct.unpack_from("<III", blob, 0x0C)
    core1_off = struct.unpack_from("<I", blob, 0x70)[0]
    code = blob[code_off : code_off + code_size]
    return code, entry_off, core1_off

def build_packet(payload, load_addr, entry_pc, core1_pc):
    hdr = b"TJ" + struct.pack("<IIII", load_addr, len(payload), entry_pc, core1_pc)
    return hdr + payload

def main():
    ap = argparse.ArgumentParser(description="Upload .tjs or raw binary to Tang Nano 20K BootROM over UART0")
    ap.add_argument("--port",  required=True, help="Serial port (e.g. /dev/ttyUSB1 or COM4)")
    ap.add_argument("--baud",  type=int, default=115200)
    ap.add_argument("--file",  help=".tjs binary (auto-extracts .code & entry_off)")
    ap.add_argument("--raw",   help="Raw bytecode binary file")
    ap.add_argument("--addr",  type=lambda x: int(x, 0), default=0x20000000, help="Load base address (default SDRAM 0x20000000)")
    ap.add_argument("--core1", type=lambda x: int(x, 0), default=0, help="Optional Core 1 boot PC (0 = Core 0 only)")
    args = ap.parse_args()

    if args.file:
        blob = open(args.file, "rb").read()
        payload, entry_off, c1_off = parse_tjs_image(blob)
        entry_pc = args.addr + entry_off
        core1_pc = args.core1 if args.core1 else ((c1_off if c1_off >= 0x10000000 else (args.addr + c1_off)) if c1_off else 0)
    elif args.raw:
        payload  = open(args.raw, "rb").read()
        entry_pc = args.addr
        core1_pc = args.core1
    else:
        ap.error("Specify --file <prog.tjs> or --raw <code.bin>")

    pkt = build_packet(payload, args.addr, entry_pc, core1_pc)
    print(f"Uploading {len(payload)} bytes -> 0x{args.addr:08X} (entry=0x{entry_pc:08X}, core1=0x{core1_pc:08X}) on {args.port} @ {args.baud}bps...")

    try:
        import serial
    except ImportError:
        sys.exit("pyserial not installed: pip install pyserial")

    with serial.Serial(args.port, args.baud, timeout=2.0) as ser:
        ser.write(pkt)
        ser.flush()
        t_end = time.time() + 1.5
        while time.time() < t_end:
            chunk = ser.read(64)
            if chunk:
                sys.stdout.write(chunk.decode("latin1"))
                sys.stdout.flush()

if __name__ == "__main__":
    main()
