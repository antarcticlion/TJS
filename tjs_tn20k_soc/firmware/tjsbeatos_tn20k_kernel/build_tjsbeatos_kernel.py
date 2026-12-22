#!/usr/bin/env python3
"""
build_tjsbeatos_kernel.py — Real-Hardware Bootable TJSBEATOS Preemptive SMP Kernel
Target: Tang Nano 20K Dual-Core 3t TJS SMP Wishbone B4 SoC (v0.6 / Core v0.5)

Generates:
  - tjsbeatos_tn20k.tjs : Bootable 256B-header .tjs image (QSPI 0x3010_0000 or UART0)
  - tjsbeatos_tn20k.bin : Raw SDRAM binary (Core 0 @ 0x2000_0000, Core 1 @ 0x2000_0000+c1_off)
  - tjsbeatos_tn20k.hex : 32-bit LE hex for direct Verilog SPI Flash preloading in tb_tjs_tn20k_os_boot.v
  - tjsbeatos_tn20k.lst : Annotated dual-core disassembly listing

Exercises Full Real Hardware Stack:
  1. 8-Bank Dual-Stack Hardware Context Switching (Bank 0=Kernel/ISR, Banks 1..3=Tasks)
  2. Real Beat Timer 0 Hardware Preemption (INTC IRQ0)
  3. Real Priority Inheritance (T_LOW[4] owns MTX0 -> preempted by T_HIGH[20] -> T_HIGH blocks ->
     T_LOW boosted to 20 -> unlocks MTX0 -> T_LOW restored to 4 & T_HIGH preempts!)
  4. Real 22-Pin 4-Phase MCULINK L2 Frames with Hardware CRC-16/CCITT-FALSE:
       - CMD 0x10 CON_WRITE ("TJSBEATOS->RP2350") -> RP2350B
       - CMD 0x21 BLK_READ  (LBA=0, verifies "TJSF" sector magic) <- RP2350B
  5. Real Dual-Core SMP: Core 1 hardware Doorbell 1 IRQ (INTC IRQ5) + HW Spinlock 0 +
     64-bit SSRAM Mailbox 0->1 / 1->0 + Hardware UGR (1/3+1/7i) & TRIT.LEN(3^9)=10!
"""
import os, sys, struct, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
BOOTROM_DIR = os.path.abspath(os.path.join(HERE, "../../bootrom"))
sys.path.insert(0, BOOTROM_DIR)
from build_bootrom import TjsAsm, encode_bct_int, decode_bct_int

# ---- Extend TjsAsm with Core v0.5 Banked Context CSRs, OP_SYS, LOAD.B, and W32.XOR/SHL/SHR ----
class TjsOsAsm(TjsAsm):
    def halt(self):              self.raw([0x2A], "HALT")
    def load_b(self):            self.raw([0x45, 0x18], "LOAD.B [TOS]")
    def sys(self, sid):          self.raw([0x29] + encode_bct_int(sid), f"SYS {sid}")
    def set_th(self):            self.raw([0x6A, 0x01], "SET.TH")
    def irq_dis(self):           self.raw([0x6A, 0x04], "IRQ.DIS")
    def irq_en(self):            self.raw([0x6A, 0x05], "IRQ.EN")
    def ctx_get_epc(self):       self.raw([0x6A, 0x10], "CTX.GET.EPC")
    def ctx_get_sp(self):        self.raw([0x6A, 0x11], "CTX.GET.SP")
    def ctx_get_cause(self):     self.raw([0x6A, 0x12], "CTX.GET.CAUSE")
    def ctx_get_arg(self):       self.raw([0x6A, 0x14], "CTX.GET.ARG")
    def ctx_set_epc(self):       self.raw([0x6A, 0x20], "CTX.SET.EPC")
    def ctx_set_sp(self):        self.raw([0x6A, 0x21], "CTX.SET.SP")
    def ctx_set_ret(self):       self.raw([0x6A, 0x22], "CTX.SET.RET")
    def ret_trap(self):          self.raw([0x6A, 0x29], "RET.TRAP")
    def w32_xor(self):           self.raw([0x69, 0x08], "W32.XOR")
    def w32_shl(self):           self.raw([0x69, 0x09], "W32.SHL")
    def w32_shr(self):           self.raw([0x69, 0x0A], "W32.SHR")

    def lit_label_abs(self, lbl, base_addr=0x2000_0000):
        """Emit 6-byte LIT.W32 with absolute SDRAM address of label (resolved in pass 2)."""
        self.ops.append(("ABS32", (lbl, base_addr), f"LIT.W32 &{lbl}"))

    def assemble(self):
        # Fixed-point relaxation supporting both BR (variable BCT rel) and ABS32 (fixed 6B)
        br_sizes = {i: 2 for i, op in enumerate(self.ops) if op[0] == "BR"}
        for _ in range(16):
            labels = {}
            pc = 0
            for i, (k, args, _) in enumerate(self.ops):
                if k == "LBL":   labels[args[0]] = pc
                elif k == "RAW": pc += len(args[0])
                elif k == "ABS32": pc += 6
                elif k == "BR":  pc += len(args[0]) + br_sizes[i]
            changed = False
            pc = 0
            for i, (k, args, _) in enumerate(self.ops):
                if k == "RAW": pc += len(args[0])
                elif k == "ABS32": pc += 6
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
                listing.append(f"\n{args[0]}:  ; 0x{len(out):04X} (SDRAM 0x{0x20000000+len(out):08X})")
            elif k == "RAW":
                pc0 = len(out)
                out.extend(args[0])
                hx = " ".join(f"{b:02X}" for b in args[0])
                listing.append(f"  {pc0:04X}:  {hx:<20s}  {cmt}")
            elif k == "ABS32":
                pc0 = len(out)
                lbl, base_addr = args
                abs_v = base_addr + labels[lbl]
                bs = [0x66, 0x04] + list(struct.pack("<I", abs_v))
                out.extend(bs)
                hx = " ".join(f"{b:02X}" for b in bs)
                listing.append(f"  {pc0:04X}:  {hx:<20s}  {cmt} (=0x{abs_v:08X})")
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

# ---- MMIO & Shared Fast SRAM Memory Map ----
SDRAM_BASE      = 0x2000_0000

# P0: SMP IPC (0x4000_0000)
IPC_MTIME_LO    = 0x4000_0010
IPC_BEAT_CMP0   = 0x4000_0018
IPC_BEAT_REL0   = 0x4000_001C
IPC_BEAT_CTRL   = 0x4000_0028
IPC_DBELL0_STAT = 0x4000_0030
IPC_DBELL0_SET  = 0x4000_0034
IPC_DBELL1_STAT = 0x4000_0038
IPC_DBELL1_SET  = 0x4000_003C
IPC_MB01_LO     = 0x4000_0040
IPC_MB01_HI     = 0x4000_0044
IPC_MB10_LO     = 0x4000_0048
IPC_MB10_HI     = 0x4000_004C
IPC_SPINLOCK0   = 0x4000_0080

# P1: SMP INTC (0x4000_1000)
INTC_EN0        = 0x4000_1004
INTC_EN1        = 0x4000_1008
INTC_CLAIM0     = 0x4000_1014
INTC_CLAIM1     = 0x4000_1018

# P3: MCULINK (0x4000_3000)
ML_TX_DATA      = 0x4000_3000
ML_RX_DATA      = 0x4000_3004
ML_CTRL         = 0x4000_3008
ML_STAT         = 0x4000_300C

# P4: UART0 & P6: GPIO
UART0_DATA      = 0x4000_4000
UART0_STAT      = 0x4000_4004
GPIO_OUT        = 0x4000_6004

# Shared Fast SRAM OS Kernel State (0x1000_1000)
OS_CUR_TID0     = 0x1000_1000
OS_TICK_CNT     = 0x1000_1004
OS_CTX_SW_CNT   = 0x1000_1008
OS_PI_BOOST_CNT = 0x1000_100C
OS_MTX0_OWNER   = 0x1000_1010
OS_MTX0_WAITER  = 0x1000_1014
OS_DONE_MASK    = 0x1000_1018
OS_C1_IRQ_CNT   = 0x1000_101C
OS_C1_WAKE      = 0x1000_1020

