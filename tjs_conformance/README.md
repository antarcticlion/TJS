# ISA 適合試験

同じ命令列を次の 3 者で実行し、Python の `fractions` で独立に求めた期待値と比べます。

| 記号 | 対象 | 実行方法 |
| :--- | :--- | :--- |
| `VM` | `tjs_sgx/src/tjs_vm.c` | `run_vm.c` |
| `RTL` | `tjs_tn20k_soc/rtl/core/tjs_core_3t_wb.v` | `tb_core_batch.v`（Icarus Verilog） |
| `SIM` | `tjs_tn20k_soc/sim/tn20k_sim.c` | `run_sim.c` |

```bash
python3 tjs_conformance/isa_conformance.py                 # 試験（verify_all.sh の段階 6 と同じ）
python3 tjs_conformance/isa_conformance.py --show ROUND.Q  # 名前に ROUND.Q を含む試験の結果を表示
python3 tjs_conformance/isa_conformance.py --update-known  # 登録簿を今回の結果で書き直す
```

Icarus Verilog がないと、RTL の照合は省略します。省略を失敗として扱うには `--require-rtl` を付けます。起動方法は環境変数 `IVERILOG` と `VVP` で変えられます。

## 試験の内容

- **決まった値の試験**：命令表の全 109 命令と、シフトの組み合わせ。値、符号欄、フラグ、バイト列（正規形か）、トラップの種類を比べます。
- **乱数の試験**：種は固定です。整数・分数・複素数を、小（6 トリット）・中（17）・大（40）の大きさで試します。
- **自動丸め**：`SET.POL` 0 と +1 の結果を、Python 側の独立したモデルと比べます。
- **スタックの上限**：1 バンク 31 段の境目を試します。
- **局所変数と呼び出し**：呼び出し先が `ENTER` を使っても、戻った後に元の局所変数が見えるかを確かめます。番号の範囲外も試します。
- **トラップからの復帰**：`EPC` が失敗した命令を指し、値を直すと同じ命令をやり直せるかを確かめます。
- **V-Heap の不足**：結果が2つ以上ある命令の途中で不足しても、元の値が残るかを確かめます（試験の V-Heap は 1 KB）。
- **BCT でない 32bit 値**：終わりの印がない値を演算に渡すと `TRAP_ILLEGAL` になるかを確かめます。
- **未定義の符号**：定義のない符号を並べ、すべて `TRAP_ILLEGAL` になるかを確かめます。

3 者は同じ試験を受けます。ISA v0.7 では、どの命令も 3 者で同じ結果になります。命令ごとの対象の区別（「VM専用」「TN20K専用」「別意味」）は、ブランチ `V1`（ISA v0.6）までのものです。

## ソフトウェア Bignum の試験

`bignum_conformance.py` は、演算器の上限（1成分99トリット、途中の計算160 bit）を超える値で、`tjs_sgx/include/tjsbig.h` を Python の `fractions` と照合します。全演算命令を乱数の値（1成分384トリットまで）で試し、フラグ、符号欄、バイト列、トラップの種類を比べます。

```bash
python3 tjs_conformance/bignum_conformance.py BIN_DIR --cases 600 --sim tn20k_sim
```

`BIN_DIR` は `sgtcc`・`tjsas`・`tjsvm` のある場所です。1本のプログラムで40件ずつ試します。RTL では1つの演算に数分かかるため、選んだプログラムだけを `tjs_tn20k_soc/tools/tjs_rtl_run.py` で実行します。

`bignum_clocks.c` は、演算ごとのクロック数を測るプログラムです。

## 50分野の計算時間

`math50_clocks.py` は、`tjs_sgx/samples_c/11`〜`18` を VM とエミュレータで動かし、出力を期待値と比べたうえで、分野ごとのクロック数、V-Heap の使用量、ソフトウェア Bignum の呼び出し回数を表にします。

```bash
python3 tjs_conformance/math50_clocks.py BIN_DIR tn20k_sim --out /tmp/m50
```

`--out` には、翻訳した `.tjs` が残ります。結果は `docs/TJS_Math50_Test_Report.md` の3章と6章にあります。

## 既知の不一致

`known_mismatches.csv` に、理由と直す手順を付けて登録しています。登録した不一致だけを許し、次の場合は失敗にします。

- 登録のない不一致が出た
- 登録済みの不一致の内容が変わった（観測欄の末尾 8 桁は、不一致の全内容の要約値）
- 登録済みの不一致が解消した（直したら `--update-known` で登録から外す）
- 理由か予定が書かれていない

登録は、不一致が正しいという意味ではありません。手順 4（2026-12-23）で RTL と SIM を VM に合わせ、現在の登録は 0 件です。

## 比べていないもの

- トラップで停止したときにスタックへ残る値（V-Heap の不足の試験を除く）。3 者とも命令開始時の深さへ戻します。
- 外部割り込み。`tb_tjs_tn20k_os_boot.v` が扱います。
- 周辺回路。VM と SIM は `tjs_sgx/tests/check_samples.py`、RTL は `tb_tjs_tn20k_soc.v` が扱います。
- ホスト VM の、エラー以外の表示と終了コード。
