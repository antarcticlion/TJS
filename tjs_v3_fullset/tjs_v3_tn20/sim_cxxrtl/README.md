# yosys による V3 RTL のシミュレーション（`sim_cxxrtl`）

`../rtl` の Verilog を yosys の `write_cxxrtl` で C++ に変換し、C99 リファレンス VM（`../../tjs_v3`）と照合する試験です。元のアーカイブにはなく、取り込みのあとで加えました。

実機では動かしていません（`未検証`）。このページの結果は、断りがなければ `シミュレーション` です。

## 見つかった不具合（`../rtl` は修正済み）

取り込んだ RTL には、次の3件がありました。2026-12-25 に修正しました。

| 番号 | 場所 | 起きていたこと | 修正 |
| :---: | :--- | :--- | :--- |
| 1 | `tjs3_uart_loader.v` | 受信した1バイトを2回読むため、同期の文字列が合わず、UART からの `.tj3` の転送を受け付けない。付属の `tb_tjs3_uart_loader` も2件不合格になり、`iverilog` がある環境では `verify_all.sh` がここで止まる | `rx_fresh` の条件に `!rx_ack` を加えた |
| 2 | `tjs3_wb_uart.v` | 送信を始めた次のクロックでも「送信できる」と答えるため、`SYS PUTI`・`PUTT`・エラー表示の文字が抜ける（`12345` が端子では `135` になる）。付属の試験台は端子の手前で文字を見るので、合格してしまう | `sys_tx_ready` の条件に `!phy_tx_valid` を加えた |
| 3 | `tjs3_core_tn20.v` | プログラムの終わりを越えて命令を読んだときのトラップで、EPC と、復元する SP が、1つ前の命令のものになる。C99 VM は、越えた番地と、そのときの SP を使う | 状態 `ST_FETCH_FAULT` を加え、1クロック後にトラップを起こす |

## C99 VM と RTL の違い（どちらに合わせるかは未決定）

| 場面 | C99 VM | RTL |
| :--- | :--- | :--- |
| トラップの外で `CTX.SET.RET` を実行（呼出元バンク＝自分のバンク） | 値を取り出したあとの一番上に書く | 値を取り出す前の位置に書くので、値は残らない |
| D スタックが満杯のときの `SYS GETC` | 受信文字を読み捨ててからトラップ | 受信文字を残してトラップ |
| スタック不足などでトラップになった命令の命令数 | 数えることがある | 数えない |
| 命令の復号でトラップになったエイリアスの命中数 | 数えない | 数える |

`vm_test` は、この4つを設定 `Ref::vm` で切り替えて照合します。

## 試験の内容

| プログラム | 照合するもの |
| :--- | :--- |
| `vm_test` | C99 VM と参照モデル `v3ref.h`。乱数プログラムを1命令ごとに照合 |
| `alu_test` | `tjs3_alu12` と整数で書いた参照モデル。29演算 |
| `core_test` | `tjs3_core_tn20` と参照モデル。乱数プログラム、割り込み、Wishbone 込み |
| `vm_rtl_test` | `tjs3_core_tn20` と C99 VM。`.tj3` を両方で動かし、出力・終了コード・トラップ・命令数・命中数・D スタック・データメモリを照合 |
| `soc_test` | `tjs3_top_tn20` の端子だけを使い、115,200 bps で `.tj3` を転送し、実行中の出力を受信 |

`v3ref.h` の制御部は RTL を読んで書いたので、独立した答えではありません。C99 VM との一致は `vm_test` で確かめています。

## 結果（2026-12-25）

| 試験 | 量 | 不一致 |
| :--- | :--- | ---: |
| `core_test`、取り込んだ直後の RTL（`V3_STALE=1`） | 乱数プログラム 1,800本 | 0 |
| `core_test`、修正後 | 乱数プログラム 1,800本 | 0 |
| `vm_rtl_test`、取り込んだ直後の RTL | 付属の 67本 | 0 |
| `vm_rtl_test`、修正後 | 付属の 67本 | 0 |

1命令あたりのクロックは、67本の平均で約12.4です。

回路規模（`見積もり`、yosys 0.72 の `synth_gowin`、SoC 全体、LUT1～4 と ALU の合計）は、不具合3件の修正後で **15,557**、GW2AR-18 の 20,736 の 75.0% です（修正前は 15,744、75.9%）。`../docs/TN20_Circuit_Design.md` にある見積もり（3,200～4,800）より大きな値です。最も大きいのはコアで、トラップの処理が約100か所に展開されることが主な原因です。小さくした版は `../../tjs_v3_tn20p` にあります。

## 使い方

yosys（0.72 で確認）、`g++`、`python3` が必要です。

```sh
YOSYS=yosys CXXRTL_INC=<yosys の share>/include/backends/cxxrtl/runtime ./run_yosys.sh OUT_DIR [RTL_DIR]
```

- `RTL_DIR` を付けると、`../rtl` の代わりに、そのフォルダの RTL を試験します。
- 不具合3がある RTL を試験するときは、環境変数 `V3_STALE=1` を付けると、参照モデルも同じ動作になります。
- yosys の FSM 抽出は、この設計では内部の検査で止まります（`consteval.h:136`）。このため、合成では `fsm_encoding` を `none` にします。付属の `synth_yosys_tn20.sh` にはこの回避策が入っていません。
- WASM 版の yosys（YoWASP、`pip install yowasp-yosys`）では、最後の合成が `call stack exhausted` で止まることがあります。WASM の既定のスタックが足りないためで、回路の誤りではありません（組み合わせ回路の輪は、yosys の `scc` で 0個）。次の内容を `yosys_deep.py` に保存し、`python3 yosys_deep.py "$@"` を実行するシェルスクリプトを `YOSYS` に指定すると、最後まで通ります。

```python
import sys, wasmtime
class Config(wasmtime.Config):
    def __init__(self):
        super().__init__(); self.max_wasm_stack = 1900 << 10     # 2 MB 未満にする
wasmtime.Config = Config
from yowasp_yosys import run_yosys
sys.exit(run_yosys(sys.argv[1:]))
```
