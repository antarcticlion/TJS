# パイプライン版 V3 コアと SoC（`tjs_v3_tn20p`）

署名：南極 獅子 / Gemini Neon / Claude Opus / TJS project

V3-ISA v3.0 の2つ目の RTL です。元の版 `../tjs_v3_tn20` と並べて置いてあり、元の版は変えていません。ISA は同じで、同じ `.tj3` が動きます。

- 取り出し → 復号 → 実行のパイプラインと、命令1KB＋データ1KBのキャッシュ
- Wishbone B4（32ビット）に、SDRAM 8MB、高速メモリ（BSRAM、16,384語）、周辺回路を接続
- 設計の内容と測定結果は [docs/TN20P_Pipeline_Design.md](docs/TN20P_Pipeline_Design.md)

実機では動かしていません（`未検証`）。

## ファイル

| 場所 | 内容 |
| :--- | :--- |
| `rtl/tjs3p_core.v` | コア（81命令） |
| `rtl/tjs3p_cache.v` | キャッシュコントローラ |
| `rtl/tjs3p_cpu.v` | コアとキャッシュをまとめたもの。Wishbone マスタ |
| `rtl/tjs3p_sdram.v`、`rtl/tjs3p_fast.v` | SDRAM 制御、高速メモリ |
| `rtl/tjs3p_loader.v` | UART からの `.tj3` ローダー |
| `rtl/tjs3p_top.v` | SoC と端子。周辺回路は `../tjs_v3_tn20/rtl` のものを使う |
| `rtl/tjs3p_lib.v` | メモリ、三進の加算器と変換 |
| `sim/` | 試験プログラム |
| `scripts/` | 試験と合成のスクリプト |
| `constraints/` | 端子とクロックの制約 |

## 使い方

```sh
# yosys（0.72 で確認）によるシミュレーション。C99 VM と参照モデルに照合する
YOSYS=yosys scripts/run_yosys.sh OUT_DIR

# iverilog によるシミュレーション。端子から .tj3 を送り、V2 の SDRAM 模型につないで動かす
scripts/run_iverilog.sh PROG.tj3

# 合成。NEXTPNR を付けると、配置配線と動作周波数の見積もりまで行う
YOSYS=yosys NEXTPNR=nextpnr-himbaechel scripts/synth.sh OUT_DIR
```

WASM 版の yosys を使うときは、`CXXRTL_INC` に、その中の `include/backends/cxxrtl/runtime` を指定します。

## 使うときの注意

- **電源を入れた直後は、コアは止まっています。** SDRAM にプログラムがないためです。`../tjs_v3_tn20/tools/tn20_send_tj3.py` で `.tj3` を送ると動き出します。
- データは 81,920語まで使えます。語 0～65,535 が SDRAM、65,536～81,919 が高速メモリです。
- 語 61,440～61,695 への `LOAD.W`・`STORE.W` は周辺回路に届きます。この範囲に変数を置かないでください。
