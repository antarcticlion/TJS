#!/usr/bin/env python3
"""
build_tjssh.py — Interactive Dual-Core TJSBEATOS Monitor & Shell (tjssh_tn20k.tjs)
Target: Tang Nano 20K Dual-Core 3t TJS SMP Wishbone B4 SoC (Pure-BCT ISA v0.5)

Interactive Commands on BL616 USB-UART0 (115200 8N1):
  h : Command help
  i : Live Hardware Info (SYS_VER, Beat Timer 0 IRQ0 ticks, Core 1 IRQ5 count, LED)
  p : 22-Pin 4-Phase MCULINK L2 PING (CRC-16/CCITT) -> RP2350B (prints VER & Uptime)
  b : 22-Pin 4-Phase MCULINK L2 BLK_READ(LBA=0) -> RP2350B RAMDisk (prints "TJSF" magic)
  u : Dual-Core SMP Test (C0 UGR 1/3+1/7i -> Mailbox01+IRQ5 -> C1 TRIT.LEN(3^9) -> Mailbox10)
  l : Toggle LEDs & drive 3-state balanced trit GPIO (TRIT_OUT=0x0000FF09)
  q : Graceful Dual-Core Shutdown & HALT
"""
import os, sys, struct, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
KERN_DIR = os.path.abspath(os.path.join(HERE, "../tjsbeatos_tn20k_kernel"))
sys.path.insert(0, KERN_DIR)
from build_tjsbeatos_kernel import (
    TjsOsAsm, SDRAM_BASE,
    IPC_MTIME_LO, IPC_BEAT_CMP0, IPC_BEAT_REL0, IPC_BEAT_CTRL,
    IPC_DBELL0_STAT, IPC_DBELL0_SET, IPC_DBELL1_STAT, IPC_DBELL1_SET,
    IPC_MB01_LO, IPC_MB01_HI, IPC_MB10_LO, IPC_MB10_HI, IPC_SPINLOCK0,
    INTC_EN0, INTC_EN1, INTC_CLAIM0, INTC_CLAIM1,
    ML_TX_DATA, ML_RX_DATA, ML_CTRL, ML_STAT,
    UART0_DATA, UART0_STAT, GPIO_OUT,
)

IPC_SYS_VER   = 0x4000_0004
GPIO_TRIT_OUT = 0x4000_6020

SH_TICKS      = 0x1000_2000
SH_C1_IRQ     = 0x1000_2004
SH_C1_CMD     = 0x1000_2008
SH_C1_DONE    = 0x1000_200C
SH_C1_TLEN    = 0x1000_2010
SH_LED_STATE  = 0x1000_2014
SH_UGR_RES    = 0x1000_2018

SH_ML_TX      = 0x1000_2400
SH_ML_RX      = 0x1000_2600

def emit_hex32_call(a):
    a.call("uart0_put_hex32")

