#!/usr/bin/env python3
"""
build_bootrom.py — Tang Nano 20K TJS 4 KB BootROM Assembler & Self-Verifier

Generates:
  - bootrom/bootrom.hex  (1024 x 32-bit LE words for Verilog $readmemh)
  - bootrom/bootrom.lst  (annotated disassembly & symbol map)

Boot Flow (runs natively on TJS Core 0 from 0x0000_0000):
  1. Init LED heartbeat (GPIO.OUT = 0x1500) & print "TJS20K\r\n" on UART0 (BL616)
  2. Check Button S2 (GPIO.DATA_IN & 0x8000): if held -> jump to UART0 Loader
  3. Read QSPI XIP 0x3010_0000: if != "TJS0" (0x3053_4A54) -> jump to UART0 Loader
     If header bytes +6/+7 are not ISA version 0.6 -> print "VER?\r\n", jump to UART0 Loader
  4. QSPI Auto-Boot:
       - Read entry_off (+0x0C), code_off (+0x10), code_size (+0x14), core1_pc (+0x70)
       - Program DMA-L Ch0 (0x4000_2100): SRC=0x30100000+code_off, DST=0x20000000 (SDRAM),
         CNT=code_size, CTRL=8-bit INC/INC EN
       - Poll DMA_CH_EN & 1 until complete
       - If core1_pc != 0: write IPC.CORE1_BOOT_PC, IPC.CORE_CTRL = 0x0203
       - Print "BOOT\r\n", LED = 0x3F00, JMP.IND -> (0x2000_0000 + entry_off)
  5. UART0 Binary Loader (115200 8N1, matches tools/tjs_uart_boot.py):
       - Print "UART\r\n", LED = 0x2A00
       - Sync on 'T' (0x54), 'J' (0x4A)
       - Read 4x uint32 LE: load_addr, byte_len, entry_pc, core1_pc
       - Loop byte_len times: read byte -> STORE.B [load_addr++]
       - If core1_pc != 0: write IPC.CORE1_BOOT_PC, IPC.CORE_CTRL = 0x0203
       - Print "GO\r\n", LED = 0x3F00, JMP.IND -> entry_pc
"""
import os, struct

# ---- Balanced Ternary (BCT) Helpers (matching tjs_core_3t_wb.v v0.4) ----
def int_to_tribble6(d):
    assert -13 <= d <= 13
    t = []
    v = d
    for _ in range(3):
        r = v % 3
        if r == 2:
            r = -1
            v = (v + 1) // 3
        else:
            v = (v - r) // 3
        t.append({0: 0, 1: 1, -1: 2}[r])
    return t[0] | (t[1] << 2) | (t[2] << 4)

def encode_bct_int(val):
    if val == 0:
        return [0x00]
    digits = []
    v = val
    while v != 0:
        r = v % 27
        if r > 13:
            r -= 27
        digits.append(r)
        v = (v - r) // 27
    assert len(digits) <= 3, f"Offset {val} exceeds 3-byte BCT (-9841..+9841)"
    out = []
    for i, d in enumerate(digits):
        tag = 0x00 if (i == len(digits) - 1) else 0x40
        out.append(tag | int_to_tribble6(d))
    return out

def decode_bct_int(bs, pos):
    val = 0
    mul = 1
    for _ in range(3):
        b = bs[pos]; pos += 1
        t0 = {0:0, 1:1, 2:-1}[b & 3]
        t1 = {0:0, 1:1, 2:-1}[(b >> 2) & 3]
        t2 = {0:0, 1:1, 2:-1}[(b >> 4) & 3]
        val += (t0 + 3*t1 + 9*t2) * mul
        mul *= 27
        if (b >> 6) == 0:
            break
    return val, pos