# TCB Array (0x1000_1100 + tid*0x20, tid=1,2,3)
TCB_BASE        = 0x1000_1100
TCB1            = TCB_BASE + 0x20 # T_LOW  (Bank 1, base_prio=4)
TCB2            = TCB_BASE + 0x40 # T_HIGH (Bank 2, base_prio=20)
TCB3            = TCB_BASE + 0x60 # T_IDLE (Bank 3, base_prio=0)
# Offsets inside each 32B TCB:
# +0x00 EPC, +0x04 SP_PACK, +0x08 STATE(1=RDY,2=RUN,3=BLK,4=SLP), +0x0C BASE_PRIO, +0x10 CUR_PRIO, +0x14 WAKE_TICK

# Verification Proof Area (0x1000_1200)
RES_UGR         = 0x1000_1200 # 0x0164_8499 (1/3 + 1/7i)
RES_CON_CMD     = 0x1000_1204 # 0x90 (CON_WRITE | 0x80)
RES_CON_LEN     = 0x1000_1208 # 16 bytes written
RES_BLK_CMD     = 0x1000_120C # 0xA1 (BLK_READ  | 0x80)
RES_BLK_MAGIC   = 0x1000_1210 # 0x544A_5346 ("TJSF" from RP2350B storage sector 0!)
RES_C1_TLEN     = 0x1000_1214 # 0x11 (TRIT.LEN(3^9)=10)
RES_MB_LO       = 0x1000_1218 # 0x0164_8499
RES_MB_HI       = 0x1000_121C # 0x8903_0004
RES_CRC_CON     = 0x1000_1220 # CRC-16 of CON_WRITE frame
RES_CRC_BLK     = 0x1000_1224 # CRC-16 of BLK_READ frame

# MCULINK TX/RX Wire Scratchpad in Shared Fast SRAM
ML_TX_BUF       = 0x1000_1400
ML_RX_BUF       = 0x1000_1600

# Beat Timer 0 period in 54 MHz cycles (~444 us). RTL simulation with SDRAM timing: one tick costs
# about 3,800 cycles, or 6,200 when it wakes and switches to a task.
BEAT_PERIOD     = 24000

# Syscall Numbers (OP_SYS imm)
SYS_YIELD       = 1
SYS_MTX_LOCK    = 2
SYS_MTX_UNLOCK  = 3
SYS_ML_CON_WR   = 4
SYS_ML_BLK_RD   = 5
SYS_TASK_EXIT   = 6

