# TJS Tang Nano 20K Dual-Core SMP Wishbone SoC (v0.8)

**Sipeed Tang Nano 20K (`GW2AR-LV18QN88C8/I7`)** 向けの **3t デュアルコア TJS SMP SoC（実機ブート対応：4 KB BootROM・54 MHz 同期 32bit SDRAM コントローラ・27→54 MHz rPLL・DMA-L 16ch・22ピン MCULINK・UART0/1・SWD・16bit GPIO・8MB QSPI）** の完全 Verilog-2001 実装パッケージです。

## 確定構成とリソース見積もり（GW2AR-18）

> **注意（2026-12-23）**：下の表は手計算の `見積もり` です。yosys で合成すると、`tjs_bignum_160` 1個で LUT＋ALU が 10,523 個になりました（`見積もり`）。2コア分は 21,046 個で、上限の 20,736 個を超えます。表の LUT4 の値とは合わず、現在の構成は実機に収まらない見込みです。Gowin EDA での合成は【未測定】です。詳細は `../docs/TJS_Radix_Comparison_Report.md` の 3.10 節を参照してください。

| リソース | 推定消費 | GW2AR-18 上限 | 使用率 |
| :--- | :---: | :---: | :---: |
| **LUT4** | **~15,640** | 20,736 | **75.4%**（空き ~5,096 LUT4） |
| **FF** | **~7,014** | 15,552 | **45.1%** |
| **BSRAM (18Kb)** | **38** | 46 | **82.6%**（空き 8 BSRAM = 16 KB） |
| **SSRAM** | **12.1 Kb** | 40.5 Kb | **29.9%**（Mailbox + DMA-L 16ch + 作業レジスタ） |
| **DSP (18×18)** | **4** | 48 | **8.3%**（各コア内蔵 160bit Bignum/DSP） |
| **PLL** | **1** | 2 | **50.0%**（27 MHz → 54 MHz `sys_clk` ＋ 180°位相反転 `O_sdram_clk`） |
| **物理ピン（.cst）** | **51** | — | ヘッダ 34/34（MCULINK 22＋SWD 2＋UART1 2＋GPIO 8）＋LED 6＋Btn 2＋BL616 UART0 2＋MSPI QSPI 6＋27MHz 1 |

## ディレクトリ構成

- `docs/TJS_TN20K_Register_Map.md`：Wishbone B4 アドレスマップ・IRQ/DREQ 表・全レジスタ定義
- `fw/tjs_tn20k_regs.h`：`TJSBEATOS` 向け C99 MMIO ドライバヘッダ（厳密オフセット検証済）
- `bootrom/`：
  - `build_bootrom.py`：TJS 4 KB BootROM アセンブラ＆両経路自己検証シミュレータ
  - `bootrom.hex` / `bootrom.lst`：**767 バイト BootROM**（QSPI `0x3010_0000` `"TJS0"` 自動検出→ISA v0.6 の版検査（合わなければ `VER?` を表示して UART ローダへ）→DMA-L Ch0→SDRAM ロード＆Core 1 起動、および S2 押下／Flash 空時の UART0 `'TJ'` バイナリローダ）
- `tools/tjs_uart_boot.py`：ホスト PC から BL616 USB-UART 経由で `.tjs`／生バイナリを転送・実行するアップローダ
- `rtl/core/`：3t 演算器（5 モジュール。`tjs_trit_shifter.v` は v0.8 からコアでは使わず、シフトはコア内のストリームエンジンが処理）＋ `tjs_bignum_160.v`＋ `tjs_ucode_rom_dp.v`（597 語・共有 True Dual-Port 2 BSRAM）＋ `tjs_core_3t_wb.v`（v0.8：ISA v0.6 の全命令、未定義符号の `TRAP_ILLEGAL`、スタックの不足・超過（1 バンク 31 段）の `TRAP_STACK`、除算の事前約分、自動丸め。回路の増加量は【未測定】＋v0.5：8バンク二重スタックHWコンテキスト切替＋`OP_SYS`＋`CTX.GET/SET`＋`W32.XOR/SHL/SHR`＋v0.4：64bit `TjsDesc`・V-Heap 48t UGR・`JMP.IND`/`CALL.IND`・`LOAD.B`/`STORE.B`・多バイト BCT 分岐・`W32.*`）
- `rtl/soc/`：
  - `tjs_tn20k_board_top.v`（**Gowin EDA 実機合成トップ**：rPLL・IOBUF・GW2AR-18 内蔵 SDRAM マジックポート接続）
  - `tjs_tn20k_clk_rst.v`（27→54 MHz `rPLL`［VCO=864 MHz］＋180°位相 `O_sdram_clk`＋リセット同期）
  - `tjs_wb_sdram_32b.v`（**オープンソース合成可能 64Mbit 32bit 内蔵 SDRAM Wishbone B4 コントローラ**、CL=2・Auto-Precharge・14.4µs リフレッシュ）
  - `tjs_tn20k_soc_top.v`, `tjs_wb_xbar.v`, `tjs_wb_smp_ipc.v`, `tjs_wb_intc.v`, `tjs_wb_dmal_16ch.v`, `tjs_wb_mculink.v`, `tjs_wb_uart.v`, `tjs_wb_gpio.v`, `tjs_wb_qspi.v`, `tjs_wb_swd_bridge.v`, `tjs_wb_sram.v`
