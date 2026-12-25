# TJS V3-ISA フルセットアーカイブ（ツールチェーン＋C99 コンパイラ＋検証スイート＋Tang Nano 20K SoC RTL）

> **RISC型3進CPU/SoC の開発中版です。** 内容は予告なく変わります。CPU と SoC はシミュレーションで確かめたもので、**実機では動かしていません（未検証）**。規模と動作周波数は `見積もり` です。
>
> CPU は2種類あります。[`tjs_v3_tn20/`](tjs_v3_tn20/) が最初の版、[`tjs_v3_tn20p/`](tjs_v3_tn20p/) がパイプラインとキャッシュを持つ版です。動作の基準は、C99 の VM と同じ動きをするパイプライン版です。

12 トリット純 3 進 RISC アーキテクチャ **TJS V3-ISA（v3.0）** のソフトウェア開発環境から FPGA ハードウェア実装までを一式にまとめた統合アーカイブです。

## ディレクトリ構成

```text
tjs_v3_fullset/
├── README.md                  # 本ファイル
├── Makefile                   # トップレベル統合ビルド・検証・合成ターゲット
├── verify_all.sh              # ワンコマンド全検証スクリプト（SW 7段階 + RTL監査 + SoCビルド）
├── tjs_v3/                    # ソフトウェアツールチェーン・C99コンパイラ・検証スイート（88ファイル）
│   ├── src/                   #   tjsv3vm / tjsv3as / tjsv3dis / sgtcc3 (C99)
│   ├── include/               #   tjsv3.h（V3 組み込み関数ヘッダ）
│   ├── samples/               #   アセンブリサンプル 5 本（01〜05_*.tj3a）
│   ├── samples_c/             #   C99 サンプル 5 本（01〜05_*.c）
│   ├── tests/                 #   全81命令網羅(asm_suite) / ISO C99 ctestsuite(50本) / 23,193回乱数オラクル
│   └── docs/                  #   TJS_V3_ISA_Specification.md（全81命令仕様・ベンチマーク）
└── tjs_v3_tn20/               # Tang Nano 20K (GW2AR-LV18QN88C8/I7) フル SoC RTL（33ファイル）
    ├── rtl/                   #   Verilog-2001 全15ファイル（81命令コア・純3進ALU・BSRAM・Wishbone 5スレーブ・UARTローダ）
    ├── tb/                    #   ALU / Core / UARTローダ / Wishbone SoC テストベンチ 4 本
    ├── include/               #   tjsv3_tn20_mmio.h（MMIO 0xF000..0xF04F 定義）
    ├── samples_soc/           #   01_wb_timer_irq.c / 02_multitask_8bank.c（実機・SoC用 C99 デモ）
    ├── constraints/           #   tangnano20k.cst / tangnano20k.sdc（27 MHz・実機ピン制約）
    ├── tools/                 #   tj3_to_mem.py（$readmemh 変換）/ tn20_send_tj3.py（UART 動的書込）
    ├── scripts/               #   lint_and_audit.py / verify_iverilog_diff.py / run_iverilog.sh / synth_yosys_tn20.sh
    ├── tjs_v3_tn20.gprj       #   Gowin EDA プロジェクトファイル
    └── docs/                  #   TN20_Circuit_Design.md（回路設計書・MMIO/UARTローダ仕様）
```

## クイックスタート（Linux / WSL2 Ubuntu）

```bash
# 1. ワンコマンド全検証（gcc + python3 のみで完走、iverilog があれば RTL 差分検証も自動実行）
bash ./verify_all.sh

# 2. C99 リファレンス VM vs iverilog RTL 全 67 バイナリ＋SoC デモ 2 本の一括差分検証（要 iverilog/vvp）
make verify-iverilog

# 3. Tang Nano 20K 向け論理合成・P&R・ビットストリーム生成（OSS CAD Suite: yosys + nextpnr-himbaechel + gowin_pack）
make synth
# または Gowin EDA で tjs_v3_tn20/tjs_v3_tn20.gprj を開いて合成

# 4. Tang Nano 20K 実機へ UART 経由で任意 .tj3 を再合成なしでアップロード＆実行
python3 tjs_v3_tn20/tools/tn20_send_tj3.py /dev/ttyUSB1 tjs_v3_tn20/build_soc/02_multitask_8bank.tj3 --monitor
```

## 主要仕様サマリ

* **ISA**：V3-ISA v3.0（12 トリット平衡三進 `[-265,720, +265,720]`、全 81 実命令、全 27 スロット・ホットエイリアス、8 バンク 31 段スタック、C 案メモリ退避）
* **ソフトウェア検証**：厳格 C99 警告ゼロビルド、VM 単体 65/65、全 81/81 命令動的実行、独立乱数・未定義符号オラクル 23,193/23,193、C99 サンプル 20/20、ISO C99 `ctestsuite` 50/50（ホスト `gcc -std=c99` 完全一致、`.text` -37.1%）
* **ハードウェア RTL（Tang Nano 20K / GW2AR-18）**：Verilog-2001（4,534 行・15 ファイル）、ハードウェア除算器 `/` `%` ゼロ、全内部メモリ単一ポート同期 BSRAM 化（約 2,667 FF［17.1%］／ 18〜20 BSRAM［39〜43%］見積）、Wishbone B4 5 スレーブ（`SysCtrl` / `Timer` / `GPIO` / `UART` / `SPI`）、ハードウェア CRC-32 付き UART `.tj3` ブートローダ搭載
