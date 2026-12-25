# TJS (Ternary Junction Streamer)

> **このブランチ（`V3`）は、RISC型3進CPU/SoC の開発中版です。** V3 は [`tjs_v3_fullset/`](tjs_v3_fullset/) にあります。内容は予告なく変わります。動作はシミュレーションで確かめたもので、**実機では動かしていません（未検証）**。このほかのフォルダは `V2` と同じです。
>
> **This branch (`V3`) is a development version of a RISC-type ternary CPU and SoC.** It is in [`tjs_v3_fullset/`](tjs_v3_fullset/), may change without notice, and has been run only in simulation, not on hardware. The other folders are the same as in `V2`.

**厳密有理数を第一級の型とする VM の設計と、三進符号化の損得の測定**を主題とするプロジェクトです。

分数を丸めずに計算する仮想マシン（VM）を、C コンパイラやアセンブラとともに作り、同じ命令セットを FPGA ボード Tang Nano 20K 向けの Verilog でも実装しています。数値は平衡三進数（各桁が −1・0・+1）で符号化します。

> **English summary**: TJS is a stack VM whose native number type is the exact (Gaussian) rational, encoded in balanced ternary. This repository has the VM, a C99-like compiler, an assembler, a small RTOS, and a Verilog SoC for the Tang Nano 20K with a clock-counting emulator. It also measures where ternary encoding helps and where it does not. Ready-to-run binaries for Linux and Windows are on the [Releases](https://github.com/antarcticlion/TJS/releases) page. Everything so far is verified on a PC and in simulation only; it has not run on real FPGA hardware. The design specification, the instruction set reference manual, the guide to the compiler extensions and the 50-domain test report have English editions (see the table under 文書); the other documents are in Japanese.

## いまの状態

| 項目 | 状態 |
| :--- | :--- |
| ホスト PC 上の VM と道具（ISA v0.7） | 動作する |
| TN20K の SoC（Verilog） | RTL シミュレーションで動作する。**実機では動かしていない（未検証）** |
| Gowin EDA での合成、最大動作周波数 | 【未測定】。回路規模は GW2AR-18 の LUT の約72%（`見積もり`、yosys） |
| V3：RISC型3進CPU/SoC（**開発中版**） | VM・アセンブラ・C コンパイラは動作する。CPU と SoC は RTL シミュレーションで動作する。**実機では動かしていない（未検証）** |
| RP2350B ブリッジ、AG32 アクセラレータ | 模擬環境の試験とシミュレーションだけ。実機では未検証 |

文書では、数値に `実測`、`シミュレーション`、`計算`、`見積もり`、`未検証`、【未測定】の種別を付けています。

**知っておいてほしいこと**

- **三進が常に有利とは限りません。** 分母が $3^k$ の計算と3値論理では有利で、分母が $2^k$ の計算と、格納の単位が同じ二進に対する記憶量では不利でした。詳しくは [比較実験の報告書](docs/TJS_Radix_Comparison_Report.md) にあります。
- **厳密に解けるのは、有理数で計算するためです。** 二進の多倍長有理数でも同じ答えになります。
- **回路が直接扱えるのは、1成分99トリット（約157 bit）までです。** 超えた分はソフトウェアで384トリットまで計算します。

## 例

```c
/* third.c */
#include <ugr.h>
#include <tjsio.h>

int main(void) {
    ugr x = 1q/3 + 1q/7;          /* 厳密な有理数 */
    tjs_puts("1/3 + 1/7 = ");
    tjs_put_ugr(x, FMT_EXACT);
    tjs_puts("\n(1/10 + 2/10 == 3/10) = ");
    tjs_put_int(1q/10 + 2q/10 == 3q/10);
    tjs_puts("\n");
    return 0;
}
```

```text
1/3 + 1/7 = 10/21
(1/10 + 2/10 == 3/10) = 1
```

## ビルド済みの配布物

[Releases](https://github.com/antarcticlion/TJS/releases) から、Linux（x86_64）版か Windows（64ビット）版をダウンロードして展開すると、コンパイルの準備なしで使えます。翻訳済みのサンプルと、上の例の `third.c` も入っています。携帯機 sgnano 向けの `.sgx` もあります（QEMU で確認、実機は【未測定】）。

```sh
tar xzf tjs-v0.7.1-linux-x86_64.tar.gz
cd tjs-v0.7.1-linux-x86_64
bin/sgtcc -Iinclude third.c -o third.tja     # C → アセンブリ
bin/tjsas third.tja -o third.tjs             # アセンブリ → 実行形式
bin/tjsvm --stdio third.tjs                  # 実行
```

macOS などでは、次の節の手順でソースからビルドしてください。

## ソースからの使い方（Linux / WSL2）

必要なもの：gcc、make、python3。RTL シミュレーションには Icarus Verilog（`iverilog`）も使います。

```sh
git clone https://github.com/antarcticlion/TJS.git
cd TJS/tjs_sgx
make all                                     # tjsvm, tjsas, tjsdis, sgtcc

# 上の例を third.c に保存してから

./sgtcc -Iinclude third.c -o third.tja       # C → アセンブリ
./tjsas third.tja -o third.tjs               # アセンブリ → 実行形式
./tjsvm --stdio third.tjs                    # 実行
```

C のサンプルは `tjs_sgx/samples_c/`、アセンブリのサンプルは `tjs_sgx/samples/` にあります。

Tang Nano 20K のエミュレータで、対話型シェル `tjssh` を動かせます。

```sh
cd TJS/tjs_tn20k_soc
gcc -std=c99 -O2 -I../tjs_sgx/src -I../tjs_rp2350_mculink/include -o tn20k_sim \
    sim/tn20k_sim.c ../tjs_sgx/src/tjs_bct.c ../tjs_sgx/src/tjs_ugr.c \
    ../tjs_rp2350_mculink/src/tjs_mculink_proto.c
./tn20k_sim --qspi-tjs firmware/tjssh_tn20k/tjssh_tn20k.tjs -i               # PC の速さのまま
./tn20k_sim --qspi-tjs firmware/tjssh_tn20k/tjssh_tn20k.tjs -i --speed real  # 54 MHz 相当の速さ
```

全試験は `./verify_all.sh` で実行します（`iverilog` があると15分以上かかります）。`iverilog` がないときは、RTL の試験を省きます。

## 構成

| パス | 内容 |
| :--- | :--- |
| [`tjs_sgx/`](tjs_sgx/) | VM（`tjsvm`）、アセンブラ（`tjsas`）、逆アセンブラ（`tjsdis`）、C コンパイラ（`sgtcc`）、サンプル。携帯機 sgnano 向けの `.sgx` もビルドできる（QEMU で確認、実機は【未測定】。[詳細](tjs_sgx/README.md#ビルドと実行)） |
| [`tjs_tn20k_soc/`](tjs_tn20k_soc/) | Tang Nano 20K 向けの SoC（1コア）の Verilog、ブート ROM、ファームウェア、エミュレータ `tn20k_sim`、シェル `tjssh` |
| [`tjs_v3_fullset/`](tjs_v3_fullset/) | **開発中版**。RISC型3進CPU/SoC（V3-ISA v3.0）の VM、アセンブラ、逆アセンブラ、C コンパイラ `sgtcc3`、Tang Nano 20K 向けの Verilog 2種類（最初の版と、パイプライン版） |
| [`tjs_beatos/`](tjs_beatos/) | リアルタイム OS `TJSBEATOS` |
| [`tjs_rp2350_mculink/`](tjs_rp2350_mculink/) | RP2350B と TN20K を22ピンでつなぐブリッジ |
| [`tjs_ag32_rtl/`](tjs_ag32_rtl/) | AGM AG32 向けアクセラレータの Verilog（初期の版。Theory v1.0） |
| [`tjs_conformance/`](tjs_conformance/) | ISA 適合試験。VM・RTL・エミュレータを、独立した Python の期待値と照合する |
| [`tjs_radix_bench/`](tjs_radix_bench/) | 三進と二進の比較実験 |
| [`docs/`](docs/) | 仕様書と報告書（下の表） |
| [`trackers/`](trackers/) | 実装・理論・コンパイラ・指摘事項の管理表（CSV） |
| `verify_all.sh` | 一括検証スクリプト |

## 文書

| 文書 | 内容 |
| :--- | :--- |
| 設計仕様書（日本語：[Markdown](docs/TLA-VM_Setun-Stream_Architecture_Design.md)・[PDF](docs/TLA-VM_Setun-Stream_Architecture_Design.pdf)、English: [Markdown](docs/TLA-VM_Setun-Stream_Architecture_Design_en.md)・[PDF](docs/TLA-VM_Setun-Stream_Architecture_Design_en.pdf)） | 設計、理論（Theory v1.1）、ISA v0.7 の全命令とクロック数、分母の成長と丸めの比較 |
| 命令リファレンスマニュアル（日本語：[Markdown](docs/TJS_ISA_v07_Reference.md)・[PDF](docs/TJS_ISA_v07_Reference.pdf)、English: [Markdown](docs/TJS_ISA_v07_Reference_en.md)・[PDF](docs/TJS_ISA_v07_Reference_en.pdf)） | ISA v0.7 の命令一覧と、各命令の符号・動作・トラップ・クロック・例 |
| `sgtcc` 言語拡張ガイド（日本語：[Markdown](docs/TJS_sgtcc_Extensions.md)・[PDF](docs/TJS_sgtcc_Extensions.pdf)、English: [Markdown](docs/TJS_sgtcc_Extensions_en.md)・[PDF](docs/TJS_sgtcc_Extensions_en.pdf)） | C にない拡張（有理数、三値の比較と分岐、丸め、トラップ、組み込み関数）と、C99 と違うところ |
| 50分野の試験書（日本語：[Markdown](docs/TJS_Math50_Test_Report.md)・[PDF](docs/TJS_Math50_Test_Report.pdf)、English: [Markdown](docs/TJS_Math50_Test_Report_en.md)・[PDF](docs/TJS_Math50_Test_Report_en.pdf)） | 数学・数理物理50分野の試験内容、成績、分野ごとの計算時間 |
| [三進と二進の比較実験](docs/TJS_Radix_Comparison_Report.md) | 速度、記憶量、丸め、回路規模の比較 |
| [TN20K のレジスタ一覧](docs/TJS_TN20K_Register_Map.md) | 番地、割り込み、周辺回路のレジスタ |
| [V1 の既知の不具合と制限](docs/TJS_V1_Known_Limitations.md) | ブランチ `V1`（ISA v0.6）の制限と避け方 |
| [`docs/test_records/`](docs/test_records/) | 試験の実行ログ |

PDF は `docs/build_pdf.sh` で作り直せます（pandoc、LibreOffice、Noto CJK フォント、python3 の lxml が必要）。

## ブランチ

| ブランチ | ISA | 内容 |
| :--- | :---: | :--- |
| `V3` | V3-ISA v3.0 | RISC型3進CPU/SoC の**開発中版**。V1・V2 とは命令セットも CPU の設計も違うので、`V2` の内容と並べて置いてある |
| `V2` | v0.7 | 開発中の版。VM と TN20K の仕様をそろえた |
| `V1` | v0.6 | VM と TN20K の仕様が一部異なる版 |

ISA の版が違う `.tjs` は読み込みません。V3 の実行形式は `.tj3` で、`.tjs` との互換はありません。

## ライセンス

- **ソースコード**（スクリプトを含む）：MIT License — [`LICENSE`](LICENSE)
- **文書**（`docs/` の仕様書・報告書・図、`trackers/`）：Creative Commons Attribution-NoDerivatives 4.0 International (CC BY-ND 4.0) — [`docs/LICENSE`](docs/LICENSE)

---

**署名**: 南極 獅子 / Gemini Neon / Claude Opus / TJS project