# ---- Mini Assembler for TJS Core v0.4 ----
class TjsAsm:
    def __init__(self):
        self.ops = [] # list of (kind, args, comment)

    def label(self, name):               self.ops.append(("LBL", (name,), ""))
    def raw(self, bs, cmt=""):           self.ops.append(("RAW", (list(bs),), cmt))
    def lit32(self, v, cmt=""):          self.raw([0x66, 0x04] + list(struct.pack("<I", v & 0xFFFFFFFF)), cmt or f"LIT.W32 0x{v:08X}")
    def load_d(self):                    self.raw([0x44, 0x18], "LOAD.D [TOS]")
    def store_d(self):                   self.raw([0x44, 0x28], "STORE.D [TOS]")
    def store_b(self):                   self.raw([0x45, 0x28], "STORE.B [TOS]")
    def dup(self):                       self.raw([0x08], "DUP")
    def drop(self):                      self.raw([0x0A], "DROP")
    def swap(self):                      self.raw([0x02], "SWAP")
    def over(self):                      self.raw([0x09], "OVER")
    def rot(self):                       self.raw([0x01], "ROT")
    def ret(self):                       self.raw([0x22], "RET")
    def jmp_ind(self):                   self.raw([0x62, 0x01], "JMP.IND")
    def load_l(self, slot):              self.raw([0x05] + encode_bct_int(slot), f"LOAD.L {slot}")
    def store_l(self, slot):             self.raw([0x06] + encode_bct_int(slot), f"STORE.L {slot}")
    def w32_add(self):                   self.raw([0x69, 0x01], "W32.ADD")
    def w32_sub(self):                   self.raw([0x69, 0x02], "W32.SUB")
    def w32_and(self):                   self.raw([0x69, 0x04], "W32.AND")
    def w32_or(self):                    self.raw([0x69, 0x05], "W32.OR")
    def w32_shl8(self):                  self.raw([0x69, 0x06], "W32.SHL8")
    def call(self, lbl):                 self.ops.append(("BR", ([0x21], lbl), f"CALL {lbl}"))
    def jmp(self, lbl):                  self.ops.append(("BR", ([0x62, 0x00], lbl), f"JMP {lbl}"))
    def br_z(self, lbl):                 self.ops.append(("BR", ([0x62, 0x0A], lbl), f"BR.Z {lbl}"))
    def br_nz(self, lbl):                self.ops.append(("BR", ([0x62, 0x09], lbl), f"BR.NZ {lbl}"))

    def mmio_wr(self, addr, val):
        self.lit32(val)
        self.lit32(addr)
        self.store_d()

    def mmio_rd(self, addr):
        self.lit32(addr)
        self.load_d()

    def put_str(self, s):
        for ch in s:
            self.lit32(ord(ch), f"'{ch if ch >= ' ' else '.'}'")
            self.call("uart0_putc")

    def assemble(self):
        # Multi-pass fixed-point relaxation for variable-length BCT branch offsets
        br_sizes = {i: 2 for i, op in enumerate(self.ops) if op[0] == "BR"}
        for _ in range(12):
            labels = {}
            pc = 0
            for i, (k, args, _) in enumerate(self.ops):
                if k == "LBL":
                    labels[args[0]] = pc
                elif k == "RAW":
                    pc += len(args[0])
                elif k == "BR":
                    pc += len(args[0]) + br_sizes[i]
            changed = False
            pc = 0
            for i, (k, args, _) in enumerate(self.ops):
                if k == "RAW":
                    pc += len(args[0])
                elif k == "BR":
                    pfx, tgt_lbl = args
                    next_pc = pc + len(pfx) + br_sizes[i]
                    rel = labels[tgt_lbl] - next_pc
                    enc = encode_bct_int(rel)
                    if len(enc) != br_sizes[i]:
                        br_sizes[i] = len(enc)
                        changed = True
                    pc += len(pfx) + br_sizes[i]
            if not changed:
                break

        out = bytearray()
        listing = []
        for i, (k, args, cmt) in enumerate(self.ops):
            if k == "LBL":
                listing.append(f"\n{args[0]}:  ; 0x{len(out):04X}")
            elif k == "RAW":
                pc0 = len(out)
                out.extend(args[0])
                hx = " ".join(f"{b:02X}" for b in args[0])
                listing.append(f"  {pc0:04X}:  {hx:<20s}  {cmt}")
            elif k == "BR":
                pc0 = len(out)
                pfx, tgt_lbl = args
                next_pc = pc0 + len(pfx) + br_sizes[i]
                rel = labels[tgt_lbl] - next_pc
                enc = encode_bct_int(rel)
                assert len(enc) == br_sizes[i]
                bs = pfx + enc
                out.extend(bs)
                hx = " ".join(f"{b:02X}" for b in bs)
                listing.append(f"  {pc0:04X}:  {hx:<20s}  {cmt} (rel={rel:+d} -> 0x{labels[tgt_lbl]:04X})")
        return bytes(out), labels, "\n".join(listing) + "\n"

