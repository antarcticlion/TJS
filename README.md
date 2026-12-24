# TJS (Ternary Junction Streamer) — 統合プロジェクト (v2.7)

**厳密有理数を第一級の型とする VM の設計と、三進符号化の損得の測定**を主題とするプロジェクトです。二進符号化との比較は `docs/TJS_Radix_Comparison_Report.md` にまとめました。

平衡三進法（BCT）・3値論理代数（TLA、`NaN` は Bochvar 型の厳格伝播）・単一ガウス有理数（UGR）に基づく
**TJS 仮想マシン／ツールチェーン（純 BCT ISA v0.7）／C99 拡張コンパイラ／RTOS（`TJSBEATOS`）／Tang Nano 20K 実機ブート対応 SoC RTL＆高速 C99 実機エミュレータ（`tn20k_sim`）／対話型シェル（`tjssh`）／RP2350B 22ピン MCULINK スタンドアロンブリッジ** の全管理物・最新実装を一括収録したオープンソースプロジェクトです。

## ディレクトリ構成

| パス | バージョン | 内容 |
| :--- | :---: | :--- |
| `verify_all.sh` | **v2.7** | WSL2 / Linux 8 段階一括自動検証スクリプト（C99 ツールチェーン＋RTOS＋RP2350B＋全ファーム＋`tn20k_sim` 5本実機ブート＋全 4 本 `iverilog` TB） |
| `tjs_radix_bench/` | **1.0** | 三進と二進の比較実験：同じ VM で格納形式と整数演算だけを替えて測る。結果は `docs/TJS_Radix_Comparison_Report.md` |
| `tjs_conformance/` | **1.1** | ISA 適合試験：VM・RTL・`tn20k_sim` を、独立した Python の期待値と照合する。既知の不一致は `known_mismatches.csv` に理由つきで登録 |
| `docs/TLA-VM_Setun-Stream_Architecture_Design.md` | **ISA v0.7 / Theory v1.1** | 概念設計・AG32 協調設計（v0.x の記録）・第3部 Theory v1.1（`THY-001`〜`014`）・第4部 ISA v0.7（v0.6 の全命令の表を含む）・第5部 分母成長の代表的な 4 パターンと丸め方式の比較 |
| `docs/TLA-VM_Setun-Stream_Architecture_Design.pdf` | **ISA v0.7 / Theory v1.1** | 上記設計仕様書のPDF版（`docs/build_pdf.sh` で再ビルド可能） |
| `docs/TJS_Math50_Test_Report.md` | **1.3** | 数学・数理物理 50 分野の試験書：試験内容・合格条件・試験成績（ホスト 101/101、VM・TN20K のエミュレータ・RTL 各 57/57）と、分野ごとの計算時間。実機では未試験 |
| `docs/TJS_Math50_Test_Report.pdf` | **1.3** | 同・試験書の PDF 版（`docs/build_pdf.sh` で再ビルド可能） |
| `docs/test_records/` | 2026-12-24 | 50 分野の試験と、丸め方式の比較（K-01）の実行ログ |
| `docs/plot_chaos_tradeoff.py`・`plot_growth.py` | — | 設計仕様書の図を、測定記録と計算から作る |
| `docs/TJS_V1_Known_Limitations.md` | 2026-12-24 | `V1` の既知の不具合と制限：VM と TN20K の違い、避け方、確認方法 |
| `docs/TJS_TN20K_Register_Map.md` | v0.3 | Tang Nano 20K（1コア）Wishbone B4 アドレスマップ・IRQ/DREQ・全レジスタ仕様 |
| `trackers/TJS_01_Implementation_Tracker.csv` | 最新 | 実装管理表（`IMP-001`〜`IMP-064` まで記載） |
| `trackers/TJS_02_Theory_Tracker.csv` | v1.1 | 理論仕様管理表（`THY-001`〜`THY-014`） |
| `trackers/TJS_03_SGTCC_C99_Tracker.csv` | v0.3 | `sgtcc` C99 拡張コンパイラ管理表（`C99-001`〜`C99-014`、`W32<->BCT` 対応済） |
| `trackers/TJS_04_Review_Items.csv` | 2026-12-23 | 仕様・文書への指摘（E・C・D 項目）の対応記録 |
| `tjs_sgx/` | **v1.0** | **sgnano 向け完全 SW 基盤（ISA v0.7：TN20K と同じ仕様のホスト VM）**（`tjsvm`/`tjsas`/`tjsdis`/`sgtcc`、内蔵試験 194/194、ASM 6本、C99 19本、ソフトウェア Bignum） |
| `tjs_beatos/` | **v0.2** | **`TJSBEATOS` RTOS カーネル＋MCULINK クライアント**（57/57 PASS＋TN20K HAL 警告ゼロ確認） |
| `tjs_tn20k_soc/` | **v0.9** | **Tang Nano 20K 3t TJS SoC（1コア）＋高速 C99 実機エミュレータ（`sim/tn20k_sim.c`）＋対話型シェル（`firmware/tjssh_tn20k/`）**（`tjs_core_3t_wb` v0.9、ISA v0.7・`tb_tjs_tn20k_soc` Test 1..18・`tjsbeatos_tn20k.tjs`・`tjs_tn20k_swd.cfg`・`tjs_pack_qspi.py`・Gowin `build_tn20k.tcl`） |
| `tjs_rp2350_mculink/` | **v0.2** | **RP2350B 22ピン MCULINK PIO ドライバ＆スタンドアロンブリッジファームウェア**（`main_rp2350_bridge.c` UF2 対応：USB-CDC＋64KB RAMDisk `TJSF`＋RTC＋GPIO_EX＋`mculink_8b.pio`） |
| `tjs_ag32_rtl/` | **v0.1** | **AGM AG32（2,112 LUT4）向け AHB-Lite アクセラレータ RTL**（6モジュール・~467 LUT4・自己検証TB・C99ドライバ） |

## クイックスタート（WSL2 / Linux）

```sh
git clone https://github.com/antarcticlion/TJS.git
cd TJS
./verify_all.sh

# 設計仕様書・試験書の PDF をビルドする:
./docs/build_pdf.sh

# 対話型シェル tjssh を PC 上の実機エミュレータで直接操作する:
cd tjs_tn20k_soc
/tmp/tjs_tn20k_sim --qspi-tjs firmware/tjssh_tn20k/tjssh_tn20k.tjs -i               # 制限なし
/tmp/tjs_tn20k_sim --qspi-tjs firmware/tjssh_tn20k/tjssh_tn20k.tjs -i --speed real  # 54 MHz の実機と同じ速さ
```

---

**署名**: 南極 獅子 / Gemini Neon / Claude Opus / TJS project  
**日付**: 2026年12月22日

## リポジトリ

- GitHub: <https://github.com/antarcticlion/TJS>

## ライセンス

- **ソースコード**（`tjs_sgx/`、`tjs_beatos/`、`tjs_tn20k_soc/`、`tjs_rp2350_mculink/`、`tjs_ag32_rtl/`、`verify_all.sh`、`docs/build_pdf.sh` 等のスクリプトを含む）: **MIT License** — [`LICENSE`](LICENSE)
- **ドキュメント**（`docs/` 配下の設計仕様書・試験書・図版、`trackers/` 等）: **Creative Commons Attribution-NoDerivatives 4.0 International (CC BY-ND 4.0)** — [`docs/LICENSE`](docs/LICENSE)
