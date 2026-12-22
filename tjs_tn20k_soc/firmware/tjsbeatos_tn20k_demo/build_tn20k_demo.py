#!/usr/bin/env python3
"""
build_tn20k_demo.py — Builds & Verifies Bootable Dual-Core TJSBEATOS SMP Image for Tang Nano 20K

Outputs:
  - boot_demo_smp.tjs : Standard 256B-header .tjs binary (with CRC-32 + ext_reserved[0..3]=core1_off)
                        Ready for `tools/tjs_uart_boot.py --file boot_demo_smp.tjs` OR QSPI 0x3010_0000!
  - boot_demo_smp.bin : Raw SDRAM code payload (Core 0 @ +0x0000, Core 1 @ +core1_off)
  - boot_demo_smp.lst : Annotated dual-core disassembly listing

Exercises Real Tang Nano 20K Hardware:
  - Core 0: UART0 banner, HW TRIT.LEN(3^9)=10, HW UGR (1/3 + 1/7i), HW Spinlock 0,
            64-bit SSRAM Mailbox 0->1, Doorbell 1 IPI -> waits Doorbell 0 & Mailbox 1->0 -> LED 0x3F00
  - Core 1: Auto-launched by BootROM! Waits Doorbell 1, pops Mailbox 0->1, acquires HW Spinlock 0,
            writes Shared Fast SRAM marker, replies via Mailbox 1->0 & rings Doorbell 0!
"""
import os, sys, struct, zlib

# Import TjsAsm and BCT helpers from bootrom/build_bootrom.py
HERE = os.path.dirname(os.path.abspath(__file__))
BOOTROM_DIR = os.path.abspath(os.path.join(HERE, "../../bootrom"))
sys.path.insert(0, BOOTROM_DIR)
from build_bootrom import TjsAsm, decode_bct_int

# Hardware MMIO addresses (matching fw/tjs_tn20k_regs.h)
IPC_DBELL0_STAT = 0x4000_0030
IPC_DBELL0_SET  = 0x4000_0034
IPC_DBELL1_STAT = 0x4000_0038
IPC_DBELL1_SET  = 0x4000_003C
IPC_MB01_LO     = 0x4000_0040
IPC_MB01_HI     = 0x4000_0044
IPC_MB10_LO     = 0x4000_0048
IPC_MB10_HI     = 0x4000_004C
IPC_SPINLOCK0   = 0x4000_0080
UART0_DATA      = 0x4000_4000
UART0_STAT      = 0x4000_4004
GPIO_OUT        = 0x4000_6004

SRAM_SHARED     = 0x1000_0200
SDRAM_BASE      = 0x2000_0000