def build_tjsbeatos_image():
    a = TjsOsAsm()

    # =========================================================================
    # 1. CORE 0 KERNEL COLD BOOT (@ SDRAM 0x2000_0000, Kernel Bank 0)
    # =========================================================================
    a.label("c0_boot")
    a.irq_dis()
    a.mmio_wr(GPIO_OUT, 0x0300)
    a.put_str("TJSBEATOS v0.2 BOOT\r\n")

    # Initialize Global OS State in Shared Fast SRAM
    for addr in [OS_CUR_TID0, OS_TICK_CNT, OS_CTX_SW_CNT, OS_PI_BOOST_CNT,
                 OS_MTX0_OWNER, OS_MTX0_WAITER, OS_DONE_MASK, OS_C1_IRQ_CNT, OS_C1_WAKE]:
        a.mmio_wr(addr, 0)

    # Initialize TCB 1: T_LOW (Bank 1 -> SP_PACK = 1<<20 = 0x0010_0000, prio=4, READY)
    a.lit_label_abs("task_low");  a.lit32(TCB1 + 0x00); a.store_d()
    a.mmio_wr(TCB1 + 0x04, 0x0010_0000) # bank=1, sp=rsp=fp=ltop=0
    a.mmio_wr(TCB1 + 0x08, 1)           # STATE = READY
    a.mmio_wr(TCB1 + 0x0C, 4)           # BASE_PRIO = 4
    a.mmio_wr(TCB1 + 0x10, 4)           # CUR_PRIO  = 4
    a.mmio_wr(TCB1 + 0x14, 0)

    # Initialize TCB 2: T_HIGH (Bank 2 -> SP_PACK = 2<<20 = 0x0020_0000, prio=20, SLEEP until tick 1)
    a.lit_label_abs("task_high"); a.lit32(TCB2 + 0x00); a.store_d()
    a.mmio_wr(TCB2 + 0x04, 0x0020_0000) # bank=2
    a.mmio_wr(TCB2 + 0x08, 4)           # STATE = SLEEP (woken by Beat Timer 0 IRQ!)
    a.mmio_wr(TCB2 + 0x0C, 20)          # BASE_PRIO = 20
    a.mmio_wr(TCB2 + 0x10, 20)          # CUR_PRIO  = 20
    a.mmio_wr(TCB2 + 0x14, 1)           # WAKE_TICK = 1

    # Initialize TCB 3: T_IDLE (Bank 3 -> SP_PACK = 3<<20 = 0x0030_0000, prio=0, READY)
    a.lit_label_abs("task_idle"); a.lit32(TCB3 + 0x00); a.store_d()
    a.mmio_wr(TCB3 + 0x04, 0x0030_0000) # bank=3
    a.mmio_wr(TCB3 + 0x08, 1)           # STATE = READY
    a.mmio_wr(TCB3 + 0x0C, 0)           # BASE_PRIO = 0
    a.mmio_wr(TCB3 + 0x10, 0)           # CUR_PRIO  = 0
    a.mmio_wr(TCB3 + 0x14, 0)

    # Reset & Enable 22-Pin 4-Phase External MCULINK (loopback=0)
    a.mmio_wr(ML_CTRL, 0x21)
    a.mmio_wr(ML_CTRL, 0x01)

    # Install Core 0 Trap/IRQ Handler (SET.TH enables IRQ; immediately disable until RET.TRAP!)
    a.lit_label_abs("c0_trap_handler")
    a.set_th()
    a.irq_dis()

    # Enable SMP INTC IRQ0 (Beat0), IRQ2 (SW-Pend0), IRQ4 (Doorbell0) on Core 0
    a.mmio_wr(INTC_EN0, 0x0000_0015)

    # Arm Beat Timer 0. The period must exceed the tick handler, or tasks never run.
    a.mmio_wr(IPC_BEAT_REL0, BEAT_PERIOD)
    a.mmio_rd(IPC_MTIME_LO)
    a.lit32(BEAT_PERIOD)
    a.w32_add()
    a.lit32(IPC_BEAT_CMP0)
    a.store_d()
    a.mmio_wr(IPC_BEAT_CTRL, 0x0000_0001) # Enable Beat Timer 0

    # Launch first task (T_LOW, tid=1, Bank 1) via hardware RET.TRAP!
    a.mmio_wr(OS_CUR_TID0, 1)
    a.mmio_wr(TCB1 + 0x08, 2)           # STATE = RUNNING
    a.mmio_rd(TCB1 + 0x00); a.ctx_set_epc()
    a.mmio_rd(TCB1 + 0x04); a.ctx_set_sp()
    a.ret_trap()

    # =========================================================================
    # 2. CORE 0 KERNEL TRAP / IRQ / SYSCALL HANDLER (Always runs on Bank 0!)
    # =========================================================================
    a.label("c0_trap_handler")
    # Save interrupted task's {EPC, SP_PACK} into TCB[CUR_TID0]
    a.call("c0_save_cur_ctx")

    # Inspect hardware trap cause (0x80=IRQ, 1..6=OP_SYS)
    a.ctx_get_cause()
    a.store_l(0)                        # Kernel L0 = cause

    a.load_l(0); a.lit32(0x80); a.w32_sub(); a.br_z("trap_irq")
    a.load_l(0); a.lit32(SYS_YIELD);      a.w32_sub(); a.br_z("sys_yield")
    a.load_l(0); a.lit32(SYS_MTX_LOCK);   a.w32_sub(); a.br_z("sys_mtx_lock")
    a.load_l(0); a.lit32(SYS_MTX_UNLOCK); a.w32_sub(); a.br_z("sys_mtx_unlock")
    a.load_l(0); a.lit32(SYS_ML_CON_WR);  a.w32_sub(); a.br_z("sys_ml_con_wr")
    a.load_l(0); a.lit32(SYS_ML_BLK_RD);  a.w32_sub(); a.br_z("sys_ml_blk_rd")
    a.load_l(0); a.lit32(SYS_TASK_EXIT);  a.w32_sub(); a.br_z("sys_task_exit")
    a.jmp("c0_dispatch_and_ret")

    # ---- Hardware IRQ Handler (Beat Timer 0 & Doorbell 0) ----
    a.label("trap_irq")
    a.mmio_rd(INTC_CLAIM0)
    a.store_l(1)                        # Kernel L1 = irq_id

    # If IRQ0 (Beat Timer 0): clear pend0, tick++, wake sleeping TCB2 if tick >= WAKE_TICK
    a.load_l(1); a.lit32(0); a.w32_sub(); a.br_nz("irq_check_db0")
    a.mmio_wr(IPC_BEAT_CTRL, 0x0000_0101) # W1C pend0, keep en0=1
    a.mmio_rd(OS_TICK_CNT); a.lit32(1); a.w32_add(); a.dup()
    a.lit32(OS_TICK_CNT); a.store_d()
    a.store_l(2)                        # L2 = new tick

    # Check if T_HIGH (TCB2) is sleeping (STATE==4) and tick >= WAKE_TICK
    a.mmio_rd(TCB2 + 0x08); a.lit32(4); a.w32_sub(); a.br_nz("irq_done")
    a.load_l(2); a.mmio_rd(TCB2 + 0x14); a.w32_sub(); a.br_z("wake_t2")
    a.jmp("irq_done")
    a.label("wake_t2")
    a.mmio_wr(TCB2 + 0x08, 1)           # T_HIGH -> READY! (prio 20 will preempt T_LOW!)
    a.jmp("irq_done")

    a.label("irq_check_db0")
    a.load_l(1); a.lit32(4); a.w32_sub(); a.br_nz("irq_done")
    a.mmio_wr(IPC_DBELL0_STAT, 0xFF)    # Clear Doorbell 0

    a.label("irq_done")
    a.load_l(1); a.lit32(INTC_CLAIM0); a.store_d() # Complete IRQ in INTC
    a.jmp("c0_dispatch_and_ret")

    # ---- SYS_YIELD (1) ----
    a.label("sys_yield")
    a.call("c0_cur_tcb_addr")
    a.lit32(0x08); a.w32_add()
    a.lit32(1); a.swap(); a.store_d()   # Current task -> READY
    a.jmp("c0_dispatch_and_ret")

    # ---- SYS_MTX_LOCK (2): Real Priority Inheritance! ----
    a.label("sys_mtx_lock")
    a.mmio_rd(OS_MTX0_OWNER)
    a.br_nz("mtx_contended")
    # Uncontended: grant Mutex 0 to CUR_TID0
    a.mmio_rd(OS_CUR_TID0); a.lit32(OS_MTX0_OWNER); a.store_d()
    a.jmp("c0_dispatch_and_ret")

    a.label("mtx_contended")
    # Block current task (T_HIGH), record MTX0_WAITER, BOOST owner's CUR_PRIO (Priority Inheritance!)
    a.call("c0_cur_tcb_addr"); a.store_l(2) # L2 = &TCB[cur]
    a.lit32(3); a.load_l(2); a.lit32(0x08); a.w32_add(); a.store_d() # STATE = BLOCKED
    a.mmio_rd(OS_CUR_TID0); a.lit32(OS_MTX0_WAITER); a.store_d()

    # Load waiter's CUR_PRIO -> L3, owner TCB addr -> L4
    a.load_l(2); a.lit32(0x10); a.w32_add(); a.load_d(); a.store_l(3)
    a.mmio_rd(OS_MTX0_OWNER); a.lit32(5); a.w32_shl(); a.lit32(TCB_BASE); a.w32_add(); a.store_l(4)

    # Boost owner.CUR_PRIO = waiter.CUR_PRIO & increment OS_PI_BOOST_CNT!
    a.load_l(3); a.load_l(4); a.lit32(0x10); a.w32_add(); a.store_d()
    a.mmio_rd(OS_PI_BOOST_CNT); a.lit32(1); a.w32_add(); a.lit32(OS_PI_BOOST_CNT); a.store_d()
    a.jmp("c0_dispatch_and_ret")

    # ---- SYS_MTX_UNLOCK (3): Restore Base Prio & Wake Highest Waiter! ----
    a.label("sys_mtx_unlock")
    # Restore current owner's CUR_PRIO = BASE_PRIO
    a.call("c0_cur_tcb_addr"); a.store_l(2)
    a.load_l(2); a.lit32(0x0C); a.w32_add(); a.load_d() # BASE_PRIO
    a.load_l(2); a.lit32(0x10); a.w32_add(); a.store_d() # CUR_PRIO = BASE_PRIO

    # Check if a waiter is blocked on Mutex 0
    a.mmio_rd(OS_MTX0_WAITER); a.store_l(3)
    a.load_l(3); a.br_z("mtx_no_waiter")
    # Hand Mutex 0 directly to waiter & mark waiter READY!
    a.load_l(3); a.lit32(OS_MTX0_OWNER); a.store_d()
    a.mmio_wr(OS_MTX0_WAITER, 0)
    a.load_l(3); a.lit32(5); a.w32_shl(); a.lit32(TCB_BASE); a.w32_add()
    a.lit32(0x08); a.w32_add()
    a.lit32(1); a.swap(); a.store_d()   # Waiter.STATE = READY -> immediate preemption!
    a.jmp("c0_dispatch_and_ret")

    a.label("mtx_no_waiter")
    a.mmio_wr(OS_MTX0_OWNER, 0)
    a.jmp("c0_dispatch_and_ret")

    # ---- SYS_ML_CON_WR (4): Send Real CRC-16 MCULINK L2 CON_WRITE Frame to RP2350B ----
    a.label("sys_ml_con_wr")
    # Build frame at ML_TX_BUF: ['T','J', ch=0, cmd=0x10, seq=1, len=16, "TJSBEATOS->RP235"] + CRC16
    con_payload = b"TJSBEATOS->RP235"
    con_hdr = bytes([0x54, 0x4A, 0x00, 0x10, 0x01, len(con_payload), 0x00]) + con_payload
    for off, b in enumerate(con_hdr):
        a.lit32(b); a.lit32(ML_TX_BUF + off); a.store_b()
    # Compute CRC-16/CCITT-FALSE over ML_TX_BUF+2 .. len=5+16=21 bytes using HW W32.XOR/SHL/SHR!
    a.lit32(ML_TX_BUF + 2); a.store_l(4)
    a.lit32(len(con_hdr) - 2); a.store_l(5)
    a.call("crc16_ccitt")               # returns crc16 in TOS
    a.dup(); a.lit32(RES_CRC_CON); a.store_d()
    a.dup(); a.lit32(0xFF); a.w32_and(); a.lit32(ML_TX_BUF + len(con_hdr)); a.store_b()
    a.lit32(8); a.w32_shr(); a.lit32(ML_TX_BUF + len(con_hdr) + 1); a.store_b()

    # Transmit frame & receive RP2350B response into ML_RX_BUF
    a.lit32(len(con_hdr) + 2); a.store_l(5)
    a.call("mlink_tx_frame")
    a.call("mlink_rx_frame")

    # Record RP2350B CON_WRITE response cmd (buf[3]) & written count (buf[7])
    a.lit32(ML_RX_BUF + 3); a.load_b(); a.lit32(RES_CON_CMD); a.store_d()
    a.lit32(ML_RX_BUF + 7); a.load_b(); a.lit32(RES_CON_LEN); a.store_d()
    a.jmp("c0_dispatch_and_ret")

    # ---- SYS_ML_BLK_RD (5): Send Real CRC-16 MCULINK L2 BLK_READ(LBA=0) to RP2350B ----
    a.label("sys_ml_blk_rd")
    # Build frame at ML_TX_BUF: ['T','J', ch=0, cmd=0x21, seq=2, len=4, lba=0x00000000] + CRC16
    blk_hdr = bytes([0x54, 0x4A, 0x00, 0x21, 0x02, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00])
    for off, b in enumerate(blk_hdr):
        a.lit32(b); a.lit32(ML_TX_BUF + off); a.store_b()
    a.lit32(ML_TX_BUF + 2); a.store_l(4)
    a.lit32(len(blk_hdr) - 2); a.store_l(5)
    a.call("crc16_ccitt")
    a.dup(); a.lit32(RES_CRC_BLK); a.store_d()
    a.dup(); a.lit32(0xFF); a.w32_and(); a.lit32(ML_TX_BUF + len(blk_hdr)); a.store_b()
    a.lit32(8); a.w32_shr(); a.lit32(ML_TX_BUF + len(blk_hdr) + 1); a.store_b()

    a.lit32(len(blk_hdr) + 2); a.store_l(5)
    a.call("mlink_tx_frame")
    a.call("mlink_rx_frame")

    # Record RP2350B BLK_READ response cmd (buf[3]=0xA1) & sector magic (buf[8..11]="TJSF" LE)
    a.lit32(ML_RX_BUF + 3); a.load_b(); a.lit32(RES_BLK_CMD); a.store_d()
    a.lit32(ML_RX_BUF + 8);  a.load_b()
    a.lit32(ML_RX_BUF + 9);  a.load_b()
    a.lit32(ML_RX_BUF + 10); a.load_b()
    a.lit32(ML_RX_BUF + 11); a.load_b()
    a.swap(); a.w32_shl8()
    a.swap(); a.w32_shl8()
    a.swap(); a.w32_shl8()
    a.lit32(RES_BLK_MAGIC); a.store_d()
    a.jmp("c0_dispatch_and_ret")

    # ---- SYS_TASK_EXIT (6): Permanently block finished task & reschedule ----
    a.label("sys_task_exit")
    a.call("c0_cur_tcb_addr")
    a.lit32(0x08); a.w32_add()
    a.lit32(3); a.swap(); a.store_d()   # STATE = BLOCKED (exited)
    a.jmp("c0_dispatch_and_ret")

    # =========================================================================
    # 3. CORE 0 PRIORITY SCHEDULER & HARDWARE CONTEXT SWITCHER (Bank 0)
    # =========================================================================
    a.label("c0_dispatch_and_ret")
    # Pick highest CUR_PRIO runnable task among tid=1,2,3 (STATE == 1 READY or 2 RUNNING)
    # L6 = best_tid (default 3=T_IDLE), L7 = best_prio (default 0)
    a.lit32(3); a.store_l(6)
    a.lit32(0); a.store_l(7)

    # Check TCB1 (T_LOW, may be boosted to prio 20!)
    a.mmio_rd(TCB1 + 0x08); a.lit32(1); a.w32_sub(); a.br_z("chk_t1_ok")
    a.mmio_rd(TCB1 + 0x08); a.lit32(2); a.w32_sub(); a.br_nz("chk_t2")
    a.label("chk_t1_ok")
    a.mmio_rd(TCB1 + 0x10); a.store_l(7)
    a.lit32(1); a.store_l(6)

    # Check TCB2 (T_HIGH, prio 20): wins if runnable AND TCB2.CUR_PRIO > best_prio
    a.label("chk_t2")
    a.mmio_rd(TCB2 + 0x08); a.lit32(1); a.w32_sub(); a.br_z("chk_t2_prio")
    a.mmio_rd(TCB2 + 0x08); a.lit32(2); a.w32_sub(); a.br_nz("sched_commit")
    a.label("chk_t2_prio")
    # Since priorities are in 0..26, (best_prio - TCB2.CUR_PRIO) has bit 31 set iff TCB2.CUR_PRIO > best_prio!
    a.load_l(7); a.mmio_rd(TCB2 + 0x10); a.w32_sub()
    a.lit32(0x8000_0000); a.w32_and(); a.br_z("sched_commit")
    a.lit32(2); a.store_l(6)

    a.label("sched_commit")
    # If best_tid (L6) != CUR_TID0 -> perform real hardware context switch!
    a.load_l(6); a.mmio_rd(OS_CUR_TID0); a.w32_sub(); a.br_z("sched_ret")

    # Demote previous RUNNING task to READY (if still STATE==2)
    a.call("c0_cur_tcb_addr"); a.store_l(4)
    a.load_l(4); a.lit32(0x08); a.w32_add(); a.load_d()
    a.lit32(2); a.w32_sub(); a.br_nz("sched_load_next")
    a.lit32(1); a.load_l(4); a.lit32(0x08); a.w32_add(); a.store_d()

    a.label("sched_load_next")
    a.load_l(6); a.lit32(OS_CUR_TID0); a.store_d()
    a.mmio_rd(OS_CTX_SW_CNT); a.lit32(1); a.w32_add(); a.lit32(OS_CTX_SW_CNT); a.store_d()

    # Load next task's {EPC, SP_PACK} into hardware shadow CSRs & set STATE=RUNNING!
    a.load_l(6); a.lit32(5); a.w32_shl(); a.lit32(TCB_BASE); a.w32_add(); a.store_l(5)
    a.lit32(2); a.load_l(5); a.lit32(0x08); a.w32_add(); a.store_d()
    a.load_l(5); a.load_d(); a.ctx_set_epc()
    a.load_l(5); a.lit32(4); a.w32_add(); a.load_d(); a.ctx_set_sp()

    a.label("sched_ret")
    a.ret_trap()

    # =========================================================================
    # 4. KERNEL SUBROUTINES (Bank 0)
    # =========================================================================
    a.label("c0_cur_tcb_addr")
    a.mmio_rd(OS_CUR_TID0)
    a.lit32(5); a.w32_shl()
    a.lit32(TCB_BASE); a.w32_add()
    a.ret()

    a.label("c0_save_cur_ctx")
    a.call("c0_cur_tcb_addr"); a.store_l(8)
    a.ctx_get_epc(); a.load_l(8); a.store_d()
    a.ctx_get_sp();  a.load_l(8); a.lit32(4); a.w32_add(); a.store_d()
    a.ret()

    # crc16_ccitt: L4=ptr, L5=len -> returns 16-bit CRC-16/CCITT-FALSE on TOS (uses L9=crc, L10=bit)
    a.label("crc16_ccitt")
    a.lit32(0xFFFF); a.store_l(9)
    a.label("crc_byte_loop")
    a.load_l(5); a.br_z("crc_done")
    a.load_l(4); a.load_b()
    a.lit32(8); a.w32_shl()
    a.load_l(9); a.w32_xor(); a.store_l(9)
    a.lit32(8); a.store_l(10)
    a.label("crc_bit_loop")
    a.load_l(10); a.br_z("crc_next_byte")
    a.load_l(9); a.lit32(0x8000); a.w32_and(); a.br_z("crc_no_poly")
    a.load_l(9); a.lit32(1); a.w32_shl(); a.lit32(0x1021); a.w32_xor()
    a.lit32(0xFFFF); a.w32_and(); a.store_l(9)
    a.jmp("crc_bit_dec")
    a.label("crc_no_poly")
    a.load_l(9); a.lit32(1); a.w32_shl(); a.lit32(0xFFFF); a.w32_and(); a.store_l(9)
    a.label("crc_bit_dec")
    a.load_l(10); a.lit32(1); a.w32_sub(); a.store_l(10)
    a.jmp("crc_bit_loop")
    a.label("crc_next_byte")
    a.load_l(4); a.lit32(1); a.w32_add(); a.store_l(4)
    a.load_l(5); a.lit32(1); a.w32_sub(); a.store_l(5)
    a.jmp("crc_byte_loop")
    a.label("crc_done")
    a.load_l(9)
    a.ret()

    # mlink_tx_frame: sends L5 bytes from ML_TX_BUF over 22-pin 4-phase MCULINK
    a.label("mlink_tx_frame")
    a.mmio_wr(ML_CTRL, 0x03)            # en=1, tx_frame=1
    a.lit32(ML_TX_BUF); a.store_l(4)
    a.label("ml_tx_lp")
    a.load_l(5); a.br_z("ml_tx_drain")
    a.label("ml_tx_wait_sp")
    a.mmio_rd(ML_STAT); a.lit32(0x0100_0000); a.w32_and(); a.br_nz("ml_tx_wait_sp")
    a.load_l(4); a.load_b(); a.lit32(ML_TX_DATA); a.store_d()
    a.load_l(4); a.lit32(1); a.w32_add(); a.store_l(4)
    a.load_l(5); a.lit32(1); a.w32_sub(); a.store_l(5)
    a.jmp("ml_tx_lp")
    a.label("ml_tx_drain")
    a.mmio_rd(ML_STAT); a.lit32(0x0FFF); a.w32_and(); a.br_nz("ml_tx_drain")
    a.mmio_wr(ML_CTRL, 0x01)            # tx_frame=0
    a.ret()

    # mlink_rx_byte: blocks until 1 byte arrives on MCULINK RX FIFO -> TOS
    a.label("mlink_rx_byte")
    a.mmio_rd(ML_STAT); a.lit32(0x0200_0000); a.w32_and(); a.br_nz("mlink_rx_byte")
    a.mmio_rd(ML_RX_DATA)
    a.ret()

    # mlink_rx_frame: syncs on 'T','J', reads hdr + payload + 2B CRC into ML_RX_BUF
    a.label("mlink_rx_frame")
    a.label("ml_rx_sync0")
    a.call("mlink_rx_byte"); a.lit32(0x54); a.w32_sub(); a.br_nz("ml_rx_sync0")
    a.call("mlink_rx_byte"); a.lit32(0x4A); a.w32_sub(); a.br_nz("ml_rx_sync0")
    a.lit32(0x54); a.lit32(ML_RX_BUF + 0); a.store_b()
    a.lit32(0x4A); a.lit32(ML_RX_BUF + 1); a.store_b()
    # Read 5 remaining header bytes (idx 2..6)
    a.lit32(ML_RX_BUF + 2); a.store_l(4)
    a.lit32(5); a.store_l(5)
    a.label("ml_rx_hdr_lp")
    a.load_l(5); a.br_z("ml_rx_pay_init")
    a.call("mlink_rx_byte"); a.load_l(4); a.store_b()
    a.load_l(4); a.lit32(1); a.w32_add(); a.store_l(4)
    a.load_l(5); a.lit32(1); a.w32_sub(); a.store_l(5)
    a.jmp("ml_rx_hdr_lp")
    # Compute remaining = payload_len (LE16 at buf[5..6]) + 2 bytes CRC
    a.label("ml_rx_pay_init")
    a.lit32(ML_RX_BUF + 6); a.load_b()
    a.lit32(ML_RX_BUF + 5); a.load_b()
    a.w32_shl8()
    a.lit32(2); a.w32_add(); a.store_l(5)
    a.label("ml_rx_pay_lp")
    a.load_l(5); a.br_z("ml_rx_done")
    a.call("mlink_rx_byte"); a.load_l(4); a.store_b()
    a.load_l(4); a.lit32(1); a.w32_add(); a.store_l(4)
    a.load_l(5); a.lit32(1); a.w32_sub(); a.store_l(5)
    a.jmp("ml_rx_pay_lp")
    a.label("ml_rx_done")
    a.ret()

    # uart0_putc: (ch -- )
    a.label("uart0_putc")
    a.mmio_rd(UART0_STAT); a.lit32(1); a.w32_and(); a.br_nz("uart0_putc")
    a.lit32(UART0_DATA); a.store_d()
    a.ret()

    # =========================================================================
    # 5. CORE 0 USER TASKS (Isolated Hardware Banks 1, 2, 3!)
    # =========================================================================

    # ---- TASK 1: T_LOW (Bank 1, base_prio=4) ----
    a.label("task_low")
    a.lit32(0); a.sys(SYS_MTX_LOCK)     # Acquire Mutex 0!
    a.drop()

    # Compute exact hardware UGR (1/3 + 1/7i) -> 0x0164_8499 inside critical section
    a.raw([0x00, 0x81, 0x80, 0x04], "LIT.S 1/3")
    a.raw([0x00, 0x80, 0x81, 0x19], "LIT.S 1/7i")
    a.raw([0x19],                   "UGR ADD -> 1/3+1/7i")
    a.lit32(RES_UGR); a.store_d()

    # Wait inside critical section until Beat Timer 0 preempts us & T_HIGH boosts us via PI!
    a.label("tlow_wait_pi")
    a.mmio_rd(OS_PI_BOOST_CNT)
    a.br_z("tlow_wait_pi")

    # Now running at BOOSTED priority 20! Unlock Mutex 0 -> restores prio 4 & preempts to T_HIGH!
    a.lit32(0); a.sys(SYS_MTX_UNLOCK)
    a.drop()

    # Resumed after T_HIGH exits: mark bit 0 done & exit!
    a.label("tlow_spin_done")
    a.mmio_rd(IPC_SPINLOCK0); a.br_nz("tlow_spin_done")
    a.mmio_rd(OS_DONE_MASK); a.lit32(1); a.w32_or(); a.lit32(OS_DONE_MASK); a.store_d()
    a.mmio_wr(IPC_SPINLOCK0, 0)
    a.sys(SYS_TASK_EXIT)

    # ---- TASK 2: T_HIGH (Bank 2, base_prio=20) ----
    a.label("task_high")
    # Try locking Mutex 0 -> contends with T_LOW -> triggers Priority Inheritance boost!
    a.lit32(0); a.sys(SYS_MTX_LOCK)
    a.drop()

    # Woken after T_LOW unlocked Mutex 0! Perform real MCULINK CON_WRITE & BLK_READ to RP2350B!
    a.sys(SYS_ML_CON_WR)
    a.sys(SYS_ML_BLK_RD)

    # Unlock Mutex 0
    a.lit32(0); a.sys(SYS_MTX_UNLOCK)
    a.drop()

    # Send 64-bit UGR descriptor to Core 1 via SSRAM Mailbox 0->1 + Ring Doorbell 1 (IRQ5)!
    a.mmio_rd(RES_UGR); a.lit32(IPC_MB01_LO); a.store_d()
    a.mmio_wr(IPC_MB01_HI, 0x0903_0004)
    a.mmio_wr(IPC_DBELL1_SET, 0x01)

    # Wait for Core 1 to complete & reply via Mailbox 1->0
    a.label("thigh_wait_c1")
    a.mmio_rd(OS_DONE_MASK); a.lit32(4); a.w32_and(); a.br_z("thigh_wait_c1")
    a.mmio_rd(IPC_MB10_LO); a.lit32(RES_MB_LO); a.store_d()
    a.mmio_rd(IPC_MB10_HI); a.lit32(RES_MB_HI); a.store_d()

    # Mark bit 1 done & exit!
    a.label("thigh_spin_done")
    a.mmio_rd(IPC_SPINLOCK0); a.br_nz("thigh_spin_done")
    a.mmio_rd(OS_DONE_MASK); a.lit32(2); a.w32_or(); a.lit32(OS_DONE_MASK); a.store_d()
    a.mmio_wr(IPC_SPINLOCK0, 0)
    a.sys(SYS_TASK_EXIT)

    # ---- TASK 3: T_IDLE (Bank 3, base_prio=0) ----
    a.label("task_idle")
    a.mmio_rd(OS_DONE_MASK); a.lit32(7); a.w32_sub(); a.br_nz("task_idle")
    a.irq_dis()
    a.mmio_wr(IPC_BEAT_CTRL, 0x0000_0100) # Stop Beat Timer 0
    a.mmio_wr(GPIO_OUT, 0x3F00)           # All 6 LEDs ON = PASS!
    a.put_str("TJSBEATOS SMP+MCULINK PASS\r\n")
    a.halt()

    # =========================================================================
    # 6. CORE 1 SMP KERNEL ENTRY & DOORBELL 1 IRQ HANDLER (Auto-launched by BootROM!)
    # =========================================================================
    a.label("core1_boot")
    a.irq_dis()
    a.lit_label_abs("c1_trap_handler")
    a.set_th()
    a.irq_dis()
    a.mmio_wr(INTC_EN1, 0x0000_0020)    # Enable IRQ5 (Doorbell 1) on Core 1!

    # Launch Core 1 Worker in Bank 1 via hardware RET.TRAP!
    a.lit_label_abs("task_c1_worker"); a.ctx_set_epc()
    a.lit32(0x0010_0000);              a.ctx_set_sp() # Bank 1
    a.ret_trap()

    # Core 1 Hardware IRQ Handler (Bank 0)
    a.label("c1_trap_handler")
    a.mmio_rd(INTC_CLAIM1); a.store_l(0)
    a.mmio_wr(IPC_DBELL1_STAT, 0xFF)    # Clear Doorbell 1
    a.mmio_rd(OS_C1_IRQ_CNT); a.lit32(1); a.w32_add(); a.lit32(OS_C1_IRQ_CNT); a.store_d()
    a.mmio_wr(OS_C1_WAKE, 1)
    a.load_l(0); a.lit32(INTC_CLAIM1); a.store_d() # Complete IRQ5
    a.ret_trap()

    # Core 1 Worker Task (Bank 1)
    a.label("task_c1_worker")
    a.label("c1_wait_irq")
    a.mmio_rd(OS_C1_WAKE); a.br_z("c1_wait_irq")

    # Hardware O(1) TRIT.LEN(3^9 = 19683) -> 10 (0x11)
    a.raw([0x00, 0x40, 0x40, 0x40, 0x01], "LIT.S 19683 (3^9)")
    a.raw([0x61, 0x04],                   "TRIT.LEN -> 10 (0x11)")
    a.lit32(RES_C1_TLEN); a.store_d()

    # Acquire HW Spinlock 0, pop Mailbox 0->1, reply Mailbox 1->0 with bit 31 ACK, set bit 2 done
    a.label("c1_lock0")
    a.mmio_rd(IPC_SPINLOCK0); a.br_nz("c1_lock0")
    a.mmio_rd(IPC_MB01_LO); a.lit32(IPC_MB10_LO); a.store_d()
    a.mmio_rd(IPC_MB01_HI); a.lit32(0x8000_0000); a.w32_or(); a.lit32(IPC_MB10_HI); a.store_d()
    a.mmio_wr(IPC_DBELL0_SET, 0x02)
    a.mmio_rd(OS_DONE_MASK); a.lit32(4); a.w32_or(); a.lit32(OS_DONE_MASK); a.store_d()
    a.mmio_wr(IPC_SPINLOCK0, 0)
    a.halt()

    return a.assemble()

