# TJS V3-ISA Tang Nano 20K（GW2AR-LV18QN88C8/I7）フル SoC 回路設計書（Phase 1–4 完了版）

**対象アーキテクチャ**: TJS V3-ISA v3.0（12 トリット純 3 進 RISC ＋ 全 27 スロット・ホットエイリアス）  
**ターゲット FPGA**: Gowin Tang Nano 20K（GW2AR-LV18QN88C8/I7、20,736 LUT4 / 15,552 FF / 46 × 18 Kb BSRAM / 27 MHz 発振器）  
**HDL 規格**: Verilog-2001（IEEE 1364-2001、`iverilog -g2001`・Yosys `synth_gowin`・Gowin EDA `.gprj` 対応、除算／剰余演算子ゼロ）

---

## 1. SoC 構成とモジュール一覧（全 15 RTL ファイル・4,534 行）

| ファイル | モジュール | 役割 |
| :--- | :--- | :--- |
| `rtl/tjs3_tn20_pkg.v` | マクロ定義 | 全 81 命令の純 BCT 符号（`src/tjs3_isa.c` と 81/81 バイト一致監査済）・タグ・トラップ／SYS 定数 |
| `rtl/tjs3_sp_bsram.v` | `tjs3_sp_bsram` | 単一ポート同期 BSRAM プリミティブ（非同期リセットなし・`syn_ramstyle="block_ram"` 指定） |
| `rtl/tjs3_bct_conv.v` | `tjs3_byte_to_slot` 等 5 モジュール | スロット変換・2/3t エイリアス検証・除算器不使用 BCT↔20bit 変換（`(x*349526)>>20`）・32 エントリ LUT |
| `rtl/tjs3_alu12.v` | `tjs3_alu12` ほか 7 モジュール | 100% 純 3 進 12t ALU / `TLA.*` / シフタ / `MUL2` / `MADD` / `DIVMOD` / 除算器不使用 `DIVL` |
| `rtl/tjs3_alias_bsram.v` | `tjs3_alias_bsram` | 単一ポート 8 バンク × 27 スロット BSRAM＋8×27b 有効マスク FF（1 サイクル `ALIAS.UNMAP`） |
| `rtl/tjs3_core_tn20.v` | `tjs3_core_tn20` | 全 81 命令・C99 VM 厳密一致・BSRAM-Clean・Wishbone B4 マスタ内蔵 V3 コア（全 30 箇所の同期読出に `ram_wait` 実装） |
| `rtl/tjs3_uart.v` | `tjs3_uart` | 27 MHz → 115,200 bps 8N1 UART TX/RX（`CLK_DIV=234`、2-FF 同期） |
| `rtl/tjs3_wb_intercon.v` | `tjs3_wb_intercon` | 1 マスタ → 5 スレーブ Wishbone B4 インタコネクト（未マップ `0x50..0xFF` は `m_err_o` → `TRAP_MEM`） |
| `rtl/tjs3_wb_sysctrl.v` | `tjs3_wb_sysctrl` | MMIO `0xF000`: SoC ID (`3003`)・`insn_cnt` / `alias_hit_cnt` / `cycle_cnt`・IRQ 集約／マスク・現在バンク |
| `rtl/tjs3_wb_timer.v` | `tjs3_wb_timer` | MMIO `0xF010`: 18 bit プリスケーラ＋オートリロード比較タイマ＋`RW1C`＋ハードウェア `irq_o` |
| `rtl/tjs3_wb_gpio.v` | `tjs3_wb_gpio` | MMIO `0xF020`: 6 LED（ハードウェア状態／SW 制御切替）・ボタン同期・8 bit 拡張 GPIO |
| `rtl/tjs3_wb_uart.v` | `tjs3_wb_uart` | MMIO `0xF030`: `SYS`・Wishbone MMIO・UART ブートローダで物理 `tjs3_uart` を共有する制御ブリッジ |
| `rtl/tjs3_wb_spi.v` | `tjs3_wb_spi` | MMIO `0xF040`: 8 bit SPI Mode 0 マスタ（Tang Nano 20K オンボード TF/SD スロット：CS=81, MOSI=82, SCK=83, MISO=84、SCK 立上り直接サンプル） |
| `rtl/tjs3_uart_loader.v` | `tjs3_uart_loader` | **ハードウェア UART `.tj3` ブートローダ**（`AA 55 AA 55` 同期・64B ヘッダ検証・ハードウェア IEEE 802.3 CRC-32・BSS 0 クリア・`OK\n`/`ER\n` 応答・`core_rst_n_o` 自動再起動） |
| `rtl/tjs3_top_tn20.v` | `tjs3_top_tn20` | Tang Nano 20K フル SoC トップ（POR 255 clk＋アクティブハイ S1 リセット＋Code 16 KB＋Data 4K×24b BSRAM＋Wishbone 5 スレーブ＋UART ローダ） |