- `gowin/`：`tang_nano_20k.cst`（51 ピン 1 対 1 検証済）, `tang_nano_20k.sdc`, `build_tn20k.tcl`（`gw_sh` 一発合成スクリプト）
- `tb/`：`sdram_32b_model.v`（32bit SDRAM チップモデル）, `tb_tjs_tn20k_soc.v`（Test 1〜12）, `tb_tjs_tn20k_boot.v`（BootROM QSPI→DMA-L→SDRAM→デュアルコア自動起動 End-to-End 検証）

## シミュレーション＆実機ビルド手順

```sh
# 1. SoC 全機能＋実 32bit SDRAM コントローラ＋V-Heap UGR 検証 (Test 1..12)
iverilog -g2001 -Wall -o sim_tn20k rtl/core/*.v rtl/soc/tjs_wb_*.v rtl/soc/tjs_tn20k_soc_top.v tb/sdram_32b_model.v tb/tb_tjs_tn20k_soc.v
vvp sim_tn20k

# 2. BootROM 自動起動 End-to-End 検証 (QSPI -> DMA-L Ch0 -> SDRAM -> Core0 & Core1)
iverilog -g2001 -Wall -o sim_boot rtl/core/*.v rtl/soc/tjs_wb_*.v rtl/soc/tjs_tn20k_soc_top.v tb/sdram_32b_model.v tb/tb_tjs_tn20k_boot.v
vvp sim_boot

# 3. Gowin EDA 実機ビットストリーム生成 (MSPI=GPIO 自動有効化)
gw_sh gowin/build_tn20k.tcl

# 4. USB-UART (BL616) 経由で .tjs を Tang Nano 20K へ転送・実行 (S2押下またはFlash空時)
python3 tools/tjs_uart_boot.py --port /dev/ttyUSB1 --file firmware/tjsbeatos_tn20k_demo/boot_demo_smp.tjs
```

- `firmware/tjsbeatos_tn20k_kernel/`：**完全版実機ブート可能 `TJSBEATOS` プリエンプティブ SMP カーネルイメージ**（`tjsbeatos_tn20k.tjs` / `.bin` / `_flash.hex` / `.lst`：複数タスク・Beat タイマ `IRQ0` プリエンプション・優先度継承・22ピン 4 相 MCULINK CRC-16 `CON_WRITE`/`BLK_READ`・Core 1 `IRQ5` ドアベル＆メールボックス）。
- `tb/tb_tjs_tn20k_os_boot.v`：コールドブート（BootROM → QSPI → DMA-L → 32bit SDRAM → `TJSBEATOS` プリエンプティブ SMP＋22ピン 4 相 RP2350B 応答モデル）一括検証テストベンチ。

```sh
# 5. 完全版 TJSBEATOS プリエンプティブ SMP＋4相MCULINK コールドブート検証
iverilog -g2001 -Wall -o sim_os_boot rtl/core/*.v rtl/soc/tjs_wb_*.v rtl/soc/tjs_tn20k_soc_top.v tb/sdram_32b_model.v tb/tb_tjs_tn20k_os_boot.v
vvp sim_os_boot

# 6. 実機 Tang Nano 20K へ完全版 TJSBEATOS カーネルを USB-UART 転送起動
python3 tools/tjs_uart_boot.py --port /dev/ttyUSB1 --file firmware/tjsbeatos_tn20k_kernel/tjsbeatos_tn20k.tjs
```

- `tools/tjs_tn20k_swd.cfg`：OpenOCD ADIv5 SWD デバッグ設定（`tn20k_status` / `tn20k_halt` / `tn20k_step` / `tn20k_load_bin`）。
- `tools/tjs_pack_qspi.py`：QSPI NOR Flash（`0x100000` ユーザパーティション／ビットストリーム結合）パッカー＆CRC-32 検証ツール。

- `sim/tn20k_sim.c`：**高速 C99 実機レジスタ準拠 Tang Nano 20K デュアルコア SMP＋RP2350B MCULINK エミュレータ**（実 `bootrom.hex` からの QSPI/UART コールドブート・対話実行 `-i` / スクリプト入力 `--rx` 対応）。
- `firmware/tjssh_tn20k/`：**対話型デュアルコア `TJSBEATOS` ハードウェアモニタ＆シェル**（`tjssh_tn20k.tjs`：`h` ヘルプ / `i` ライブ HW 情報 / `p` RP2350B PING / `b` RP2350B BLK0 読込 / `u` デュアルコア SMP UGR+TRIT.LEN / `l` LED・3値 GPIO / `q` 協調終了）。

```sh
# 7. 高速 C99 実機エミュレータ (tn20k_sim) のビルド＆対話型シェル (tjssh) 実行
gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -I../tjs_sgx/src -I../tjs_rp2350_mculink/include \
    sim/tn20k_sim.c ../tjs_sgx/src/tjs_bct.c ../tjs_sgx/src/tjs_ugr.c ../tjs_rp2350_mculink/src/tjs_mculink_proto.c -o tn20k_sim
./tn20k_sim --qspi-tjs firmware/tjssh_tn20k/tjssh_tn20k.tjs -i
```