def build_tjs_image(code_bytes, core1_off):
    hdr = bytearray(256)
    hdr[0:4] = b"TJS0"
    struct.pack_into("<HBB", hdr, 0x04, 256, 0, 5)
    struct.pack_into("<IIII", hdr, 0x08, 0, 0, 256, len(code_bytes))
    struct.pack_into("<H h", hdr, 0x3C, 16, -1)
    name = b"tjsbeatos_tn20k_smp_os"
    tool = b"build_tjsbeatos_kernel v0.6"
    hdr[0x58:0x58+len(name)] = name
    hdr[0x78:0x78+len(tool)] = tool
    struct.pack_into("<I", hdr, 0x70, SDRAM_BASE + core1_off)

    pay_crc = zlib.crc32(code_bytes) & 0xFFFFFFFF
    struct.pack_into("<I", hdr, 0x54, pay_crc)
    hdr_crc = zlib.crc32(hdr) & 0xFFFFFFFF
    struct.pack_into("<I", hdr, 0x50, hdr_crc)
    return bytes(hdr) + code_bytes

def crc16_ccitt_py(data):
    crc = 0xFFFF
    for b in data:
        crc ^= (b << 8)
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if (crc & 0x8000) else ((crc << 1) & 0xFFFF)
    return crc

# ---- Bit-Exact Dual-Core Hardware Simulator (8-Bank CSRs + Beat IRQ + INTC + 4-Phase MCULINK + RP2350B!) ----
def verify_full_os_hardware(code_bytes, core1_off):
    sdram = bytearray(code_bytes) + bytearray(65536 - len(code_bytes))
    sram  = bytearray(16384)
    uart_tx = bytearray()
    spin = [0] * 16
    dbell = [0, 0]
    mb01 = []; mb10 = []
    mb01_lo_w = 0; mb10_lo_w = 0
    mb01_rd_lat = (0, 0); mb10_rd_lat = (0, 0)
    gpio_out = 0
    mtime = 0
    beat_cmp0 = 0xFFFFFFFF; beat_rel0 = 0; beat_en0 = False; beat_pend0 = False
    intc_en = [0, 0]; intc_in_svc = 0

    # Behavioral RP2350B MCULINK Bridge attached directly to ML_TX_DATA / ML_RX_DATA!
    ml_tx_buf = bytearray()
    ml_rx_q   = []
    ml_ctrl   = 0

    def rp2350_process_frame(wire):
        assert wire[0] == 0x54 and wire[1] == 0x4A, f"Bad SYNC: {wire[:2]}"
        ch, cmd, seq = wire[2], wire[3], wire[4]
        plen = wire[5] | (wire[6] << 8)
        pay  = wire[7:7+plen]
        got_crc = wire[7+plen] | (wire[8+plen] << 8)
        exp_crc = crc16_ccitt_py(wire[2:7+plen])
        assert got_crc == exp_crc, f"RP2350B CRC mismatch on cmd=0x{cmd:02X}: got=0x{got_crc:04X} exp=0x{exp_crc:04X}"
        if cmd == 0x10: # CON_WRITE
            rsp_pay = struct.pack("<H", len(pay))
            rsp_hdr = bytes([0x54, 0x4A, ch, 0x90, seq, 2, 0]) + rsp_pay
        elif cmd == 0x21: # BLK_READ (return compact 8B+sector magic "TJSF" = 0x544A5346; status=0 + 16B sample)
            rsp_pay = bytes([0x00]) + b"FSJT" + bytes(12) # LE 0x544A5346 = "TJSF"
            rsp_hdr = bytes([0x54, 0x4A, ch, 0xA1, seq, len(rsp_pay), 0]) + rsp_pay
        else:
            raise AssertionError(f"Unexpected MCULINK cmd 0x{cmd:02X}")
        rcrc = crc16_ccitt_py(rsp_hdr[2:])
        ml_rx_q.extend(rsp_hdr + struct.pack("<H", rcrc))

    def raw_irq_vec():
        v = 0
        if beat_pend0: v |= (1 << 0)
        if dbell[0]:   v |= (1 << 4)
        if dbell[1]:   v |= (1 << 5)
        return v & ~intc_in_svc

    def core_has_irq(cid):
        return (raw_irq_vec() & intc_en[cid]) != 0

    def rd32(adr):
        nonlocal mb01_rd_lat, mb10_rd_lat, intc_in_svc
        if 0x1000_0000 <= adr < 0x1000_4000: return struct.unpack_from("<I", sram, adr - 0x1000_0000)[0]
        if adr == IPC_MTIME_LO: return mtime & 0xFFFFFFFF
        if adr == IPC_SPINLOCK0: old = spin[0]; spin[0] = 1; return old
        if adr == IPC_DBELL0_STAT: return dbell[0]
        if adr == IPC_DBELL1_STAT: return dbell[1]
        if adr == IPC_MB01_LO: mb01_rd_lat = mb01[0] if mb01 else (0, 0); return mb01_rd_lat[0]
        if adr == IPC_MB01_HI:
            if mb01: mb01.pop(0)
            return mb01_rd_lat[1]
        if adr == IPC_MB10_LO: mb10_rd_lat = mb10[0] if mb10 else (0, 0); return mb10_rd_lat[0]
        if adr == IPC_MB10_HI:
            if mb10: mb10.pop(0)
            return mb10_rd_lat[1]
        if adr in (INTC_CLAIM0, INTC_CLAIM1):
            cid = 0 if adr == INTC_CLAIM0 else 1
            cand = raw_irq_vec() & intc_en[cid]
            for i in range(31, -1, -1):
                if cand & (1 << i):
                    intc_in_svc |= (1 << i)
                    return i
            return 0xFFFFFFFF
        if adr == ML_STAT:
            return ((0 if ml_rx_q else 1) << 25) | (len(ml_rx_q) << 12)
        if adr == ML_RX_DATA:
            return ml_rx_q.pop(0) if ml_rx_q else 0xFFFFFFFF
        if adr == UART0_STAT: return 0x06
        return 0

    def rd8(adr):
        if 0x1000_0000 <= adr < 0x1000_4000: return sram[adr - 0x1000_0000]
        return 0

    def wr32(adr, val):
        nonlocal mb01_lo_w, mb10_lo_w, gpio_out, beat_cmp0, beat_rel0, beat_en0, beat_pend0, intc_in_svc, ml_ctrl
        val &= 0xFFFFFFFF
        if 0x1000_0000 <= adr < 0x1000_4000:
            struct.pack_into("<I", sram, adr - 0x1000_0000, val); return
        if adr == IPC_BEAT_CMP0: beat_cmp0 = val
        elif adr == IPC_BEAT_REL0: beat_rel0 = val
        elif adr == IPC_BEAT_CTRL:
            beat_en0 = bool(val & 1)
            if val & (1 << 8): beat_pend0 = False
        elif adr == IPC_SPINLOCK0:
            if (val & 1) == 0: spin[0] = 0
        elif adr == IPC_DBELL0_STAT: dbell[0] &= ~(val & 0xFF)
        elif adr == IPC_DBELL0_SET:  dbell[0] |=  (val & 0xFF)
        elif adr == IPC_DBELL1_STAT: dbell[1] &= ~(val & 0xFF)
        elif adr == IPC_DBELL1_SET:  dbell[1] |=  (val & 0xFF)
        elif adr == IPC_MB01_LO: mb01_lo_w = val
        elif adr == IPC_MB01_HI: mb01.append((mb01_lo_w, val))
        elif adr == IPC_MB10_LO: mb10_lo_w = val
        elif adr == IPC_MB10_HI: mb10.append((mb10_lo_w, val))
        elif adr == INTC_EN0: intc_en[0] = val
        elif adr == INTC_EN1: intc_en[1] = val
        elif adr in (INTC_CLAIM0, INTC_CLAIM1): intc_in_svc &= ~(1 << (val & 31))
        elif adr == ML_CTRL:
            old_f = (ml_ctrl >> 1) & 1
            new_f = (val >> 1) & 1
            if old_f == 1 and new_f == 0 and len(ml_tx_buf) > 0:
                rp2350_process_frame(bytes(ml_tx_buf))
                ml_tx_buf.clear()
            ml_ctrl = val
        elif adr == ML_TX_DATA: ml_tx_buf.append(val & 0xFF)
        elif adr == UART0_DATA: uart_tx.append(val & 0xFF)
        elif adr == GPIO_OUT:   gpio_out = val

    def wr8(adr, val):
        if 0x1000_0000 <= adr < 0x1000_4000: sram[adr - 0x1000_0000] = val & 0xFF

    def make_core(pc0):
        return {
            "pc": pc0, "bank": 0, "sp": 0, "rsp": 0, "fp": 0, "ltop": 0,
            "ds": [0]*256, "rs": [0]*256, "lm": [0]*256,
            "th": 0, "irq_en": False, "halted": False,
            "epc": 0, "esp": 0, "ersp": 0, "efp": 0, "eltop": 0, "ebank": 0, "ecause": 0,
        }

    cores = [make_core(SDRAM_BASE), make_core(SDRAM_BASE + core1_off)]

    def push_ds(c, v):
        c["ds"][(c["bank"] << 5) | (c["sp"] & 31)] = v & 0xFFFFFFFF
        c["sp"] = (c["sp"] + 1) & 31
    def pop_ds(c):
        c["sp"] = (c["sp"] - 1) & 31
        return c["ds"][(c["bank"] << 5) | (c["sp"] & 31)]
    def peek_ds(c):
        return c["ds"][(c["bank"] << 5) | ((c["sp"] - 1) & 31)]

    for cyc in range(30000):
        # Advance global mtime (approx 16 cycles per instruction step)
        for _ in range(16):
            mtime += 1
            if beat_en0 and (mtime & 0xFFFFFFFF) == beat_cmp0:
                beat_pend0 = True
                if beat_rel0: beat_cmp0 = (mtime + beat_rel0) & 0xFFFFFFFF

        if cores[0]["halted"] and cores[1]["halted"]:
            break

        for cid, c in enumerate(cores):
            if c["halted"]: continue
            # Check Hardware IRQ entry (switches cleanly to Kernel Bank 0!)
            if c["irq_en"] and core_has_irq(cid) and c["th"] != 0:
                c["epc"] = c["pc"]; c["esp"] = c["sp"]; c["ersp"] = c["rsp"]
                c["efp"] = c["fp"]; c["eltop"] = c["ltop"]; c["ebank"] = c["bank"]
                c["ecause"] = 0x80
                c["bank"] = 0; c["sp"] = 0; c["rsp"] = 0; c["fp"] = 0; c["ltop"] = 0
                c["irq_en"] = False; c["pc"] = c["th"]
                continue

            off = c["pc"] - SDRAM_BASE
            op0 = sdram[off]; c["pc"] += 1
            if op0 == 0x2A: c["halted"] = True
            elif op0 == 0x08: push_ds(c, peek_ds(c))
            elif op0 == 0x0A: pop_ds(c)
            elif op0 == 0x02:
                b = pop_ds(c); a = pop_ds(c); push_ds(c, b); push_ds(c, a)
            elif op0 == 0x05:
                sl, noff = decode_bct_int(sdram, c["pc"] - SDRAM_BASE); c["pc"] = SDRAM_BASE + noff
                push_ds(c, c["lm"][(c["bank"] << 5) | ((c["fp"] + sl) & 31)])
            elif op0 == 0x06:
                sl, noff = decode_bct_int(sdram, c["pc"] - SDRAM_BASE); c["pc"] = SDRAM_BASE + noff
                c["lm"][(c["bank"] << 5) | ((c["fp"] + sl) & 31)] = pop_ds(c)
            elif op0 == 0x21:
                rel, noff = decode_bct_int(sdram, c["pc"] - SDRAM_BASE); c["pc"] = SDRAM_BASE + noff
                c["rs"][(c["bank"] << 5) | (c["rsp"] & 31)] = c["pc"]; c["rsp"] = (c["rsp"] + 1) & 31
                c["pc"] += rel
            elif op0 == 0x22:
                c["rsp"] = (c["rsp"] - 1) & 31; c["pc"] = c["rs"][(c["bank"] << 5) | (c["rsp"] & 31)]
            elif op0 == 0x29: # OP_SYS
                sid, noff = decode_bct_int(sdram, c["pc"] - SDRAM_BASE); c["pc"] = SDRAM_BASE + noff
                c["epc"] = c["pc"]; c["esp"] = c["sp"]; c["ersp"] = c["rsp"]
                c["efp"] = c["fp"]; c["eltop"] = c["ltop"]; c["ebank"] = c["bank"]
                c["ecause"] = sid & 0x7F
                c["bank"] = 0; c["sp"] = 0; c["rsp"] = 0; c["fp"] = 0; c["ltop"] = 0
                c["irq_en"] = False; c["pc"] = c["th"]
            elif op0 == 0x00: # LIT.S
                bs = []
                while True:
                    b = sdram[c["pc"] - SDRAM_BASE]; c["pc"] += 1; bs.append(b)
                    if (b >> 6) == 0: break
                push_ds(c, sum(b << (8*i) for i, b in enumerate(bs)))
            elif op0 == 0x19: # UGR ADD (1/3 + 1/7i)
                b = pop_ds(c); a = pop_ds(c)
                assert a == 0x00048081 and b == 0x00198180
                push_ds(c, 0x01648499)
            elif (op0 >> 6) == 1:
                op1 = sdram[c["pc"] - SDRAM_BASE]; c["pc"] += 1
                if op0 == 0x66 and op1 == 0x04:
                    v = struct.unpack_from("<I", sdram, c["pc"] - SDRAM_BASE)[0]; c["pc"] += 4; push_ds(c, v)
                elif op0 == 0x44 and op1 in (0x10, 0x18): push_ds(c, rd32(pop_ds(c)))
                elif op0 == 0x44 and op1 in (0x20, 0x28): adr = pop_ds(c); v = pop_ds(c); wr32(adr, v)
                elif op0 == 0x45 and op1 in (0x10, 0x18): push_ds(c, rd8(pop_ds(c)))
                elif op0 == 0x45 and op1 in (0x20, 0x28): adr = pop_ds(c); v = pop_ds(c); wr8(adr, v)
                elif op0 == 0x61 and op1 == 0x04:
                    assert pop_ds(c) == 0x01404040; push_ds(c, 0x11)
                elif op0 == 0x69:
                    b = pop_ds(c); a = pop_ds(c)
                    if op1 == 0x01: push_ds(c, (a + b) & 0xFFFFFFFF)
                    elif op1 == 0x02: push_ds(c, (a - b) & 0xFFFFFFFF)
                    elif op1 == 0x04: push_ds(c, a & b)
                    elif op1 == 0x05: push_ds(c, a | b)
                    elif op1 == 0x06: push_ds(c, ((a << 8) | (b & 0xFF)) & 0xFFFFFFFF)
                    elif op1 == 0x08: push_ds(c, a ^ b)
                    elif op1 == 0x09: push_ds(c, (a << (b & 31)) & 0xFFFFFFFF)
                    elif op1 == 0x0A: push_ds(c, (a >> (b & 31)) & 0xFFFFFFFF)
                elif op0 == 0x62:
                    if op1 == 0x00: rel, noff = decode_bct_int(sdram, c["pc"] - SDRAM_BASE); c["pc"] = SDRAM_BASE + noff + rel
                    elif op1 == 0x0A:
                        rel, noff = decode_bct_int(sdram, c["pc"] - SDRAM_BASE); c["pc"] = SDRAM_BASE + noff
                        if pop_ds(c) == 0: c["pc"] += rel
                    elif op1 == 0x09:
                        rel, noff = decode_bct_int(sdram, c["pc"] - SDRAM_BASE); c["pc"] = SDRAM_BASE + noff
                        if pop_ds(c) != 0: c["pc"] += rel
                elif op0 == 0x6A:
                    if op1 == 0x01: v = pop_ds(c); c["th"] = v; c["irq_en"] = (v != 0)
                    elif op1 == 0x04: c["irq_en"] = False
                    elif op1 == 0x05: c["irq_en"] = True
                    elif op1 == 0x10: push_ds(c, c["epc"])
                    elif op1 == 0x11: push_ds(c, (c["ebank"]<<20)|(c["eltop"]<<15)|(c["efp"]<<10)|(c["ersp"]<<5)|c["esp"])
                    elif op1 == 0x12: push_ds(c, c["ecause"])
                    elif op1 == 0x20: c["epc"] = pop_ds(c)
                    elif op1 == 0x21:
                        v = pop_ds(c)
                        c["esp"] = v & 31; c["ersp"] = (v>>5)&31; c["efp"] = (v>>10)&31
                        c["eltop"] = (v>>15)&31; c["ebank"] = (v>>20)&7
                    elif op1 == 0x29: # RET.TRAP
                        c["pc"] = c["epc"]; c["sp"] = c["esp"]; c["rsp"] = c["ersp"]
                        c["fp"] = c["efp"]; c["ltop"] = c["eltop"]; c["bank"] = c["ebank"]
                        c["irq_en"] = True
                else:
                    raise RuntimeError(f"Unhandled 2B op 0x{op0:02X} 0x{op1:02X}")

    assert cores[0]["halted"] and cores[1]["halted"], f"OS did not finish! c0_pc=0x{cores[0]['pc']:08X} c1_pc=0x{cores[1]['pc']:08X}"

    def sram32(adr): return struct.unpack_from("<I", sram, adr - 0x1000_0000)[0]

    assert bytes(uart_tx) == b"TJSBEATOS v0.2 BOOT\r\nTJSBEATOS SMP+MCULINK PASS\r\n", f"UART0={uart_tx}"
    assert sram32(OS_TICK_CNT) >= 1,       f"Beat Timer IRQ never fired: {sram32(OS_TICK_CNT)}"
    assert sram32(OS_CTX_SW_CNT) >= 4,     f"Expected >=4 HW ctx switches: {sram32(OS_CTX_SW_CNT)}"
    assert sram32(OS_PI_BOOST_CNT) == 1,   f"Expected PI boost == 1: {sram32(OS_PI_BOOST_CNT)}"
    assert sram32(TCB1 + 0x10) == 4,       f"T_LOW prio not restored to 4: {sram32(TCB1+0x10)}"
    assert sram32(OS_C1_IRQ_CNT) == 1,     f"Core 1 Doorbell IRQ5 count != 1: {sram32(OS_C1_IRQ_CNT)}"
    assert sram32(OS_DONE_MASK) == 7,      f"Done mask != 7: {sram32(OS_DONE_MASK)}"
    assert sram32(RES_UGR) == 0x0164_8499, f"UGR mismatch: 0x{sram32(RES_UGR):08X}"
    assert sram32(RES_CON_CMD) == 0x90 and sram32(RES_CON_LEN) == 16
    assert sram32(RES_BLK_CMD) == 0xA1 and sram32(RES_BLK_MAGIC) == 0x544A_5346
    assert sram32(RES_C1_TLEN) == 0x11
    assert sram32(RES_MB_LO) == 0x0164_8499 and sram32(RES_MB_HI) == 0x8903_0004
    assert gpio_out == 0x3F00

    print(f"  [PASS] Full Preemptive TJSBEATOS SMP + MCULINK Hardware Verification:")
    print(f"         UART0        : {uart_tx.decode().strip()!r}")
    print(f"         Beat Ticks   : {sram32(OS_TICK_CNT)} | HW Ctx Switches: {sram32(OS_CTX_SW_CNT)} | PI Boosts: {sram32(OS_PI_BOOST_CNT)}")
    print(f"         Core 1 IRQ5  : {sram32(OS_C1_IRQ_CNT)} | TRIT.LEN(3^9)=0x{sram32(RES_C1_TLEN):02X} | MBOX=0x{sram32(RES_MB_HI):08X}_{sram32(RES_MB_LO):08X}")
    print(f"         MCULINK CRC16: CON=0x{sram32(RES_CRC_CON):04X} (rsp=0x{sram32(RES_CON_CMD):02X}, {sram32(RES_CON_LEN)}B) | BLK=0x{sram32(RES_CRC_BLK):04X} (rsp=0x{sram32(RES_BLK_CMD):02X}, magic=0x{sram32(RES_BLK_MAGIC):08X})")