def build_bootrom_code():
    a = TjsAsm()

    # Memory / MMIO Addresses
    IPC_CORE_CTRL = 0x4000_0008
    IPC_C1_PC     = 0x4000_000C
    DMAL_CH_EN    = 0x4000_2004
    DMAL_CH0_SRC  = 0x4000_2100
    DMAL_CH0_DST  = 0x4000_2104
    DMAL_CH0_CNT  = 0x4000_2108
    DMAL_CH0_CTRL = 0x4000_210C
    DMAL_CH0_NEXT = 0x4000_2110
    UART0_DATA    = 0x4000_4000
    UART0_STAT    = 0x4000_4004
    UART0_BAUD    = 0x4000_400C
    GPIO_IN       = 0x4000_6000
    GPIO_OUT      = 0x4000_6004
    QSPI_USER     = 0x3010_0000
    SDRAM_BASE    = 0x2000_0000

    # Local slots used in BootROM (L0..L4):
    #   L0 = load_addr / cur_ptr
    #   L1 = byte_len / remaining
    #   L2 = entry_pc
    #   L3 = core1_pc

    # ---- Entry @ 0x0000 ----
    a.label("boot_entry")
    a.mmio_wr(GPIO_OUT, 0x1500)        # Heartbeat LEDs (alternating)
    a.mmio_wr(UART0_BAUD, 468)         # 54 MHz / 115200 - 1 = 468
    a.put_str("TJS20K\r\n")

    # Check Button S2 (GPIO.DATA_IN & 0x8000): if held -> force UART0 loader
    a.mmio_rd(GPIO_IN)
    a.lit32(0x0000_8000)
    a.w32_and()
    a.br_nz("uart_loader")

    # Check QSPI User Partition Magic "TJS0" (0x3053_4A54)
    a.mmio_rd(QSPI_USER + 0x00)
    a.lit32(0x3053_4A54)
    a.w32_sub()
    a.br_nz("uart_loader")

    # ISA version (header bytes +6 = major 0, +7 = minor 6): never run an image built for another ISA
    a.mmio_rd(QSPI_USER + 0x04)
    a.lit32(0xFFFF_0000)
    a.w32_and()
    a.lit32(0x0600_0000)
    a.w32_sub()
    a.br_z("qspi_autoboot")
    a.put_str("VER?\r\n")
    a.jmp("uart_loader")

    # ---- Path 1: QSPI Auto-Boot via DMA-L Ch0 -> SDRAM ----
    a.label("qspi_autoboot")
    # L2 = SDRAM_BASE + entry_off (QSPI+0x0C)
    a.mmio_rd(QSPI_USER + 0x0C)
    a.lit32(SDRAM_BASE)
    a.w32_add()
    a.store_l(2)

    # L3 = optional Core 1 boot PC (QSPI+0x70)
    a.mmio_rd(QSPI_USER + 0x70)
    a.store_l(3)

    # Program DMA-L Ch0: SRC = QSPI_USER + code_off (+0x10)
    a.mmio_rd(QSPI_USER + 0x10)
    a.lit32(QSPI_USER)
    a.w32_add()
    a.lit32(DMAL_CH0_SRC)
    a.store_d()

    # DST = SDRAM_BASE
    a.mmio_wr(DMAL_CH0_DST, SDRAM_BASE)

    # CNT = code_size (+0x14)
    a.mmio_rd(QSPI_USER + 0x14)
    a.lit32(DMAL_CH0_CNT)
    a.store_d()

    # NEXT_DESC = 0, CTRL = EN | SIZE_8 | SRC_INC | DST_INC | CHAIN(0) = 0x19
    a.mmio_wr(DMAL_CH0_NEXT, 0)
    a.mmio_wr(DMAL_CH0_CTRL, 0x0000_0019)

    # Poll DMA_CH_EN & 1 until Ch0 finishes
    a.label("dma_wait")
    a.mmio_rd(DMAL_CH_EN)
    a.lit32(1)
    a.w32_and()
    a.br_nz("dma_wait")

    a.put_str("BOOT\r\n")
    a.jmp("launch_target")

    # ---- Path 2: UART0 Binary Loader ('T','J' + 4x u32 LE + payload) ----
    a.label("uart_loader")
    a.mmio_wr(GPIO_OUT, 0x2A00)        # UART wait LED pattern
    a.put_str("UART\r\n")

    a.label("sync_t")
    a.call("uart0_getc")
    a.lit32(ord('T'))
    a.w32_sub()
    a.br_nz("sync_t")

    a.call("uart0_getc")
    a.lit32(ord('J'))
    a.w32_sub()
    a.br_nz("sync_t")

    # Read 4 header words (LE32): L0=load_addr, L1=byte_len, L2=entry_pc, L3=core1_pc
    a.call("uart0_get_u32"); a.store_l(0)
    a.call("uart0_get_u32"); a.store_l(1)
    a.call("uart0_get_u32"); a.store_l(2)
    a.call("uart0_get_u32"); a.store_l(3)

    a.label("rx_loop")
    a.load_l(1)
    a.lit32(0)
    a.w32_sub()
    a.br_z("rx_done")

    a.call("uart0_getc")       # byte on TOS
    a.load_l(0)                # dst addr on TOS
    a.store_b()                # STORE.B [dst] = byte

    # L0 += 1, L1 -= 1
    a.load_l(0); a.lit32(1); a.w32_add(); a.store_l(0)
    a.load_l(1); a.lit32(1); a.w32_sub(); a.store_l(1)
    a.jmp("rx_loop")

    a.label("rx_done")
    a.put_str("GO\r\n")

    # ---- Common Target Launch (optional Core 1 release + Core 0 JMP.IND) ----
    a.label("launch_target")
    a.mmio_wr(GPIO_OUT, 0x3F00)        # All 6 LEDs ON = running!
    a.load_l(3)
    a.lit32(0)
    a.w32_sub()
    a.br_z("launch_c0")

    # Release Core 1 at L3
    a.load_l(3)
    a.lit32(IPC_C1_PC)
    a.store_d()
    a.mmio_wr(IPC_CORE_CTRL, 0x0000_0203) # Reset pulse Core 1 + Run Core 0 & Core 1!

    a.label("launch_c0")
    a.load_l(2)
    a.jmp_ind()

    # ---- Subroutines ----
    # uart0_putc: (ch -- )
    a.label("uart0_putc")
    a.mmio_rd(UART0_STAT)
    a.lit32(1) # bit 0 = tx_full
    a.w32_and()
    a.br_nz("uart0_putc")
    a.lit32(UART0_DATA)
    a.store_d()
    a.ret()

    # uart0_getc: ( -- ch )
    a.label("uart0_getc")
    a.mmio_rd(UART0_STAT)
    a.lit32(4) # bit 2 = rx_empty
    a.w32_and()
    a.br_nz("uart0_getc")
    a.mmio_rd(UART0_DATA)
    a.ret()

    # uart0_get_u32: reads 4 bytes LE32 (b0, b1, b2, b3 -> b3<<24 | b2<<16 | b1<<8 | b0)
    a.label("uart0_get_u32")
    a.call("uart0_getc") # b0
    a.call("uart0_getc") # b1
    a.call("uart0_getc") # b2
    a.call("uart0_getc") # b3  (stack: b0, b1, b2, b3)
    a.swap(); a.w32_shl8() # (b3 << 8) | b2  (stack: b0, b1, b32)
    a.swap(); a.w32_shl8() # (b32 << 8) | b1 (stack: b0, b321)
    a.swap(); a.w32_shl8() # (b321 << 8) | b0
    a.ret()

    return a.assemble()

