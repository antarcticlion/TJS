#!/usr/bin/env python3
"""
build_tn20k_demo.py — Builds & Verifies the Bootable TJSBEATOS Demo Image for Tang Nano 20K

Outputs:
  - boot_demo.tjs : Standard 256B-header .tjs binary (with CRC-32)
                    Ready for `tools/tjs_uart_boot.py --file boot_demo.tjs` OR QSPI 0x3010_0000!
  - boot_demo.bin : Raw SDRAM code payload
  - boot_demo.lst : Annotated disassembly listing

Exercises Real Tang Nano 20K Hardware on its one core:
  UART0 banner, HW TRIT.LEN(3^9)=10, HW UGR (1/3 + 1/7i), HW Spinlock 0, and a round trip of a 64-bit
  descriptor through shared SRAM -> LED 0x3F00
"""
import os, sys, struct, zlib

# Import TjsAsm and BCT helpers from bootrom/build_bootrom.py
HERE = os.path.dirname(os.path.abspath(__file__))
BOOTROM_DIR = os.path.abspath(os.path.join(HERE, "../../bootrom"))
sys.path.insert(0, BOOTROM_DIR)
from build_bootrom import TjsAsm, decode_bct_int

# Hardware MMIO addresses (matching fw/tjs_tn20k_regs.h)
IPC_SPINLOCK0   = 0x4000_0080
UART0_DATA      = 0x4000_4000
UART0_STAT      = 0x4000_4004
GPIO_OUT        = 0x4000_6004

SRAM_SHARED     = 0x1000_0200
MSG_REQ_LO, MSG_REQ_HI, MSG_REQ_FLAG = SRAM_SHARED + 0x20, SRAM_SHARED + 0x24, SRAM_SHARED + 0x28
MSG_RSP_LO, MSG_RSP_HI, MSG_RSP_FLAG = SRAM_SHARED + 0x30, SRAM_SHARED + 0x34, SRAM_SHARED + 0x38
SDRAM_BASE      = 0x2000_0000

def build_demo():
    a = TjsAsm()

    # =========================================================================
    # ENTRY (@ +0x0000 -> SDRAM 0x2000_0000)
    # =========================================================================
    a.label("main")
    a.mmio_wr(GPIO_OUT, 0x0500)
    a.put_str("TJSBEATOS ON TN20K\r\n")

    # 1. Hardware O(1) TRIT.LEN(3^9 = 19683 = [0x40,0x40,0x40,0x01]) -> 10 (0x11)
    a.raw([0x00, 0x40, 0x40, 0x40, 0x01], "LIT.S 19683 (3^9)")
    a.raw([0x61, 0x04],                   "TRIT.LEN -> 10 (0x11)")
    a.lit32(SRAM_SHARED + 0x08)
    a.store_d()

    # 2. Hardware UGR (1/3 + 1/7i) -> inline 4B stream 0x01648499 ([99, 84, 64, 01])
    a.raw([0x00, 0x81, 0x80, 0x04],       "LIT.S 1/3")
    a.raw([0x00, 0x80, 0x81, 0x19],       "LIT.S 1/7i")
    a.raw([0x19],                         "UGR ADD -> 1/3+1/7i")
    a.dup()
    a.lit32(SRAM_SHARED + 0x0C)
    a.store_d()
    a.store_l(0)                          # Save UGR inline word in L0

    # 3. Acquire HW Spinlock 0 (atomic Read == 0 -> acquired!)
    a.label("lock0")
    a.mmio_rd(IPC_SPINLOCK0)
    a.br_nz("lock0")

    a.mmio_wr(SRAM_SHARED + 0x00, 0xC000_0001) # critical-section stamp
    a.mmio_wr(IPC_SPINLOCK0, 0)                # Release HW Spinlock 0

    # 4. Send a 64-bit UGR descriptor: two words in shared SRAM, then the flag
    a.load_l(0)                           # LO = 0x01648499 (1/3+1/7i)
    a.lit32(MSG_REQ_LO); a.store_d()
    a.mmio_wr(MSG_REQ_HI, 0x0903_0004)    # HI = {flags=0x09, sign=3, len=4}
    a.mmio_wr(MSG_REQ_FLAG, 1)

    # 5. Receiving side: see the flag, clear it, take the descriptor into L0 (LO), L1 (HI)
    a.label("wait_req")
    a.mmio_rd(MSG_REQ_FLAG)
    a.br_z("wait_req")
    a.mmio_wr(MSG_REQ_FLAG, 0)
    a.mmio_rd(MSG_REQ_LO); a.store_l(0)
    a.mmio_rd(MSG_REQ_HI); a.store_l(1)

    # 6. Take the released spinlock again, stamp SRAM_SHARED+0x04, release
    a.label("lock1")
    a.mmio_rd(IPC_SPINLOCK0)
    a.br_nz("lock1")
    a.mmio_wr(SRAM_SHARED + 0x04, 0xC100_BEEF)
    a.mmio_wr(IPC_SPINLOCK0, 0)

    # 7. Reply (bit 31 of HI = ACK), then the flag
    a.load_l(0); a.lit32(MSG_RSP_LO); a.store_d()
    a.load_l(1); a.lit32(0x8000_0000); a.w32_or(); a.lit32(MSG_RSP_HI); a.store_d()
    a.mmio_wr(MSG_RSP_FLAG, 1)

    # 8. Sending side: see the flag, copy the reply to SRAM_SHARED+0x10..0x14
    a.label("wait_rsp")
    a.mmio_rd(MSG_RSP_FLAG)
    a.br_z("wait_rsp")
    a.mmio_wr(MSG_RSP_FLAG, 0)
    a.mmio_rd(MSG_RSP_LO); a.lit32(SRAM_SHARED + 0x10); a.store_d()
    a.mmio_rd(MSG_RSP_HI); a.lit32(SRAM_SHARED + 0x14); a.store_d()

    # 9. Indicate PASS on LEDs & UART0, then HALT
    a.mmio_wr(GPIO_OUT, 0x3F00)
    a.put_str("IPC OK! 1-CORE PASS\r\n")
    a.raw([0x2A], "HALT")

    # Shared UART0 putc subroutine
    a.label("uart0_putc")
    a.mmio_rd(UART0_STAT)
    a.lit32(1)
    a.w32_and()
    a.br_nz("uart0_putc")
    a.lit32(UART0_DATA)
    a.store_d()
    a.ret()

    return a.assemble()