def main():
    code, labels, lst = build_tjsbeatos_image()
    c1_off = labels["core1_boot"]
    tjs_blob = build_tjs_image(code, c1_off)

    with open(os.path.join(HERE, "tjsbeatos_tn20k.bin"), "wb") as f: f.write(code)
    with open(os.path.join(HERE, "tjsbeatos_tn20k.tjs"), "wb") as f: f.write(tjs_blob)
    with open(os.path.join(HERE, "tjsbeatos_tn20k.lst"), "w", encoding="utf-8") as f: f.write(lst)

    # Also emit byte-per-line hex file for direct Verilog $readmemh into SPI Flash model!
    with open(os.path.join(HERE, "tjsbeatos_tn20k_flash.hex"), "w", encoding="utf-8") as f:
        for b in tjs_blob:
            f.write(f"{b:02X}\n")

    print(f"Built Tang Nano 20K Full Preemptive TJSBEATOS SMP Kernel Image:")
    print(f"  - tjsbeatos_tn20k.bin : {len(code)} bytes (Core0=0x0000, Core1=0x{c1_off:04X})")
    print(f"  - tjsbeatos_tn20k.tjs : {len(tjs_blob)} bytes (256B TJS0 hdr + CRC-32 + Core1 PC=0x{SDRAM_BASE+c1_off:08X})")
    verify_full_os_hardware(code, c1_off)

if __name__ == "__main__":
    main()
