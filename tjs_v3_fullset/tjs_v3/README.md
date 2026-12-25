# TJS V3-ISA ツールチェーン＆ C99 コンパイラ（`sgtcc3`）＋全命令・C99 検証スイート

ガウス有理数・V-Heap・GC・160 bit 二進 ALU を外し、**12 トリット固定幅の純 3 進演算ユニット**と**全 27 スロット・ホットエイリアス命令圧縮**に絞り込んだ **TJS V3-ISA（v3.0）** の C99 リファレンス VM・アセンブラ・逆アセンブラ、および `sgtcc` ベースの V3-ISA 専用 C99 コンパイラ **`sgtcc3`**、ならびに **全 81 命令網羅アセンブラ試験** と **ISO C99 差分検証スイート（`ctestsuite` 50 本）** の一式です。

## 主な特徴

* **純 3 進 12 トリット演算**（`src/tjs3_trit.c`）：1 トリット全加算器・12 トリット並列加減算・12 サイクル純 3 進乗算（`MUL`/`MUL2`/`MADD`）・12 サイクル純 3 進平衡除算（`DIVMOD`）・4 ステップ 3 トリット厳密除算（`DIVL`）・Bochvar 厳格 12t `TLA.*`（`TLA.ADD3`・明示幅 `DETP`/`DETN` 込）・12t バレルシフトを二進変換なしで実装。
* **全 27 スロット・ホットエイリアス**：1 トライブル（`Tag=00`）27 スロットすべてを動的エイリアスとし、実命令 81 種を 2 トライブル（`Tag=01 -> 00`）に配置。Bank-0 トラップハンドラ（`SET.TH` 対象・`RET.TRAP` ルーチン）は Bank-1 の自動エイリアス化から自動保護。
* **V3-ISA 専用 C99 コンパイラ `sgtcc3`**（`src/sgtcc3*.c`）：ISO C99 整数拡張（`char`/`short`/`int8_t`..`uint16_t` → 12t `int`）、`enum`、コンマ演算子 `,`、構造体ポインタ減算 `p2 - p1`（`DIVL` 縮約）、スタック無漏洩 `switch`（`return`/`continue`/`break`/フォールスルー対応）、再入可能ローカルフレーム（`__gd_dsp`）＋自動 L-Mem 予算スピル、オンデマンド C99 `/`・`%`・ビット演算ランタイムに対応。

## ディレクトリ構成

```text
tjs_v3/
├── Makefile                        # C99 厳格ビルド・テスト定義
├── verify_v3.sh                    # ワンコマンド 7 段階全検証スクリプト（make 不要対応）
├── README.md                       # 本ファイル
├── docs/
│   └── TJS_V3_ISA_Specification.md # V3-ISA＋sgtcc3 完全仕様書
├── include/
│   └── tjsv3.h                     # sgtcc3 標準組み込み関数ヘッダ
├── src/                            # VM・アセンブラ・逆アセンブラ・sgtcc3 本体
├── samples/                        # アセンブリサンプル 5 本（01〜05_*.tj3a）
├── samples_c/                      # C99 サンプル 5 本（01〜05_*.c）
└── tests/
    ├── asm_suite/                  # 全 81 命令・全 27 エイリアス・8 バンク TRAP 網羅試験（4 本）
    ├── ctestsuite/                 # ISO C99 差分検証スイート（00001.c〜00050.c + ctest_helper.h）
    ├── tjs3_oracle_runner.c        # バッチ実行ハーネス
    ├── test_v3_all_insns.py        # 81/81 命令動的実行カバレッジ＆ラウンドトリップ検証
    ├── test_v3_bench.py            # アセンブリ独立オラクル＋圧縮率ベンチマーク
    ├── test_v3_random_oracle.py    # 23,193 回 VM 実行の乱数・未定義符号網羅オラクル
    ├── test_sgtcc3_bench.py        # C99 サンプル 5 本×4 モード＋異常系診断
    └── test_ctestsuite.py          # ホスト gcc -std=c99 との 50/50 差分オラクル検証
```

## ビルド・検証手順

```bash
# ワンコマンド 7 段階全検証（make がなくても gcc + python3 で動作）
bash ./verify_v3.sh

# または make を使用する場合
make test
```

## 検証結果サマリ（Linux x86_64 / gcc 12.2.0 / Python 3.10）

* `[1/7]` C99 厳格コンパイル（`-std=c99 -O2 -Wall -Wextra -Werror -pedantic`）：全 5 バイナリ警告ゼロ
* `[2/7]` 組み込み単体試験（`./build/tjsv3vm --test`）：**65 PASSED, 0 FAILED**
* `[3/7]` 全命令網羅アセンブラ試験（`tests/test_v3_all_insns.py`）：**81/81（100.0%）命令をアセンブル・VM 動的実行・逆アセンブル完全一致確認**（全 27 `@slot`・全 7 `SYS`・8 バンク `TRAP`/`CTX.*`/`RET.TRAP` 込）
* `[4/7]` アセンブリサンプル 5 本×全モード（`tests/test_v3_bench.py`）：出力 100% 一致・ラウンドトリップ 100% 一致
* `[5/7]` 独立乱数・未定義符号網羅オラクル（`tests/test_v3_random_oracle.py`）：**23,193 VM 実行・0 失敗**
* `[6/7]` `sgtcc3` サンプル 5 本×4 モード（`tests/test_sgtcc3_bench.py`）：20/20 出力・ラウンドトリップ一致・異常系 5/5 正常拒否
* `[7/7]` ISO C99 差分検証（`tests/test_ctestsuite.py`）：**50/50 合格**（ホスト `gcc -std=c99 -O2` と `none` / `preset` 両モードで完全一致＋逆アセンブルビット一致、50 本合算 `.text` **22,298 B → 14,025 B [-37.1%]**）