def write_outputs(code_bytes, lst_text, out_dir):
    assert len(code_bytes) <= 4096, f"BootROM too large: {len(code_bytes)} > 4096"
    padded = bytearray(code_bytes)
    padded.extend(b"\x00" * (4096 - len(padded)))
    hex_lines = [f"{struct.unpack_from('<I', padded, i)[0]:08X}" for i in range(0, 4096, 4)]
    with open(os.path.join(out_dir, "bootrom.hex"), "w", encoding="utf-8") as f:
        f.write("\n".join(hex_lines) + "\n")
    with open(os.path.join(out_dir, "bootrom.lst"), "w", encoding="utf-8") as f:
        f.write(lst_text)

# ---- Exact Behavioral Verification of Both Boot Paths! ----
def sim_bootrom(code_bytes, btn_s2=False, qspi_mem=None, uart_rx_bytes=b""):
    mem = bytearray(code_bytes) + bytearray(4096 - len(code_bytes))
    sdram = bytearray(65536)
    qspi  = bytearray(qspi_mem) if qspi_mem else bytearray(4096)
    rx_q  = list(uart_rx_bytes)
    tx_out = bytearray()
    regs = {
        0x4000_0008: 1, # CORE_CTRL
        0x4000_000C: 0, # CORE1_BOOT_PC
        0x4000_2004: 0, # DMA_CH_EN
        0x4000_2100: 0, 0x4000_2104: 0, 0x4000_2108: 0, 0x4000_210C: 0, 0x4000_2110: 0,
        0x4000_400C: 468,
        0x4000_6004: 0,
    }

    def rd32(adr):
        if adr < 0x1000: return struct.unpack_from("<I", mem, adr)[0]
        if 0x2000_0000 <= adr < 0x2001_0000: return struct.unpack_from("<I", sdram, adr - 0x2000_0000)[0]
        if 0x3010_0000 <= adr < 0x3010_1000: return struct.unpack_from("<I", qspi, adr - 0x3010_0000)[0]
        if adr == 0x4000_6000: return 0x8000 if btn_s2 else 0x0000
        if adr == 0x4000_4004: return (0x04 if not rx_q else 0x00) | 0x02
        if adr == 0x4000_4000: return rx_q.pop(0) if rx_q else 0xFFFFFFFF
        return regs.get(adr, 0)

    def wr32(adr, val):
        if 0x2000_0000 <= adr < 0x2001_0000:
            struct.pack_into("<I", sdram, adr - 0x2000_0000, val & 0xFFFFFFFF); return
        if adr == 0x4000_4000:
            tx_out.append(val & 0xFF); return
        regs[adr] = val & 0xFFFFFFFF
        if adr == 0x4000_210C and (val & 1):
            # Execute DMA-L Ch0 copy immediately!
            src, dst, cnt = regs[0x4000_2100], regs[0x4000_2104], regs[0x4000_2108]
            for k in range(cnt):
                b = qspi[(src - 0x3010_0000) + k]
                sdram[(dst - 0x2000_0000) + k] = b
            regs[0x4000_2004] = 0

    def wr8(adr, val):
        if 0x2000_0000 <= adr < 0x2001_0000:
            sdram[adr - 0x2000_0000] = val & 0xFF

    pc = 0; dstk = []; rstk = []; lmem = [0]*16
    for _ in range(500000):
        if pc >= 0x1000:
            return pc, bytes(tx_out), regs, sdram
        op0 = mem[pc]; pc += 1
        if op0 == 0x08: dstk.append(dstk[-1])
        elif op0 == 0x0A: dstk.pop()
        elif op0 == 0x02: dstk[-1], dstk[-2] = dstk[-2], dstk[-1]
        elif op0 == 0x05: slot, pc = decode_bct_int(mem, pc); dstk.append(lmem[slot])
        elif op0 == 0x06: slot, pc = decode_bct_int(mem, pc); lmem[slot] = dstk.pop()
        elif op0 == 0x21: rel, pc = decode_bct_int(mem, pc); rstk.append(pc); pc += rel
        elif op0 == 0x22: pc = rstk.pop()
        elif (op0 >> 6) == 1:
            op1 = mem[pc]; pc += 1
            if op0 == 0x66 and op1 == 0x04:
                v = struct.unpack_from("<I", mem, pc)[0]; pc += 4; dstk.append(v)
            elif op0 == 0x44 and op1 in (0x10, 0x18): dstk[-1] = rd32(dstk[-1])
            elif op0 == 0x44 and op1 in (0x20, 0x28): adr = dstk.pop(); v = dstk.pop(); wr32(adr, v)
            elif op0 == 0x45 and op1 in (0x20, 0x28): adr = dstk.pop(); v = dstk.pop(); wr8(adr, v)
            elif op0 == 0x69:
                b = dstk.pop(); a = dstk.pop()
                if op1 == 0x01: dstk.append((a + b) & 0xFFFFFFFF)
                elif op1 == 0x02: dstk.append((a - b) & 0xFFFFFFFF)
                elif op1 == 0x04: dstk.append(a & b)
                elif op1 == 0x05: dstk.append(a | b)
                elif op1 == 0x06: dstk.append(((a << 8) | (b & 0xFF)) & 0xFFFFFFFF)
            elif op0 == 0x62:
                if op1 == 0x00: rel, pc = decode_bct_int(mem, pc); pc += rel
                elif op1 == 0x01: pc = dstk.pop()
                elif op1 == 0x0A: rel, pc = decode_bct_int(mem, pc); v = dstk.pop(); pc = pc + rel if v == 0 else pc
                elif op1 == 0x09: rel, pc = decode_bct_int(mem, pc); v = dstk.pop(); pc = pc + rel if v != 0 else pc
            else:
                raise RuntimeError(f"Unknown 2B op {op0:02X} {op1:02X}")
        else:
            raise RuntimeError(f"Unknown 1B op {op0:02X}")
    raise RuntimeError("BootROM timeout")

