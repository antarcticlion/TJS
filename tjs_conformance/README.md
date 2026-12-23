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

- **決まった値の試験**：命令表の全 104 命令と、番地指定・シフトの組み合わせ。値、符号欄、フラグ、バイト列（正規形か）、トラップの種類を比べます。
- **乱数の試験**：種は固定です。整数・分数・複素数を、小（6 トリット）・中（17）・大（40）の大きさで試します。
- **自動丸め**：`SET.POL` 0 と +1 の結果を、Python 側の独立したモデルと比べます。
- **スタックの上限**：RTL と SIM について、1 バンク 31 段の境目を試します。
- **局所変数と呼び出し**：呼び出し先が `ENTER` を使っても、戻った後に元の局所変数が見えるかを確かめます。番号の範囲外も試します。
- **トラップからの復帰**：RTL と SIM について、`EPC` が失敗した命令を指し、値を直すと同じ命令をやり直せるかを確かめます。
- **V-Heap の不足**：RTL と SIM について、結果が2つ以上ある命令の途中で不足しても、元の値が残るかを確かめます（試験の V-Heap は 1 KB）。
- **BCT でない 32bit 値**：終わりの印がない値を演算に渡すと `TRAP_ILLEGAL` になるかを確かめます。
- **未定義の符号**：定義のない符号を並べ、すべて `TRAP_ILLEGAL` になるかを確かめます。

命令は次の 4 種類に分類しています。

| 分類 | 意味 |
| :--- | :--- |
| 共通 | 3 者で同じ結果になる |
| VM専用 | TN20K では `TRAP_ILLEGAL`（`LEA`、即値番地の `LOAD`・`STORE` など） |
| TN20K専用 | VM では `TRAP_ILLEGAL`（`W32.*`、`IRQ.*`、`CTX.*`、`R.*`、`LIT.W32`） |
| 別意味 | 番号は同じだが意味が違う（`SYS`、`SET.TH`、`JMP.IND`、`LOAD.D [TOS]` など。番地は VM では整数、TN20K では 32bit 二進） |

## 既知の不一致

`known_mismatches.csv` に、理由と直す手順を付けて登録しています。登録した不一致だけを許し、次の場合は失敗にします。

- 登録のない不一致が出た
- 登録済みの不一致の内容が変わった（観測欄の末尾 8 桁は、不一致の全内容の要約値）
- 登録済みの不一致が解消した（直したら `--update-known` で登録から外す）
- 理由か予定が書かれていない

登録は、不一致が正しいという意味ではありません。手順 4（2026-12-23）で RTL と SIM を VM に合わせ、現在の登録は 0 件です。

## VM と TN20K で違うところ

不一致ではなく、容量の違いです。

| 項目 | VM | TN20K（RTL・SIM） |
| :--- | :--- | :--- |
| 上限なし（`SET.LIM 0`、`SET.POL 2`）の 1 成分 | 128 バイト | RTL は 33 バイト（99 トリット）、SIM は 128 バイト。超えると `TRAP_DIGIT_LIMIT` |
| スタックの段数 | `tjs_vm.h` の設定値 | D-Stack・R-Stack・局所変数とも 1 バンク 31。超えると `TRAP_STACK` |

## 比べていないもの

- トラップで停止したときにスタックへ残る値（V-Heap の不足の試験を除く）。3 者とも命令開始時の深さへ戻します。
- 外部割り込み。`tb_tjs_tn20k_os_boot.v` が扱います。
- `SYS` の各サービスの入出力。