def build_tjssh():
    a = TjsOsAsm()

    # 1. CORE 0 BOOT -> INSTALL BEAT0 IRQ0 -> LAUNCH SHELL IN BANK 1
    a.label("sh_c0_boot")
    a.irq_dis()
    for addr in [SH_TICKS, SH_C1_IRQ, SH_C1_CMD, SH_C1_DONE, SH_C1_TLEN, SH_UGR_RES]:
        a.mmio_wr(addr, 0)
    a.mmio_wr(SH_LED_STATE, 0x1500)
    a.mmio_wr(GPIO_OUT, 0x1500)
    a.mmio_wr(ML_CTRL, 0x21)
    a.mmio_wr(ML_CTRL, 0x01)

    a.lit_label_abs("sh_c0_isr")
    a.set_th()
    a.irq_dis()
    a.mmio_wr(INTC_EN0, 0x0000_0011)

    a.mmio_wr(IPC_BEAT_REL0, 2000)
    a.mmio_rd(IPC_MTIME_LO); a.lit32(2000); a.w32_add(); a.lit32(IPC_BEAT_CMP0); a.store_d()
    a.mmio_wr(IPC_BEAT_CTRL, 0x0000_0001)

    a.lit_label_abs("sh_main"); a.ctx_set_epc()
    a.lit32(0x0010_0000);       a.ctx_set_sp()
    a.ret_trap()

    # 2. CORE 0 BANK 0 HARDWARE ISR
    a.label("sh_c0_isr")
    a.mmio_rd(INTC_CLAIM0); a.store_l(0)
    a.load_l(0); a.lit32(0); a.w32_sub(); a.br_nz("sh_isr_db0")
    a.mmio_wr(IPC_BEAT_CTRL, 0x0000_0101)
    a.mmio_rd(SH_TICKS); a.lit32(1); a.w32_add(); a.lit32(SH_TICKS); a.store_d()
    a.jmp("sh_isr_done")
    a.label("sh_isr_db0")
    a.load_l(0); a.lit32(4); a.w32_sub(); a.br_nz("sh_isr_done")
    a.mmio_wr(IPC_DBELL0_STAT, 0xFF)
    a.label("sh_isr_done")
    a.load_l(0); a.lit32(INTC_CLAIM0); a.store_d()
    a.ret_trap()

    # 3. CORE 0 INTERACTIVE SHELL LOOP (Bank 1)
    a.label("sh_main")
    a.put_str("TJSBEATOS tjssh v0.1 (TN20K Dual-Core 3t SMP)\r\n")
    a.put_str("Cmds: h=help i=info p=ping b=blk0 u=smp l=led q=quit\r\n")

    a.label("sh_prompt")
    a.put_str("tjssh> ")

    a.label("sh_read_cmd")
    a.call("uart0_getc")
    a.store_l(0)
    a.load_l(0); a.lit32(13); a.w32_sub(); a.br_z("sh_read_cmd")
    a.load_l(0); a.lit32(10); a.w32_sub(); a.br_z("sh_read_cmd")
    a.load_l(0); a.lit32(32); a.w32_sub(); a.br_z("sh_read_cmd")

    a.load_l(0); a.call("uart0_putc")
    a.put_str("\r\n")

    a.load_l(0); a.lit32(ord('h')); a.w32_sub(); a.br_z("cmd_help")
    a.load_l(0); a.lit32(ord('i')); a.w32_sub(); a.br_z("cmd_info")
    a.load_l(0); a.lit32(ord('p')); a.w32_sub(); a.br_z("cmd_ping")
    a.load_l(0); a.lit32(ord('b')); a.w32_sub(); a.br_z("cmd_blk0")
    a.load_l(0); a.lit32(ord('u')); a.w32_sub(); a.br_z("cmd_smp")
    a.load_l(0); a.lit32(ord('l')); a.w32_sub(); a.br_z("cmd_led")
    a.load_l(0); a.lit32(ord('q')); a.w32_sub(); a.br_z("cmd_quit")
    a.put_str("? (press h)\r\n")
    a.jmp("sh_prompt")

    a.label("cmd_help")
    a.put_str("h:help i:info p:rp2350-ping b:rp2350-blk0 u:smp-ugr l:led q:quit\r\n")
    a.jmp("sh_prompt")

    a.label("cmd_info")
    a.put_str("SYS=");   a.mmio_rd(IPC_SYS_VER);  emit_hex32_call(a)
    a.put_str(" TICKS="); a.mmio_rd(SH_TICKS);    emit_hex32_call(a)
    a.put_str(" C1IRQ="); a.mmio_rd(SH_C1_IRQ);   emit_hex32_call(a)
    a.put_str(" LED=");   a.mmio_rd(SH_LED_STATE);emit_hex32_call(a)
    a.put_str("\r\n")
    a.jmp("sh_prompt")

    a.label("cmd_ping")
    ping_hdr = bytes([0x54, 0x4A, 0x00, 0x01, 0x01, 0x04, 0x00, 0x68, 0x24, 0x57, 0x13])
    for off, b in enumerate(ping_hdr):
        a.lit32(b); a.lit32(SH_ML_TX + off); a.store_b()
    a.lit32(SH_ML_TX + 2); a.store_l(4)
    a.lit32(len(ping_hdr) - 2); a.store_l(5)
    a.call("sh_crc16")
    a.dup(); a.lit32(0xFF); a.w32_and(); a.lit32(SH_ML_TX + len(ping_hdr)); a.store_b()
    a.lit32(8); a.w32_shr(); a.lit32(SH_ML_TX + len(ping_hdr) + 1); a.store_b()
    a.lit32(len(ping_hdr) + 2); a.store_l(5)
    a.call("sh_ml_tx")
    a.call("sh_ml_rx")
    a.put_str("RP2350 PONG VER=")
    a.lit32(SH_ML_RX + 15); a.call("rd_le32_sram"); emit_hex32_call(a)
    a.put_str(" UP=")
    a.lit32(SH_ML_RX + 11); a.call("rd_le32_sram"); emit_hex32_call(a)
    a.put_str("\r\n")
    a.jmp("sh_prompt")

    a.label("cmd_blk0")
    blk_hdr = bytes([0x54, 0x4A, 0x00, 0x21, 0x02, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00])
    for off, b in enumerate(blk_hdr):
        a.lit32(b); a.lit32(SH_ML_TX + off); a.store_b()
    a.lit32(SH_ML_TX + 2); a.store_l(4)
    a.lit32(len(blk_hdr) - 2); a.store_l(5)
    a.call("sh_crc16")
    a.dup(); a.lit32(0xFF); a.w32_and(); a.lit32(SH_ML_TX + len(blk_hdr)); a.store_b()
    a.lit32(8); a.w32_shr(); a.lit32(SH_ML_TX + len(blk_hdr) + 1); a.store_b()
    a.lit32(len(blk_hdr) + 2); a.store_l(5)
    a.call("sh_ml_tx")
    a.call("sh_ml_rx")
    a.put_str("RP2350 BLK0 MAGIC=")
    a.lit32(SH_ML_RX + 8); a.call("rd_le32_sram"); emit_hex32_call(a)
    a.put_str("\r\n")
    a.jmp("sh_prompt")

    a.label("cmd_smp")
    a.raw([0x00, 0x81, 0x80, 0x04], "LIT.S 1/3")
    a.raw([0x00, 0x80, 0x81, 0x19], "LIT.S 1/7i")
    a.raw([0x19],                   "UGR ADD -> 1/3+1/7i")
    a.dup(); a.lit32(SH_UGR_RES); a.store_d()
    a.mmio_wr(SH_C1_DONE, 0)
    a.lit32(IPC_MB01_LO); a.store_d()
    a.mmio_wr(IPC_MB01_HI, 0x0903_0004)
    a.mmio_wr(SH_C1_CMD, 1)
    a.mmio_wr(IPC_DBELL1_SET, 0x01)
    a.label("smp_wait_c1")
    a.mmio_rd(SH_C1_DONE); a.br_z("smp_wait_c1")
    a.mmio_rd(IPC_MB10_LO); a.store_l(1)
    a.mmio_rd(IPC_MB10_HI); a.store_l(2)
    a.put_str("SMP UGR=");   a.load_l(1);           emit_hex32_call(a)
    a.put_str(" TLEN=");     a.mmio_rd(SH_C1_TLEN); emit_hex32_call(a)
    a.put_str(" MBHI=");     a.load_l(2);           emit_hex32_call(a)
    a.put_str("\r\n")
    a.jmp("sh_prompt")

    a.label("cmd_led")
    a.mmio_rd(SH_LED_STATE); a.lit32(0x2A00); a.w32_xor(); a.dup()
    a.lit32(SH_LED_STATE); a.store_d()
    a.lit32(GPIO_OUT);     a.store_d()
    a.mmio_wr(GPIO_TRIT_OUT, 0x0000_FF09)
    a.put_str("LED="); a.mmio_rd(SH_LED_STATE); emit_hex32_call(a)
    a.put_str(" TRIT=0x0000FF09\r\n")
    a.jmp("sh_prompt")

    a.label("cmd_quit")
    a.mmio_wr(SH_C1_DONE, 0)
    a.mmio_wr(SH_C1_CMD, 2)
    a.mmio_wr(IPC_DBELL1_SET, 0x04)
    a.label("quit_wait_c1")
    a.mmio_rd(SH_C1_DONE); a.br_z("quit_wait_c1")
    a.irq_dis()
    a.mmio_wr(IPC_BEAT_CTRL, 0x0000_0100)
    a.mmio_wr(GPIO_OUT, 0x3F00)
    a.put_str("BYE\r\n")
    a.halt()

    # 4. SHELL SUBROUTINES
    a.label("uart0_putc")
    a.mmio_rd(UART0_STAT); a.lit32(1); a.w32_and(); a.br_nz("uart0_putc")
    a.lit32(UART0_DATA); a.store_d()
    a.ret()

    a.label("uart0_getc")
    a.mmio_rd(UART0_STAT); a.lit32(4); a.w32_and(); a.br_nz("uart0_getc")
    a.mmio_rd(UART0_DATA)
    a.ret()

    a.label("uart0_put_hex32")
    a.store_l(6)
    a.lit32(ord('0')); a.call("uart0_putc")
    a.lit32(ord('x')); a.call("uart0_putc")
    a.lit32(28); a.store_l(7)
    a.label("hex_lp")
    a.load_l(6); a.load_l(7); a.w32_shr(); a.lit32(0xF); a.w32_and(); a.store_l(8)
    a.load_l(8); a.lit32(10); a.w32_sub(); a.lit32(0x8000_0000); a.w32_and(); a.br_nz("hex_dig")
    a.load_l(8); a.lit32(55); a.w32_add(); a.call("uart0_putc")
    a.jmp("hex_next")
    a.label("hex_dig")
    a.load_l(8); a.lit32(48); a.w32_add(); a.call("uart0_putc")
    a.label("hex_next")
    a.load_l(7); a.br_z("hex_done")
    a.load_l(7); a.lit32(4); a.w32_sub(); a.store_l(7)
    a.jmp("hex_lp")
    a.label("hex_done")
    a.ret()

    a.label("rd_le32_sram")
    a.store_l(8)
    a.load_l(8); a.load_b()
    a.load_l(8); a.lit32(1); a.w32_add(); a.load_b()
    a.load_l(8); a.lit32(2); a.w32_add(); a.load_b()
    a.load_l(8); a.lit32(3); a.w32_add(); a.load_b()
    a.swap(); a.w32_shl8()
    a.swap(); a.w32_shl8()
    a.swap(); a.w32_shl8()
    a.ret()

    a.label("sh_crc16")
    a.lit32(0xFFFF); a.store_l(9)
    a.label("sc_blp")
    a.load_l(5); a.br_z("sc_done")
    a.load_l(4); a.load_b(); a.lit32(8); a.w32_shl(); a.load_l(9); a.w32_xor(); a.store_l(9)
    a.lit32(8); a.store_l(10)
    a.label("sc_bitlp")
    a.load_l(10); a.br_z("sc_next")
    a.load_l(9); a.lit32(0x8000); a.w32_and(); a.br_z("sc_nopoly")
    a.load_l(9); a.lit32(1); a.w32_shl(); a.lit32(0x1021); a.w32_xor(); a.lit32(0xFFFF); a.w32_and(); a.store_l(9)
    a.jmp("sc_bdec")
    a.label("sc_nopoly")
    a.load_l(9); a.lit32(1); a.w32_shl(); a.lit32(0xFFFF); a.w32_and(); a.store_l(9)
    a.label("sc_bdec")
    a.load_l(10); a.lit32(1); a.w32_sub(); a.store_l(10)
    a.jmp("sc_bitlp")
    a.label("sc_next")
    a.load_l(4); a.lit32(1); a.w32_add(); a.store_l(4)
    a.load_l(5); a.lit32(1); a.w32_sub(); a.store_l(5)
    a.jmp("sc_blp")
    a.label("sc_done")
    a.load_l(9)
    a.ret()

    a.label("sh_ml_tx")
    a.mmio_wr(ML_CTRL, 0x03)
    a.lit32(SH_ML_TX); a.store_l(4)
    a.label("smt_lp")
    a.load_l(5); a.br_z("smt_drain")
    a.label("smt_sp")
    a.mmio_rd(ML_STAT); a.lit32(0x0100_0000); a.w32_and(); a.br_nz("smt_sp")
    a.load_l(4); a.load_b(); a.lit32(ML_TX_DATA); a.store_d()
    a.load_l(4); a.lit32(1); a.w32_add(); a.store_l(4)
    a.load_l(5); a.lit32(1); a.w32_sub(); a.store_l(5)
    a.jmp("smt_lp")
    a.label("smt_drain")
    a.mmio_rd(ML_STAT); a.lit32(0x0FFF); a.w32_and(); a.br_nz("smt_drain")
    a.mmio_wr(ML_CTRL, 0x01)
    a.ret()

    a.label("sh_ml_rx_b")
    a.mmio_rd(ML_STAT); a.lit32(0x0200_0000); a.w32_and(); a.br_nz("sh_ml_rx_b")
    a.mmio_rd(ML_RX_DATA)
    a.ret()

    a.label("sh_ml_rx")
    a.label("smr_s0")
    a.call("sh_ml_rx_b"); a.lit32(0x54); a.w32_sub(); a.br_nz("smr_s0")
    a.call("sh_ml_rx_b"); a.lit32(0x4A); a.w32_sub(); a.br_nz("smr_s0")
    a.lit32(0x54); a.lit32(SH_ML_RX + 0); a.store_b()
    a.lit32(0x4A); a.lit32(SH_ML_RX + 1); a.store_b()
    a.lit32(SH_ML_RX + 2); a.store_l(4)
    a.lit32(5); a.store_l(5)
    a.label("smr_hlp")
    a.load_l(5); a.br_z("smr_pinit")
    a.call("sh_ml_rx_b"); a.load_l(4); a.store_b()
    a.load_l(4); a.lit32(1); a.w32_add(); a.store_l(4)
    a.load_l(5); a.lit32(1); a.w32_sub(); a.store_l(5)
    a.jmp("smr_hlp")
    a.label("smr_pinit")
    a.lit32(SH_ML_RX + 6); a.load_b()
    a.lit32(SH_ML_RX + 5); a.load_b()
    a.w32_shl8()
    a.lit32(2); a.w32_add(); a.store_l(5)
    a.label("smr_plp")
    a.load_l(5); a.br_z("smr_done")
    a.call("sh_ml_rx_b"); a.load_l(4); a.store_b()
    a.load_l(4); a.lit32(1); a.w32_add(); a.store_l(4)
    a.load_l(5); a.lit32(1); a.w32_sub(); a.store_l(5)
    a.jmp("smr_plp")
    a.label("smr_done")
    a.ret()

    # 5. CORE 1 SMP COPROCESSOR SERVICE LOOP
    a.label("sh_c1_boot")
    a.irq_dis()
    a.lit_label_abs("sh_c1_isr")
    a.set_th()
    a.irq_dis()
    a.mmio_wr(INTC_EN1, 0x0000_0020)
    a.lit_label_abs("sh_c1_worker"); a.ctx_set_epc()
    a.lit32(0x0010_0000);            a.ctx_set_sp()
    a.ret_trap()

    a.label("sh_c1_isr")
    a.mmio_rd(INTC_CLAIM1); a.store_l(0)
    a.mmio_wr(IPC_DBELL1_STAT, 0xFF)
    a.mmio_rd(SH_C1_IRQ); a.lit32(1); a.w32_add(); a.lit32(SH_C1_IRQ); a.store_d()
    a.load_l(0); a.lit32(INTC_CLAIM1); a.store_d()
    a.ret_trap()

    a.label("sh_c1_worker")
    a.label("c1_poll")
    a.mmio_rd(SH_C1_CMD); a.store_l(0)
    a.load_l(0); a.br_z("c1_poll")
    a.mmio_wr(SH_C1_CMD, 0)
    a.load_l(0); a.lit32(2); a.w32_sub(); a.br_z("c1_quit")

    a.raw([0x00, 0x40, 0x40, 0x40, 0x01], "LIT.S 19683 (3^9)")
    a.raw([0x61, 0x04],                   "TRIT.LEN -> 10 (0x11)")
    a.raw([0x69, 0x10],                   "W32.FROM.BCT -> 0x0000000A")
    a.lit32(SH_C1_TLEN); a.store_d()

    a.label("c1_spin")
    a.mmio_rd(IPC_SPINLOCK0); a.br_nz("c1_spin")
    a.mmio_rd(IPC_MB01_LO); a.lit32(IPC_MB10_LO); a.store_d()
    a.mmio_rd(IPC_MB01_HI); a.lit32(0x8000_0000); a.w32_or(); a.lit32(IPC_MB10_HI); a.store_d()
    a.mmio_wr(IPC_SPINLOCK0, 0)
    a.mmio_wr(SH_C1_DONE, 1)
    a.jmp("c1_poll")

    a.label("c1_quit")
    a.irq_dis()
    a.mmio_wr(SH_C1_DONE, 1)
    a.halt()

    return a.assemble()