def main():
    code_bytes, labels, lst_text = build_bootrom_code()
    out_dir = os.path.dirname(os.path.abspath(__file__))
    write_outputs(code_bytes, lst_text, out_dir)
    print(f"Built BootROM: {len(code_bytes)} / 4096 bytes ({len(code_bytes)/4096*100:.1f}% of 4KB BSRAM)")

    # Verify Path 1: QSPI Auto-Boot + Core 1 Launch
    qspi = bytearray(512)
    qspi[0:8] = b"TJS0\0\0\x00\x06"                                    # ISA v0.6
    struct.pack_into("<III", qspi, 0x0C, 0x0000_0004, 0x0000_0100, 12) # entry=+4, code_off=256, len=12
    struct.pack_into("<I",   qspi, 0x70, 0x2000_0008)                  # core1_pc
    qspi[0x100:0x10C] = b"\x28\x28\x28\x28\xDE\xAD\xBE\xEF\x2A\x2A\x2A\x2A"
    pc1, tx1, r1, sd1 = sim_bootrom(code_bytes, btn_s2=False, qspi_mem=qspi)
    assert pc1 == 0x2000_0004, f"QSPI entry fail: 0x{pc1:08X}"
    assert tx1 == b"TJS20K\r\nBOOT\r\n", f"QSPI UART fail: {tx1}"
    assert r1[0x4000_000C] == 0x2000_0008 and r1[0x4000_0008] == 0x0203
    assert bytes(sd1[0:12]) == bytes(qspi[0x100:0x10C])
    print("  [PASS] Path 1 (QSPI 'TJS0' -> DMA-L Ch0 -> SDRAM + Core 1 Launch): 100% EXACT!")

    # Verify Path 2: UART0 Binary Loader (Button S2 held)
    payload = bytes([0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x2A])
    pkt = b"TJ" + struct.pack("<IIII", 0x2000_0100, len(payload), 0x2000_0100, 0x2000_0200) + payload
    pc2, tx2, r2, sd2 = sim_bootrom(code_bytes, btn_s2=True, qspi_mem=qspi, uart_rx_bytes=pkt)
    assert pc2 == 0x2000_0100, f"UART entry fail: 0x{pc2:08X}"
    assert tx2 == b"TJS20K\r\nUART\r\nGO\r\n", f"UART log fail: {tx2}"
    assert r2[0x4000_000C] == 0x2000_0200 and r2[0x4000_0008] == 0x0203
    assert bytes(sd2[0x100:0x100+len(payload)]) == payload
    print("  [PASS] Path 2 (UART0 'TJ' Loader -> SDRAM + Core 1 Launch): 100% EXACT!")

    # Verify Path 3: an image for another ISA version is not started; the UART0 loader takes over
    for ver in (b"\x00\x05", b"\x01\x06"):
        old = bytearray(qspi)
        old[6:8] = ver
        pc3, tx3, r3, sd3 = sim_bootrom(code_bytes, btn_s2=False, qspi_mem=old, uart_rx_bytes=pkt)
        assert pc3 == 0x2000_0100 and tx3 == b"TJS20K\r\nVER?\r\nUART\r\nGO\r\n", f"version check fail: 0x{pc3:08X} {tx3}"
    print("  [PASS] Path 3 (QSPI image for another ISA version -> UART0 Loader): 100% EXACT!")

if __name__ == "__main__":
    main()
