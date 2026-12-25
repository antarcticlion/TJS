#!/usr/bin/env python3
"""
tn20_send_tj3.py — Upload a .tj3 binary to Tang Nano 20K over UART (115200 bps 8N1)
without FPGA resynthesis. Works with pyserial if installed, or raw POSIX termios.

Protocol:
  TX -> 0xAA 0x55 0xAA 0x55 + raw .tj3 file
  RX <- "OK\n" (CRC-32 verified & V3 core rebooted) or "ER\n" (rejected)

Usage:
  python3 tools/tn20_send_tj3.py /dev/ttyUSB1 prog.tj3 --monitor
  python3 tools/tn20_send_tj3.py --dump-frame prog.tj3 -o frame.bin
"""
import argparse, os, select, struct, sys, time, zlib

SYNC_PREFIX = bytes([0xAA, 0x55, 0xAA, 0x55])

def validate_tj3(blob: bytes, max_code: int = 16384, max_data: int = 4096):
    if len(blob) < 64:
        raise ValueError(f"File too small ({len(blob)} bytes)")
    magic, maj, mn, hsz, flags, entry, coff, csz, doff, dwords, crc = struct.unpack_from("<4sBBHIIIIIII", blob, 0)
    if magic != b"TJV3" or maj != 3 or mn != 0 or hsz != 64:
        raise ValueError(f"Invalid TJV3 header: magic={magic!r} v{maj}.{mn} hsz={hsz}")
    if entry != 0 or coff != 64 or doff != 64 + csz:
        raise ValueError(f"Unsupported layout: entry={entry} coff={coff} doff={doff} csz={csz}")
    if csz == 0 or csz > max_code:
        raise ValueError(f"code_size={csz} out of range (1..{max_code})")
    if dwords > max_data:
        raise ValueError(f"data_words={dwords} exceeds DATA_WORDS ({max_data})")
    expected_len = 64 + csz + 4 * dwords
    if len(blob) != expected_len:
        raise ValueError(f"File length {len(blob)} != expected {expected_len}")
    calc_crc = zlib.crc32(blob[64:]) & 0xFFFFFFFF
    if crc != 0 and crc != calc_crc:
        raise ValueError(f"CRC-32 mismatch: hdr=0x{crc:08X} calc=0x{calc_crc:08X}")
    prog_name = blob[0x24:0x40].split(b"\x00", 1)[0].decode("ascii", errors="replace")
    return {"name": prog_name, "code_size": csz, "data_words": dwords, "crc32": calc_crc}

def open_serial_posix(dev: str, baud: int):
    import termios
    fd = os.open(dev, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    attrs = termios.tcgetattr(fd)
    baud_const = getattr(termios, f"B{baud}", None)
    if baud_const is None:
        os.close(fd)
        raise ValueError(f"Unsupported POSIX baud rate: {baud}")
    attrs[0] = 0                                      # iflag
    attrs[1] = 0                                      # oflag
    attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    attrs[3] = 0                                      # lflag (raw)
    attrs[4] = baud_const
    attrs[5] = baud_const
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    termios.tcflush(fd, termios.TCIOFLUSH)
    return fd

def main():
    ap = argparse.ArgumentParser(description="Upload .tj3 binary to Tang Nano 20K via UART bootloader")
    ap.add_argument("port", nargs="?", help="Serial device (e.g. /dev/ttyUSB1 or COM4)")
    ap.add_argument("tj3_file", help="Path to .tj3 binary")
    ap.add_argument("--baud", type=int, default=115200, help="Baud rate (default: 115200)")
    ap.add_argument("--timeout", type=float, default=3.0, help="Reply timeout in seconds")
    ap.add_argument("--monitor", action="store_true", help="Stream UART output after boot")
    ap.add_argument("--dump-frame", action="store_true", help="Write raw UART upload frame to -o instead of serial")
    ap.add_argument("-o", "--output", help="Output path for --dump-frame")
    args = ap.parse_args()

    blob = open(args.tj3_file, "rb").read()
    info = validate_tj3(blob)
    frame = SYNC_PREFIX + blob
    print(f"[tn20_send] '{info['name']}': code={info['code_size']}B, data={info['data_words']}W, "
          f"CRC32=0x{info['crc32']:08X}, frame={len(frame)}B")

    if args.dump_frame:
        out_p = args.output or (args.tj3_file + ".uart")
        open(out_p, "wb").write(frame)
        print(f"[tn20_send] Wrote raw UART frame -> {out_p}")
        return 0

    if not args.port:
        raise SystemExit("Error: specify serial port or --dump-frame")

    try:
        import serial  # type: ignore
        ser = serial.Serial(args.port, args.baud, timeout=args.timeout)
        ser.reset_input_buffer()
        ser.write(frame)
        ser.flush()
        reply = ser.readline().decode("ascii", errors="replace").strip()
        print(f"[tn20_send] FPGA reply: {reply!r}")
        if reply != "OK":
            ser.close()
            return 1
        if args.monitor:
            print("[tn20_send] --- UART monitor (Ctrl-C to exit) ---")
            try:
                while True:
                    chunk = ser.read(64)
                    if chunk:
                        sys.stdout.write(chunk.decode("ascii", errors="replace"))
                        sys.stdout.flush()
            except KeyboardInterrupt:
                pass
        ser.close()
        return 0
    except ImportError:
        fd = open_serial_posix(args.port, args.baud)
        try:
            view = memoryview(frame)
            sent = 0
            while sent < len(frame):
                _, wfds, _ = select.select([], [fd], [], args.timeout)
                if not wfds:
                    raise TimeoutError("Serial TX timeout")
                sent += os.write(fd, view[sent : sent + 256])
            deadline = time.monotonic() + args.timeout
            buf = bytearray()
            while time.monotonic() < deadline:
                rfds, _, _ = select.select([fd], [], [], 0.1)
                if rfds:
                    buf.extend(os.read(fd, 64))
                    if b"\n" in buf:
                        break
            reply = buf.split(b"\n", 1)[0].decode("ascii", errors="replace").strip()
            print(f"[tn20_send] FPGA reply: {reply!r}")
            if reply != "OK":
                return 1
            if args.monitor:
                print("[tn20_send] --- UART monitor (Ctrl-C to exit) ---")
                rest = buf.split(b"\n", 1)[1] if b"\n" in buf else b""
                if rest:
                    sys.stdout.write(rest.decode("ascii", errors="replace"))
                    sys.stdout.flush()
                try:
                    while True:
                        rfds, _, _ = select.select([fd], [], [], 0.1)
                        if rfds:
                            ch = os.read(fd, 64)
                            if ch:
                                sys.stdout.write(ch.decode("ascii", errors="replace"))
                                sys.stdout.flush()
                except KeyboardInterrupt:
                    pass
            return 0
        finally:
            os.close(fd)

if __name__ == "__main__":
    raise SystemExit(main())