def build_tjs_image(code_bytes, core1_off):
    hdr = bytearray(256)
    hdr[0:4] = b"TJS0"
    struct.pack_into("<HBB", hdr, 0x04, 256, 0, 6)
    struct.pack_into("<IIII", hdr, 0x08, 0, 0, 256, len(code_bytes))
    struct.pack_into("<H h", hdr, 0x3C, 16, -1)
    name = b"tjssh_tn20k_smp"
    tool = b"build_tjssh v0.8"
    hdr[0x58:0x58+len(name)] = name
    hdr[0x78:0x78+len(tool)] = tool
    struct.pack_into("<I", hdr, 0x70, SDRAM_BASE + core1_off)

    pay_crc = zlib.crc32(code_bytes) & 0xFFFFFFFF
    struct.pack_into("<I", hdr, 0x54, pay_crc)
    hdr_crc = zlib.crc32(hdr) & 0xFFFFFFFF
    struct.pack_into("<I", hdr, 0x50, hdr_crc)
    return bytes(hdr) + code_bytes

def main():
    code, labels, lst = build_tjssh()
    c1_off = labels["sh_c1_boot"]
    tjs_blob = build_tjs_image(code, c1_off)

    with open(os.path.join(HERE, "tjssh_tn20k.bin"), "wb") as f: f.write(code)
    with open(os.path.join(HERE, "tjssh_tn20k.tjs"), "wb") as f: f.write(tjs_blob)
    with open(os.path.join(HERE, "tjssh_tn20k.lst"), "w", encoding="utf-8") as f: f.write(lst)

    print(f"Built Tang Nano 20K Interactive Dual-Core TJSBEATOS Shell (tjssh):")
    print(f"  - tjssh_tn20k.bin : {len(code)} bytes (Core0=0x0000, Core1=0x{c1_off:04X})")
    print(f"  - tjssh_tn20k.tjs : {len(tjs_blob)} bytes (256B TJS0 hdr + CRC-32 + Core1 PC=0x{SDRAM_BASE+c1_off:08X})")

if __name__ == "__main__":
    main()
