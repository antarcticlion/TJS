# TJS for sgnano v0.9 (VM + tjsas + tjsdis + sgtcc C99 Compiler)

**TJS (Trenary Junction Streamer)** の全ツールチェーン（`tjsvm.sgx` / `tjsas.sgx` / `tjsdis.sgx` / **`sgtcc.sgx`**）統合パッケージです。
Phase 4 として **C99 トレナリ拡張コンパイラ `sgtcc` v0.1** と、VM 命令 **`IDIV` / `IREM`**（C99 0方向切り捨て整数除算・剰余）を追加しました。

## 生成される SGX バイナリ（4 本）

| バイナリ | FLAGS | STACK | 役割 |
| :--- | :---: | :---: | :--- |
| **`tjsvm.sgx`** | `9` (`ESC_KEY \| FULL_TEXT`) | 32 KB | TJS 仮想マシン（ISA v0.6、標準 I/O・80×30 画面 I/O 切替、REPL、`--test` 289件） |
| **`tjsas.sgx`** | `4` (`WAIT_KEY`) | 32 KB | 多パス固定点緩和アセンブラ（`.tja` → 256B ヘッダ＋CRC-32 付き `.tjs`） |
| **`tjsdis.sgx`** | `4` (`WAIT_KEY`) | 32 KB | 単一 BCT ストリーム・リーダ逆アセンブラ（通常注釈出力＆`--emit-tja` 往復出力） |
| **`sgtcc.sgx`** | `4` (`WAIT_KEY`) | 32 KB | **C99＋トレナリ／UGR 拡張コンパイラ**（`.c` → `.tja` アセンブリ出力） |

## ISA v0.6 での変更

- **`TLA.ADD3`（`54 01`）**：桁ごとの桁上げなし mod 3 加算。減算は `TLA.NEG` と組み合わせる。C では `tla_add3(a, b)`。
- **`TLA.DETP`（`54 05`）・`TLA.DETN`（`54 06`）**：`( a w -- r )`。下位 `w` トリットの範囲にある 0 をすべて +1（DETN は −1）にする。`w` が `TRIT.LEN(a)` より小さい・負・整数以外なら `TRAP_DOMAIN`。旧番号 `56 01`・`56 02` は `TRAP_ILLEGAL`。
- **回数のオペランド**：`SHL`・`SHR`・`ROUND.T` の回数が整数でなければ `TRAP_DOMAIN`。
- **版の検査**：ヘッダの版が v0.6 でない `.tjs` は読み込まない。ソースから作り直すこと。

## `sgtcc` v0.1 の主な言語仕様

- **型システム**：`void`, `int`/`long`/`short`/`bool`, `trit`/`_Trit`, `ugr`/`_Ugr`/`float`/`double`/`double _Complex`, `char`/`unsigned char`, 固定幅整数（`int8_t`〜`uint64_t`：明示的な2進マスク＆2の補数ラップ実装）、1次元配列＆ポインタ（`char*`→B-Mem、`T*`→D-Mem）
- **リテラル＆定数畳み込み**：10進・16進(`0x`)・2進(`0b`)・**3進(`0t+0-`)**・厳密小数(`0.1`→`1/10`)・厳密有理サフィックス(`1q/3`)・虚数サフィックス(`2qi/23`, `-1i`)。コンパイル時に UGR 定数畳み込みを実施。
- **制御構造＆演算**：`if/else`, `while`, `do-while`, `for`（C99 初期化宣言対応）, `break/continue`, `return`, **3値比較 `<=>`**（`CMP` 直結）, **3方向分岐 `branch3 (e) { neg: ... zero: ... pos: ... err: ... }`**（`BR3` 直結）, C99 切り捨て除算(`IDIV`/`IREM`), 2進ビット演算(`& | ^ ~ << >>`)
- **TLA／UGR／システム組み込み関数**：`tla_min/max/mul/cons/add3/neg`, `tla_detp(a, w)`/`tla_detn(a, w)`（幅 `w` トリット）, `ugr_re/im/num/den/conj/norm2/inv/abs/sgn/pack/gcd/round_n/round_t/round_q`, `tjs_shl_t/shr_t`, `tjs_set_limit/policy/trap_handler`, `tjs_puts/putc/put_ugr/cls/locate/time_ms`
- **純 C99 A案トラップハンドラ**：`__trap void on_trap(int code) { ... }` で `RET.TRAP` 復帰関数を C のまま記述可能
- **プラグマ**：`#pragma tjs name("...")` / `limit(N)` / `policy(trap|round_fast|round_best|bignum)` / `screen(0|1)`

## ビルドと実行

### 1. sgnano 向けクロスビルド（arm-none-eabi-gcc + CMake + Ninja）

```sh
cmake -S . -B build -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-arm-none-eabi.cmake \
    -DSGX_SDK_DIR=/path/to/sgnano/sdk/sgx
cmake --build build
```

`build/sgx/` に `tjsvm.sgx`, `tjsas.sgx`, `tjsdis.sgx`, `sgtcc.sgx` の 4 本が生成されます。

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

- **ISA v0.5 2進⇔平衡3進変換命令 (`W32.FROM.BCT` / `BCT.FROM.W32`)**：`include/tn20k.h` の `tn20k_uart0_putc/getc` および `samples_c/10_tn20k_baremetal.c` から C99 整数と 32bit MMIO レジスタ値をシームレスに相互変換。