---

## 2. Wishbone B4 MMIO マップ（`include/tjsv3_tn20_mmio.h`）

| ベース番地（10進 / 16進） | スレーブ | 主なレジスタ |
| :--- | :--- | :--- |
| `61440` (`0xF000`) | `SysCtrl` | `+0 ID (3003)`, `+1/+2 INSN`, `+3/+4 ALIAS`, `+5/+6 CYC`, `+7 IRQ_STAT`, `+8 IRQ_MASK`, `+9 BANK` |
| `61456` (`0xF010`) | `Timer` | `+0 CNT`, `+1 CMP`, `+2 PRESC`, `+3 CTRL (EN/IRQ/AUTO)`, `+4 STAT (RW1C)` |
| `61472` (`0xF020`) | `GPIO` | `+0 LED`, `+1 BTN`, `+2 OUT`, `+3 DIR`, `+4 IN`, `+5 LED_MODE` |
| `61488` (`0xF030`) | `UART` | `+0 TX (WO)`, `+1 RX (RO, 空時 -1)`, `+2 STAT`, `+3 CTRL (RX_IRQ_EN)` |
| `61504` (`0xF040`) | `SPI (TF/SD)` | `+0 TXRX (RW)`, `+1 STAT (BUSY/DONE)`, `+2 CTRL (bit0=CS_N, bits[15:8]=CLK_DIV)` |

---

## 3. Tang Nano 20K 実機ピン制約（`constraints/tangnano20k.cst`・`tjs_v3_tn20.gprj`）

* `clk_27m`: Pin 4（27 MHz オンボード水晶）
* `rst_btn`（S1）: Pin 88、`btn_user`（S2）: Pin 87（いずれも **アクティブハイ**・`PULL_MODE=DOWN`、電源投入時は内蔵 8 bit POR カウンタで自動解除）
* `uart_tx`: Pin 69、`uart_rx`: Pin 70（オンボード BL616 USB-UART）
* `sd_cs_n`: Pin 81、`sd_mosi`: Pin 82、`sd_sck`: Pin 83、`sd_miso`: Pin 84（オンボード TF/SD カードスロット SPI モード）
* `led_n[0..5]`: Pins 15..20（アクティブロー 6 LED）

---

## 4. リソース規模見積もり（GW2AR-18 対象・実合成 `未検証`）

* **フリップフロップ（実数カウント）**：**2,667 FF**（全 15,552 FF の **17.1%**）
* **BSRAM（18 Kb × 46 個中、`見積もり`）**：**18〜20 BSRAM**（Code 8＋Data 6＋`dstack`/`rstack`/`lmem`/`alias` 4、全ペリフェラル＋UART ローダは追加 BSRAM **0 個**）
* **LUT4 / DSP（`見積もり`）**：約 **3,200〜4,800 LUT4**（全 20,736 LUT4 の約 **15〜23%**）／ **2〜3 DSP**

---

## 5. 検証状況

* **検証済み（`シミュレーション`）**：
  * `scripts/lint_and_audit.py`：全 19 `.v` ファイル・25 モジュール・60 インスタンスの Verilog-2001 構文・除算器ゼロ・BSRAM 推論適合・全 30/30 `ram_wait` タイミング・81/81 命令一致・2,000 件 ALU 数式シャドウ検証を通過。
  * `tjs_v3_tn20.gprj` XML 構文および全 17 参照ファイル存在確認を通過。
  * 実 `sgtcc3` ビルド済み C99 SoC デモ 2 本をサイクル精度 5 スレーブ Wishbone SoC コシミュレーションで完走確認：
    * `samples_soc/01_wb_timer_irq.c`（`--alias=preset`）：`SOC:3003,1,0,240,5,5,1,1\n`（Bank-0 Timer 割込 5 回・エイリアスヒット 500 回）
    * `samples_soc/02_multitask_8bank.c`（`--alias=none`）：`MT:3003,1,2,30,30,90,1\n`（Bank-0 スケジューラ ISR 22 回による Bank-1 Task A ↔ Bank-2 Task B プリエンプティブ切替＋SPI Mode 0 `0x5A` ループバック確認）
* **未検証（`未検証`）**：
  * 本環境には `iverilog` / `yosys` / `nextpnr-himbaechel` / Gowin EDA が未導入のため、WSL2 または Gowin EDA での `python3 scripts/verify_iverilog_diff.py --sw-dir ../tjs_v3`・`bash scripts/synth_yosys_tn20.sh`・Tang Nano 20K 実機動作確認が必要。