def build_dual_core_demo():
    a = TjsAsm()

    # =========================================================================
    # CORE 0 ENTRY (@ +0x0000 -> SDRAM 0x2000_0000)
    # =========================================================================
    a.label("core0_main")
    a.mmio_wr(GPIO_OUT, 0x0500)
    a.put_str("TJSBEATOS SMP ON TN20K\r\n")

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
    a.store_l(0)                          # Save UGR inline word in Core 0 L0

    # 3. Acquire HW Spinlock 0 (atomic Read == 0 -> acquired!)
    a.label("c0_lock0")
    a.mmio_rd(IPC_SPINLOCK0)
    a.br_nz("c0_lock0")

    a.mmio_wr(SRAM_SHARED + 0x00, 0xC000_0001) # Core 0 critical-section stamp
    a.mmio_wr(IPC_SPINLOCK0, 0)                # Release HW Spinlock 0

    # 4. Send 64-bit UGR descriptor to Core 1 via SSRAM Mailbox 0->1 + Ring Doorbell 1
    a.load_l(0)                           # LO = 0x01648499 (1/3+1/7i)
    a.lit32(IPC_MB01_LO); a.store_d()
    a.mmio_wr(IPC_MB01_HI, 0x0903_0004)   # HI = {flags=0x09, sign=3, len=4} -> Push!
    a.mmio_wr(IPC_DBELL1_SET, 0x01)       # Ring Core 1 Doorbell bit 0

    # 5. Wait for Core 1 response on Doorbell 0
    a.label("c0_wait_db0")
    a.mmio_rd(IPC_DBELL0_STAT)
    a.br_z("c0_wait_db0")
    a.mmio_wr(IPC_DBELL0_STAT, 0xFF)      # Clear Doorbell 0 (W1C)

    # 6. Pop Core 1 reply from Mailbox 1->0 & store to SRAM_SHARED+0x10..0x14
    a.mmio_rd(IPC_MB10_LO); a.lit32(SRAM_SHARED + 0x10); a.store_d()
    a.mmio_rd(IPC_MB10_HI); a.lit32(SRAM_SHARED + 0x14); a.store_d()

    # 7. Indicate SMP PASS on LEDs & UART0, then HALT
    a.mmio_wr(GPIO_OUT, 0x3F00)
    a.put_str("SMP OK! C0+C1 PASS\r\n")
    a.raw([0x2A], "HALT (Core 0)")

    # Shared UART0 putc subroutine
    a.label("uart0_putc")
    a.mmio_rd(UART0_STAT)
    a.lit32(1)
    a.w32_and()
    a.br_nz("uart0_putc")
    a.lit32(UART0_DATA)
    a.store_d()
    a.ret()

    # =========================================================================
    # CORE 1 ENTRY (4-byte aligned offset -> BootROM auto-launches via +0x70!)
    # =========================================================================
    a.label("core1_main")

    # 1. Wait for Core 0 to ring Doorbell 1
    a.label("c1_wait_db1")
    a.mmio_rd(IPC_DBELL1_STAT)
    a.br_z("c1_wait_db1")
    a.mmio_wr(IPC_DBELL1_STAT, 0xFF)      # Clear Doorbell 1 (W1C)

    # 2. Pop 64-bit UGR descriptor from Mailbox 0->1 into Core 1 L0 (LO), L1 (HI)
    a.mmio_rd(IPC_MB01_LO); a.store_l(0)
    a.mmio_rd(IPC_MB01_HI); a.store_l(1)

    # 3. Acquire HW Spinlock 0, stamp SRAM_SHARED+0x04, release Spinlock 0
    a.label("c1_lock0")
    a.mmio_rd(IPC_SPINLOCK0)
    a.br_nz("c1_lock0")

    a.mmio_wr(SRAM_SHARED + 0x04, 0xC100_BEEF)
    a.mmio_wr(IPC_SPINLOCK0, 0)

    # 4. Reply via Mailbox 1->0 (set bit 31 of HI as Core 1 ACK) & Ring Doorbell 0!
    a.load_l(0); a.lit32(IPC_MB10_LO); a.store_d()
    a.load_l(1); a.lit32(0x8000_0000); a.w32_or(); a.lit32(IPC_MB10_HI); a.store_d()
    a.mmio_wr(IPC_DBELL0_SET, 0x02)
    a.raw([0x2A], "HALT (Core 1)")

    return a.assemble()

def build_tjs_image(code_bytes, entry_off, core1_off):
    # Standard 256-byte TJS0 binary header (exact layout of tjs_vm.h + BootROM +0x70 core1_pc)
    hdr = bytearray(256)
    hdr[0:4] = b"TJS0"
    struct.pack_into("<HBB", hdr, 0x04, 256, 0, 4)        # header_size=256, ISA v0.4
    struct.pack_into("<IIII", hdr, 0x08, 0, entry_off, 256, len(code_bytes))
    struct.pack_into("<H h", hdr, 0x3C, 16, -1)           # default_lim=16B, pol=-1
    name = b"tjsbeatos_tn20k_smp"
    tool = b"build_tn20k_demo v0.5"
    hdr[0x58:0x58+len(name)] = name
    hdr[0x78:0x78+len(tool)] = tool
    # BootROM SMP extension field at +0x70: Core 1 SDRAM boot PC!
    struct.pack_into("<I", hdr, 0x70, SDRAM_BASE + core1_off)

    pay_crc = zlib.crc32(code_bytes) & 0xFFFFFFFF
    struct.pack_into("<I", hdr, 0x54, pay_crc)
    hdr_crc = zlib.crc32(hdr) & 0xFFFFFFFF
    struct.pack_into("<I", hdr, 0x50, hdr_crc)
    return bytes(hdr) + code_bytes

