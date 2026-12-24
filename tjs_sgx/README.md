# TJS for sgnano v1.0 (VM + tjsas + tjsdis + sgtcc C99 Compiler)

**TJS (Ternary Junction Streamer)** の全ツールチェーン（`tjsvm.sgx` / `tjsas.sgx` / `tjsdis.sgx` / **`sgtcc.sgx`**）統合パッケージです。

## 生成される SGX バイナリ（4 本）

| バイナリ | FLAGS | STACK | 役割 |
| :--- | :---: | :---: | :--- |
| **`tjsvm.sgx`** | `9` (`ESC_KEY \| FULL_TEXT`) | 32 KB | TJS 仮想マシン（ISA v0.7、標準 I/O・80×30 画面 I/O 切替、REPL、`--test` 194件） |
| **`tjsas.sgx`** | `4` (`WAIT_KEY`) | 32 KB | 多パス固定点緩和アセンブラ（`.tja` → 256B ヘッダ＋CRC-32 付き `.tjs`。`.code`・`.data`・`.bss`・`.include`） |
| **`tjsdis.sgx`** | `4` (`WAIT_KEY`) | 32 KB | 単一 BCT ストリーム・リーダ逆アセンブラ（通常注釈出力＆`--emit-tja` 往復出力） |
| **`sgtcc.sgx`** | `4` (`WAIT_KEY`) | 32 KB | **C99＋トレナリ／UGR 拡張コンパイラ**（`.c` → `.tja` アセンブリ出力。`--lib` でアセンブラ用のライブラリ） |

## ISA v0.7 での変更

ホスト VM の仕様を Tang Nano 20K の SoC に合わせました。同じ `.tjs` が、VM、エミュレータ `tn20k_sim`、RTL で同じ結果になります。仕様は設計仕様書（`docs/`）の第4部 2 節、v0.6 との違いは `docs/TJS_V1_Known_Limitations.md` にあります。

- **メモリ**：番地は32bit です。`LOAD.V`・`STORE.V` は値（分数、複素数、長い整数など）を2語で、`LOAD.D`・`STORE.D` は32bit 語を、`LOAD.B`・`STORE.B` はバイトを読み書きします。
- **上限**：1成分99トリット、1バンクに D-Stack・R-Stack・局所変数が各31、V-Heap は 512 KB（回収はありません）。99トリットを超えると `TRAP_DIGIT_LIMIT` になり、`#pragma tjs policy(bignum)` のプログラムではソフトウェア Bignum が計算を引き継ぎます。
- **入出力**：UART0 のレジスタで行います。`SYS n` は、プログラムのトラップ処理部を呼び出すだけです。
- **使えなくなった命令**：即値番地などのメモリ命令75個と `GC.RUN`。
- **版の検査**：ヘッダの版が v0.7 でない `.tjs` は読み込みません。ソースから作り直してください。

## 標準ライブラリ `include/tjsio.h`

文字と数値の入出力です（`tjs_putc`・`getc`・`puts`・`write`・`put_int`・`put_trits`・`put_ugr`・`get_ugr`・`cls`・`locate`・`time_ms`）。C からは `#include <tjsio.h>`、アセンブラからは `sgtcc --lib include/tjsio.h -o tjsio.tja` で作ったファイルを `.include` で使います（`make` が `build/tjsio.tja` に作ります）。

## ソフトウェア Bignum `include/tjsbig.h`

`#pragma tjs policy(bignum)` と書くと、`sgtcc` が `tjsbig.h` を組み込みます（`-I include` が必要です）。演算器の上限（1成分99トリット）を超えた命令を、トラップの処理部が384トリットまで厳密に計算し、次の命令へ戻ります。VM、エミュレータ、RTL で同じコードが動きます。

- **置き場**：結果は 256 KB の専用領域に置き、回収しません。使い切ると `TRAP_OOM` で停止します。
- **処理部との併用**：`tjs_set_trap_handler` で登録した処理部は、Bignum が扱わないトラップ（0除算など）を受け取ります。例は `samples_c/19_software_bignum.c` です。
- **速さ**：170トリットの整数の加算が約10万クロック（54 MHz で約 1.9 ms、`シミュレーション`）です。演算ごとの表は設計仕様書の第4部 2 節にあります。
- **sgnano での翻訳**：sgnano 版の `sgtcc` は上限が小さいため、`tjsbig.h` を組み込みません。警告を出し、99トリットを超えると `TRAP_DIGIT_LIMIT` で止まるプログラムを作ります。Bignum が必要なときは、ホスト PC で翻訳した `.tjs` を使ってください。

## `sgtcc` v0.3 の主な言語仕様

