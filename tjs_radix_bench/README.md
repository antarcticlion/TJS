# 三進と二進の比較実験

同じ TJS の VM（`tjs_vm.c`）、同じ有理数の手順（`tjs_ugr.c`）、同じコンパイラと課題プログラムを使い、**数値の格納形式と整数演算だけ**を替えて測る。VM などのソースは、測定したコミット `b05f76e` のものを `build.py` が git から取り出して使う。その後の出荷版は T20 を内部に採用したため、作業中のソースは使わない。課題プログラム（`progs/`）と試験用のコードも ISA v0.6 の VM に合わせてあり、ISA v0.7 には移していない。`compare_vms.py` に渡す `.tjs` も、両方の VM が読める版で作る。

| 版 | 格納形式 | 整数演算 | 目的 |
| :-- | :--- | :--- | :--- |
| T | BCT（1B＝2bitタグ＋3トリット） | 測定時の出荷版 `tjs_bct.c` | 基準 |
| B1 | 1B＝2bitタグ＋二進6bit（2の補数） | T と同じバイト単位の手順 | 基数だけの差 |
| T20 | 32bit語＝平衡三進20桁（±(3^20−1)/2） | 32bit語の筆算、除算は Knuth D | 計算単位の差を除いた三進 |
| B2 | 32bit語の二進（符号＋絶対値） | 除算と GCD は T20 と同じソース | 実用的な二進 |
| G | B2 と同じ | GMP | 正しさの照合と速度の参考 |

名前の末尾に `f` が付く版は、分数を読み出すたびに行う約分を省いたもの（格納時に約分済みなので、結果は変わらない）。出荷版の VM は、測定後にこの動作へ変更した。末尾に `f` のない版は、測定した時点（コミット `8785cea`）の動作を保つ。

`T20p` と `B2p` は公平さの確認用で、相手の基数のべき（T20p は 2^k、B2p は 3^k）の分母でも GCD を省く。

## T20 と B2 の格納形式（32bit、リトルエンディアン）

先頭の語の下位2bitで区別する。

| 下位2bit | 種類 | 残りの30bit |
| :-- | :--- | :--- |
| `00` | 小さな整数 | 符号つき30bit |
| `01` | 小さな分数 | 分子 符号つき15bit、分母15bit |
| `10` | 大きな値の見出し | bit2 Nr の符号、bit3 Ni の符号（T20 では0）、bit4 予備、bit5–13 Nr、bit14–22 Ni、bit23–31 D の語数 |
| `11` | ERR | なし |

`10` のときは Nr、Ni、D の語が、下の桁から順に続く。語数0は Ni＝0、D＝1 を表す。

## 条件

- 1成分の容量は全版256B（出荷版は128B）。桁数の制限は外している（`policy(bignum)`）。
- 命令コード、分岐の距離、即値は全版 BCT のまま。`LIT.S` の値だけを各版の形式で置く。
- 二進の版の「基数のべきの近道」は 2^k に対して働く。`ROUND.T` の意味（3^k）は全版で同じ。

## 実行方法

```sh
python3 build.py BUILD                       # 必要なもの: gcc、GMP
python3 check_kernels.py BUILD [種]          # 整数演算を Python の整数と照合
python3 check_programs.py BUILD              # 課題12本を expected.py（fractions のみ）と照合
python3 measure.py BUILD results kernels 5   # 演算ごとの時間
python3 measure.py BUILD results programs 15 # 課題全体の時間
python3 measure.py BUILD results profile     # サイズ、ヒープ、GC、時間の内訳
python3 rounding_equal_bytes.py              # 合計バイト数を揃えた丸めの比較（計算）
python3 synth.py YOSYS_SITE OUT              # rtl/ の合成（yowasp-yosys）
python3 report_tables.py                     # results/ から報告書用の表を出力
python3 compare_vms.py 旧tjsvm 新tjsvm 9 *.tjs # 出荷版 VM の新旧の時間。結果は results/shipped_vm_t20.txt
```

測定前の予想は `PREDICTIONS.md`、結果は `../docs/TJS_Radix_Comparison_Report.md`。