# ---- Interleaved Dual-Core SMP Behavioral Verifier ----
def verify_dual_core(code_bytes, core1_off):
    sdram = bytearray(code_bytes) + bytearray(65536 - len(code_bytes))
    sram  = bytearray(4096)
    uart_tx = bytearray()
    spin = [0] * 16
    dbell = [0, 0]
    mb01 = []; mb10 = []
    mb01_lo_w = 0; mb10_lo_w = 0
    mb01_rd_lat = (0, 0); mb10_rd_lat = (0, 0)
    gpio_out = 0

    def rd32(adr):
        nonlocal mb01_rd_lat, mb10_rd_lat
        if 0x1000_0000 <= adr < 0x1000_1000: return struct.unpack_from("<I", sram, adr - 0x1000_0000)[0]
        if adr == IPC_SPINLOCK0:
            old = spin[0]; spin[0] = 1; return old
        if adr == IPC_DBELL0_STAT: return dbell[0]
        if adr == IPC_DBELL1_STAT: return dbell[1]
        if adr == IPC_MB01_LO:
            mb01_rd_lat = mb01[0] if mb01 else (0, 0); return mb01_rd_lat[0]
        if adr == IPC_MB01_HI:
            if mb01: mb01.pop(0)
            return mb01_rd_lat[1]
        if adr == IPC_MB10_LO:
            mb10_rd_lat = mb10[0] if mb10 else (0, 0); return mb10_rd_lat[0]
        if adr == IPC_MB10_HI:
            if mb10: mb10.pop(0)
            return mb10_rd_lat[1]
        if adr == UART0_STAT: return 0x06
        return 0

    def wr32(adr, val):
        nonlocal mb01_lo_w, mb10_lo_w, gpio_out
        val &= 0xFFFFFFFF
        if 0x1000_0000 <= adr < 0x1000_1000:
            struct.pack_into("<I", sram, adr - 0x1000_0000, val); return
        if adr == IPC_SPINLOCK0:
            if (val & 1) == 0: spin[0] = 0
        elif adr == IPC_DBELL0_STAT: dbell[0] &= ~(val & 0xFF)
        elif adr == IPC_DBELL0_SET:  dbell[0] |=  (val & 0xFF)
        elif adr == IPC_DBELL1_STAT: dbell[1] &= ~(val & 0xFF)
        elif adr == IPC_DBELL1_SET:  dbell[1] |=  (val & 0xFF)
        elif adr == IPC_MB01_LO: mb01_lo_w = val
        elif adr == IPC_MB01_HI: mb01.append((mb01_lo_w, val))
        elif adr == IPC_MB10_LO: mb10_lo_w = val
        elif adr == IPC_MB10_HI: mb10.append((mb10_lo_w, val))
        elif adr == UART0_DATA:  uart_tx.append(val & 0xFF)
        elif adr == GPIO_OUT:    gpio_out = val

    cores = [
        {"pc": 0,         "ds": [], "rs": [], "lm": [0]*8, "halted": False},
        {"pc": core1_off, "ds": [], "rs": [], "lm": [0]*8, "halted": False},
    ]

    for _ in range(5000):
        if cores[0]["halted"] and cores[1]["halted"]:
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

    assert cores[0]["halted"] and cores[1]["halted"], "Dual-core demo did not halt cleanly!"
    assert bytes(uart_tx) == b"TJSBEATOS SMP ON TN20K\r\nSMP OK! C0+C1 PASS\r\n", f"UART mismatch: {uart_tx}"
    w = [struct.unpack_from("<I", sram, 0x200 + 4*i)[0] for i in range(6)]
    assert w[0] == 0xC000_0001, f"SRAM[0] mismatch: 0x{w[0]:08X}"
    assert w[1] == 0xC100_BEEF, f"SRAM[1] mismatch: 0x{w[1]:08X}"
    assert w[2] == 0x0000_0011, f"TRIT.LEN mismatch: 0x{w[2]:08X}"
    assert w[3] == 0x0164_8499, f"UGR 1/3+1/7i mismatch: 0x{w[3]:08X}"
    assert w[4] == 0x0164_8499, f"MBOX reply LO mismatch: 0x{w[4]:08X}"
    assert w[5] == 0x8903_0004, f"MBOX reply HI mismatch: 0x{w[5]:08X}"
    assert gpio_out == 0x3F00
    print(f"  [PASS] Interleaved Dual-Core SMP Verification: UART0={uart_tx.decode().strip()!r}")
    print(f"  [PASS] Shared SRAM[0..5] = {[hex(x) for x in w]} | LED=0x{gpio_out:04X}")

def main():
    code, labels, lst = build_dual_core_demo()
    c1_off = labels["core1_main"]
    tjs_blob = build_tjs_image(code, 0, c1_off)

    with open(os.path.join(HERE, "boot_demo_smp.bin"), "wb") as f: f.write(code)
    with open(os.path.join(HERE, "boot_demo_smp.tjs"), "wb") as f: f.write(tjs_blob)
    with open(os.path.join(HERE, "boot_demo_smp.lst"), "w", encoding="utf-8") as f: f.write(lst)

    print(f"Built Tang Nano 20K Dual-Core SMP Boot Image:")
    print(f"  - boot_demo_smp.bin : {len(code)} bytes (Core0=0x0000, Core1=0x{c1_off:04X})")
    print(f"  - boot_demo_smp.tjs : {len(tjs_blob)} bytes (256B TJS0 hdr + CRC-32 + Core1 PC=0x{SDRAM_BASE+c1_off:08X})")
    verify_dual_core(code, c1_off)

if __name__ == "__main__":
    main()