- **型システム**：`void`, `int`/`long`/`short`/`bool`, `trit`/`_Trit`, `ugr`/`_Ugr`/`float`/`double`/`double _Complex`, `char`/`unsigned char`, 固定幅整数（`int8_t`〜`uint64_t`：代入とキャストで2の補数に折り返す。8・16ビットは C99 と同じく `int` に広げて計算）, 32bit 語 `w32`, 構造体, 1次元配列＆ポインタ
- **変数の置き場所**：局所変数は31個の `LOAD.L`・`STORE.L` に割り当て、あふれた分はメモリに置きます。再帰の深さは31段までです。
- **できないこと**：構造体の値渡しと値返し（ポインタを使う）、関数の外での `int a, b;` のような複数の宣言（1つずつ書く）、`char` メンバーの番地、構造体の中の `char` 配列の初期化リスト
- **64ビットの乗算**：`uint64_t` どうしの積は81トリットになるので、`#pragma tjs limit(0)` が必要です（既定の上限は48トリット）。
- **リテラル＆定数畳み込み**：10進・16進(`0x`)・2進(`0b`)・**3進(`0t+0-`)**・厳密小数(`0.1`→`1/10`)・厳密有理サフィックス(`1q/3`)・虚数サフィックス(`2qi/23`, `-1i`)。コンパイル時に UGR 定数畳み込みを実施。
- **制御構造＆演算**：`if/else`, `while`, `do-while`, `for`（C99 初期化宣言対応）, `break/continue`, `return`, **3値比較 `<=>`**（`CMP` 直結）, **3方向分岐 `branch3 (e) { neg: ... zero: ... pos: ... err: ... }`**（`BR3` 直結）, C99 切り捨て除算(`IDIV`/`IREM`), 2進ビット演算(`& | ^ ~ << >>`)
- **TLA／UGR／システム組み込み関数**：`tla_min/max/mul/cons/add3/neg`, `tla_detp(a, w)`/`tla_detn(a, w)`（幅 `w` トリット）, `ugr_re/im/num/den/conj/norm2/inv/abs/sgn/pack/gcd/round_n/round_t/round_q`, `tjs_shl_t/shr_t`, `tjs_set_limit/policy/trap_handler`, `tjs_mmio_rd32/wr32`, `tjs_jump`（番地へ移る）, `tjs_bits_of_int/int_of_bits`（4バイト以下の整数と、その BCT のバイト列）
- **`__noinit`**：初期値のない大きな配列に付けると、`.tjs` に入らない領域（`.bss`）に置きます。最初の値は決まっていません
- **純 C99 A案トラップハンドラ**：`__trap void on_trap(int code) { ... }` で `RET.TRAP` 復帰関数を C のまま記述可能
- **プラグマ**：`#pragma tjs name("...")` / `limit(N)` / `policy(trap|round_fast|round_best|bignum)` / `screen(0|1)`

## ビルドと実行

### 1. sgnano 向けクロスビルド（arm-none-eabi-gcc + CMake + Ninja）

sgnano のソース一式（SDK は `sdk/sgx`、ABI 5.51 で確認）が必要です。

```sh
cmake -S . -B build -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-arm-none-eabi.cmake \
    -DSGX_SDK_DIR=/path/to/sgnano/sdk/sgx
cmake --build build
```

`build/sgx/` に `tjsvm.sgx`, `tjsas.sgx`, `tjsdis.sgx`, `sgtcc.sgx` の 4 本ができます。

実機での動作は【未測定】です。代わりに、できた `.sgx`（ARM の機械語）を QEMU の Cortex-M33 で動かし、サンプル25本の翻訳・アセンブル・逆アセンブル・実行が PC 版と同じ結果になることを確かめています（`シミュレーション`、2026-12-24、手順は「4. 試験」）。ファームウェアの代わりは試験用のローダーで、画面の表示とキーボードは確かめていません。

- **メモリ**：スタックは 32 KB のうち、`tjsvm` が最大 16 KB、`sgtcc` が 13 KB を使います。ヒープは上限 4 MB のうち、`tjsvm` が 3.8 MB、`sgtcc` が 2.4 MB です（`シミュレーション`、サンプル25本と `--test`）。
- **ソフトウェア Bignum**：sgnano 版の `sgtcc` は組み込みません。サンプルの `12`・`13`・`14`・`18`・`19` は `TRAP_DIGIT_LIMIT` で止まります。

### 2. sgnano (`sgsh`) でのセルフコンパイル＆実行例

```sh
sgtcc samples_c/05_mandelbrot80.c -o mandel.tja -v
tjsas mandel.tja -o mandel.tjs -v
tjsvm -s -p mandel.tjs
```

### 3. ホスト PC（Linux / WSL2）でのビルド＆全検証

```sh
make all mock test samples samples_c
```

- **TJSBEATOS ネイティブ検証 (`samples_c/09_tjsbeatos_kernel.c`)**：`sgtcc` でコンパイルし `tjsvm` 上で `TRIT.LEN` O(1) 27優先度スケジューラ・優先度継承・プリエンプション閾値をネイティブ実行（24/24 PASS）。

- **TN20K のレジスタを直接使う例 (`samples_c/10_tn20k_baremetal.c`)**：`include/tn20k.h` のレジスタ定義を使います。VM でも動きます。

### 4. 試験

```sh
python3 tests/check_samples.py . [--sim tn20k_sim]   # サンプル25本の出力を、V1 の出力（tests/expected）と比べる
python3 tests/fuzz_sgtcc.py . [--sim tn20k_sim]      # 乱数の C プログラムを gcc と、数値の読み書きを Python の fractions と比べる
python3 tests/check_preprocessor.py .                # #if などの条件つき翻訳を gcc -E と比べる
python3 tests/check_sgx_mock.py .                    # sgnano 版を、PC 上の模擬ファームウェアで動かす（make mock が必要）
python3 tests/sgx_qemu/check.py . build/sgx /path/to/sgnano   # .sgx を QEMU で動かす（qemu-system-arm が必要）
python3 ../tjs_conformance/bignum_conformance.py . [--sim tn20k_sim]   # ソフトウェア Bignum を Python の fractions と比べる
```

模擬ファームウェアは、`make mock SGX_INC=/path/to/sgnano/sdk/sgx/include` で SDK 自身のヘッダを使えます。SDK の関数の型が変わると、ここでエラーになります。

`samples_c` の `12`・`13`・`14`・`18`・`19` は99トリットを超える計算を含み、ソフトウェア Bignum を使います。