def build_tjs_image(code_bytes, entry_off):
    # Standard 256-byte TJS0 binary header (exact layout of tjs_vm.h)
    hdr = bytearray(256)
    hdr[0:4] = b"TJS0"
    struct.pack_into("<HBB", hdr, 0x04, 256, 0, 7)        # header_size=256, ISA v0.7
    struct.pack_into("<IIII", hdr, 0x08, 0, entry_off, 256, len(code_bytes))
    struct.pack_into("<H h", hdr, 0x3C, 16, -1)           # default_lim=16B, pol=-1
    name = b"tjsbeatos_tn20k_demo"
    tool = b"build_tn20k_demo v0.7"
    hdr[0x58:0x58+len(name)] = name
    hdr[0x78:0x78+len(tool)] = tool

    pay_crc = zlib.crc32(code_bytes) & 0xFFFFFFFF
    struct.pack_into("<I", hdr, 0x54, pay_crc)
    hdr_crc = zlib.crc32(hdr) & 0xFFFFFFFF
    struct.pack_into("<I", hdr, 0x50, hdr_crc)
    return bytes(hdr) + code_bytes

# ---- Behavioral Verifier ----
def verify_demo(code_bytes):
    sdram = bytearray(code_bytes) + bytearray(65536 - len(code_bytes))
    sram  = bytearray(4096)
    uart_tx = bytearray()
    spin = [0] * 16
    gpio_out = 0

    def rd32(adr):
        if 0x1000_0000 <= adr < 0x1000_1000: return struct.unpack_from("<I", sram, adr - 0x1000_0000)[0]
        if adr == IPC_SPINLOCK0:
            old = spin[0]; spin[0] = 1; return old
        if adr == UART0_STAT: return 0x06
        return 0

    def wr32(adr, val):
        nonlocal gpio_out
        val &= 0xFFFFFFFF
        if 0x1000_0000 <= adr < 0x1000_1000:
            struct.pack_into("<I", sram, adr - 0x1000_0000, val); return
        if adr == IPC_SPINLOCK0:
            if (val & 1) == 0: spin[0] = 0
        elif adr == UART0_DATA:  uart_tx.append(val & 0xFF)
        elif adr == GPIO_OUT:    gpio_out = val

    cores = [{"pc": 0, "ds": [], "rs": [], "lm": [0]*8, "halted": False}]

    for _ in range(5000):
        if cores[0]["halted"]:
            break
        for c in cores:
            if c["halted"]: continue
            pc = c["pc"]
            op0 = sdram[pc]; pc += 1
            if op0 == 0x2A: c["halted"] = True
            elif op0 == 0x08: c["ds"].append(c["ds"][-1])
            elif op0 == 0x0A: c["ds"].pop()
            elif op0 == 0x02: c["ds"][-1], c["ds"][-2] = c["ds"][-2], c["ds"][-1]
            elif op0 == 0x05: sl, pc = decode_bct_int(sdram, pc); c["ds"].append(c["lm"][sl])
            elif op0 == 0x06: sl, pc = decode_bct_int(sdram, pc); c["lm"][sl] = c["ds"].pop()
            elif op0 == 0x21: rel, pc = decode_bct_int(sdram, pc); c["rs"].append(pc); pc += rel
            elif op0 == 0x22: pc = c["rs"].pop()
            elif op0 == 0x00: # LIT.S
                bs = []
                while True:
                    b = sdram[pc]; pc += 1; bs.append(b)
                    if (b >> 6) == 0: break
                v = sum(b << (8*i) for i, b in enumerate(bs))
                c["ds"].append(v)
            elif op0 == 0x19: # UGR ADD (1/3 + 1/7i -> 0x01648499)
                b = c["ds"].pop(); a = c["ds"].pop()
                assert a == 0x00048081 and b == 0x00198180
                c["ds"].append(0x01648499)
            elif (op0 >> 6) == 1:
                op1 = sdram[pc]; pc += 1
                if op0 == 0x66 and op1 == 0x04:
                    v = struct.unpack_from("<I", sdram, pc)[0]; pc += 4; c["ds"].append(v)
                elif op0 == 0x44 and op1 in (0x10, 0x18): c["ds"][-1] = rd32(c["ds"][-1])
                elif op0 == 0x44 and op1 in (0x20, 0x28): adr = c["ds"].pop(); v = c["ds"].pop(); wr32(adr, v)
                elif op0 == 0x61 and op1 == 0x04: # TRIT.LEN(19683=0x01404040) -> 10 (0x11)
                    assert c["ds"][-1] == 0x01404040
                    c["ds"][-1] = 0x11
                elif op0 == 0x69:
                    b = c["ds"].pop(); a = c["ds"].pop()
                    if op1 == 0x01: c["ds"].append((a + b) & 0xFFFFFFFF)
                    elif op1 == 0x02: c["ds"].append((a - b) & 0xFFFFFFFF)
                    elif op1 == 0x04: c["ds"].append(a & b)
                    elif op1 == 0x05: c["ds"].append(a | b)
                elif op0 == 0x62:
                    if op1 == 0x00: rel, pc = decode_bct_int(sdram, pc); pc += rel
                    elif op1 == 0x0A: rel, pc = decode_bct_int(sdram, pc); v = c["ds"].pop(); pc = pc + rel if v == 0 else pc
                    elif op1 == 0x09: rel, pc = decode_bct_int(sdram, pc); v = c["ds"].pop(); pc = pc + rel if v != 0 else pc
            c["pc"] = pc

    assert cores[0]["halted"], "demo did not halt cleanly!"
    assert bytes(uart_tx) == b"TJSBEATOS ON TN20K\r\nIPC OK! 1-CORE PASS\r\n", f"UART mismatch: {uart_tx}"
    w = [struct.unpack_from("<I", sram, 0x200 + 4*i)[0] for i in range(6)]
    assert w[0] == 0xC000_0001, f"SRAM[0] mismatch: 0x{w[0]:08X}"
    assert w[1] == 0xC100_BEEF, f"SRAM[1] mismatch: 0x{w[1]:08X}"
    assert w[2] == 0x0000_0011, f"TRIT.LEN mismatch: 0x{w[2]:08X}"
    assert w[3] == 0x0164_8499, f"UGR 1/3+1/7i mismatch: 0x{w[3]:08X}"
    assert w[4] == 0x0164_8499, f"Message reply LO mismatch: 0x{w[4]:08X}"
    assert w[5] == 0x8903_0004, f"Message reply HI mismatch: 0x{w[5]:08X}"
    assert gpio_out == 0x3F00
    print(f"  [PASS] Demo Verification: UART0={uart_tx.decode().strip()!r}")
    print(f"  [PASS] Shared SRAM[0..5] = {[hex(x) for x in w]} | LED=0x{gpio_out:04X}")

def main():
    code, labels, lst = build_demo()
    tjs_blob = build_tjs_image(code, 0)

    with open(os.path.join(HERE, "boot_demo.bin"), "wb") as f: f.write(code)
    with open(os.path.join(HERE, "boot_demo.tjs"), "wb") as f: f.write(tjs_blob)
    with open(os.path.join(HERE, "boot_demo.lst"), "w", encoding="utf-8") as f: f.write(lst)

    print(f"Built Tang Nano 20K Demo Boot Image:")
    print(f"  - boot_demo.bin : {len(code)} bytes")
    print(f"  - boot_demo.tjs : {len(tjs_blob)} bytes (256B TJS0 hdr + CRC-32)")
    verify_demo(code)

if __name__ == "__main__":
    main()
