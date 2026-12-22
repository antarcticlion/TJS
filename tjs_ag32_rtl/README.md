# TJS AG32 (AGRV2K) FPGA Accelerator RTL v0.1

AGM **AG32（AG32VF407 / AG32VF303 / AGRV2K：248 MHz RV32IMAFC＋2,112 LUT4 FPGA）** 向けの
**TJS（Trenary Junction Streamer）Phase 5 ハードウェアアクセラレータ Verilog-2001 実装**です。
**TJS Theoretical Specification v1.0** に合わせて作った版です。Theory v1.1 の変更（`TLA.ADD3`、幅つきの `TLA.DETP`・`TLA.DETN`）には対応していません。LUT 数と FF 数は手計算の `見積もり` で、実機での動作は【未測定】です。`tjs_trit_fa.v` だけは yosys で LUT4 に割り当てた結果があり、1 個あたり 16 個（`見積もり`）と、手計算の約 10 個より多くなりました。ほかのモジュールは合成していません。

## ディレクトリ構成

| ファイル | 役割 | 推定 LUT4 | 推定 FF |
| :--- | :--- | :---: | :---: |
| `rtl/tjs_trit_fa.v` | 1 トリット平衡三進全加算器（Bochvar 厳格 NaN） | ~10 × 3 = 30 | 0 |
| `rtl/tjs_tla_slice.v` | 1 トリット 4 値 Bochvar TLA（`MIN/MAX/MUL/CONS/NEG/DETP/DETN`） | ~10 × 3 = 30 | 0 |
| `rtl/tjs_tribble_codec.v` | 1 トリブル $\leftrightarrow$ 符号付き 5bit 2 進変換＋`CTZ`/`MSB`/`3^k` 検出 | ~42 | 0 |
| `rtl/tjs_trit_shifter.v` | 12 トリット（4B インライン）バレルシフタ＋任意長ストリームファンネルシフタ | ~125 | 0 |
| `rtl/tjs_stream_alu.v` | 3 トリット並列ストリーム ALU＋1 パス `CMP`＋`3^k`／`CTZ` ライブ追跡 | ~75（制御＋上記60） | 29 |
| `rtl/tjs_ag32_ahb_top.v` | AG32 ネイティブ AHB-Lite スレーブ（`0x6000_0000`・0 ウェイト・パック 1 書込対応） | ~165 | 132 |
| **合計（1-Tribble 標準構成）** | **2,112 LUT4 中 約 467 LUT4（約 22%）、BRAM 0 個** | **~467 / 2,112** | **161** |

- `tb/tb_tjs_ag32.v`：Verilog-2001 自己検証テストベンチ（`iverilog` / `verilator` / Supra 対応）
- `fw/tjs_ag32_hw.h`：AG32 RISC-V 側 C99 MMIO ドライバ（`0x6000_0000`）
- `supra/tjs_ag32.ve`：Supra プロジェクト設定テンプレート

## シミュレーション手順（Linux / WSL2）

```sh
iverilog -g2001 -Wall -o sim_ag32 rtl/*.v tb/tb_tjs_ag32.v
vvp sim_ag32
```
