# sgtcc 言語拡張ガイド

**著者／署名**: 南極 獅子 / Gemini Neon / Claude Opus / TJS project
**日付**: 2026 年 12 月 24 日（sgtcc v0.3、ISA v0.7、ブランチ `V2`）
**対象**: C を書いたことがあり、`sgtcc` で TJS のプログラムを作る人

---

## 1. はじめに

### 1.1 この文書について

`sgtcc` は、C99 に近い言語を TJS のアセンブリ（`.tja`）に翻訳するコンパイラである。この文書は、標準の C にない拡張と、C と同じ書き方で意味が変わるところを説明する。

各命令の詳しい動作は `TJS_ISA_v07_Reference.md`、設計と理論は `TLA-VM_Setun-Stream_Architecture_Design.md` に示す。

### 1.2 拡張の一覧

| 拡張 | 書き方 | 章 |
| :--- | :--- | :--- |
| 厳密な有理数と複素数 | `ugr x = 1q/3 + 2i;` | 2、3 |
| 桁数の決まっていない整数 | `int`、`long` | 2 |
| 三値の型 | `trit t = a <=> b;` | 2、4 |
| 32bit 語 | `w32 r = tjs_mmio_rd32(addr);` | 2 |
| 三進・二進・有理数・虚数の定数 | `0t+0-`、`0b101`、`1q`、`2i` | 3 |
| 三値の比較 | `a <=> b` | 4 |
| 三方向の分岐 | `branch3 (e) { neg: … zero: … pos: … err: … }` | 5 |
| 桁数の上限と丸め | `#pragma tjs limit(N)`、`policy(…)` | 6 |
| トラップ処理部 | `__trap void f(int code)` | 7 |
| 命令を直接使う関数 | `tla_min`、`ugr_re`、`tjs_shl_t` など 72 個 | 8 |
| 初期値のない大きな配列 | `__noinit int buf[10000];` | 9 |

### 1.3 最初のプログラム

```c
#include <ugr.h>
#include <tjsio.h>

int main(void) {
    ugr x = 1q/3 + 1q/7;              /* 丸めのない分数 */
    tjs_put_ugr(x, FMT_EXACT);
    tjs_puts("\n");
    tjs_put_int(0.1 + 0.2 == 0.3);    /* 小数も厳密 */
    tjs_puts("\n");
    return 0;
}
```

出力：

```text
10/21
1
```

翻訳と実行は次のとおり。配布物では、展開したフォルダーで実行する（Windows では `/` を `\` に変える）。

```sh
bin/sgtcc -Iinclude first.c -o first.tja     # C → アセンブリ
bin/tjsas first.tja -o first.tjs             # アセンブリ → 実行形式
bin/tjsvm --stdio first.tjs                  # 実行
```

`main` の戻り値が、`tjsvm` の終了コードになる。

## 2. 数値の型

### 2.1 型の一覧

| 型 | 値 | 計算 |
| :--- | :--- | :--- |
| `int`、`long`、`short`、`bool` | 整数。桁数は決まっていない | 厳密。折り返しはない |
| `ugr`、`float`、`double`、`_Complex` | 有理数と、その複素数 | 厳密。どの名前でも同じ型 |
| `trit` | −1、0、+1 を入れる整数 | `int` と同じ |
| `char`、`int8_t`〜`int64_t`、`uint8_t`〜`uint64_t` | 幅の決まった整数 | 代入とキャストで 2 の補数に折り返す |
| `w32`、ポインタ | 32 ビットの並び | 2^32 で折り返す |

- **`int` に幅はない。** 2147483647 に 1 を足すと 2147483648 になる。折り返しが必要なら `int32_t` などを使う。
- **`unsigned int` も折り返さない。** `unsigned` は、`char` と組み合わせたときだけ意味を持つ。`unsigned int` は `int` と同じで、0 から 1 を引くと −1 になる。符号なしの計算には `uint32_t` を使う。
- **`double` は浮動小数点数ではない。** `ugr` の別名である。`0.1` は 1/10 そのものを表す。
- **`trit` と `bool` は範囲を検査しない。** `trit t = 5;` は 5 のままになる。
- 計算の結果が桁数の上限を超えたときの動作は、`#pragma tjs` で選ぶ（6 章）。

### 2.2 型の混ざった計算

2 つの型が違うときは、次の順に最初に当てはまる型で計算する。

1. どちらかが `ugr` なら `ugr`
2. どちらかが `w32` なら `w32`
3. どちらかが 32 ビット以上の幅の決まった整数なら、その型（両方なら幅の広いほう、同じ幅なら符号なし）
4. それ以外は `int`（8・16 ビットの整数は `int` に広げる）

| 式 | 値 | 理由 |
| :--- | :--- | :--- |
| `(uint8_t)200 + 100` | `300` | `int` で計算する |
| `(int32_t)2147483647 + 1` | `-2147483648` | `int32_t` で計算し、折り返す |
| `2147483647 + 1` | `2147483648` | `int` には幅がない |
| `(ugr)7 / 2` | `7/2` | `ugr` で計算する |

### 2.3 型の変換

| 変換 | 結果 |
| :--- | :--- |
| `ugr` → 整数 | 0 の方向へ切り捨てる。複素数は `TRAP_DOMAIN` |
| 整数 → 幅の決まった整数 | 下位のビットを取り、2 の補数で読む |
| 整数 → `w32` | 下位 32 ビットを取る |
| `w32` → `int` | 符号つき 32 ビットとして読む |
| `w32` → `uint32_t` | 符号なしとして読む |

| 式 | 値 |
| :--- | :--- |
| `(int)(7q/2)` | `3` |
| `(int)(-7q/2)` | `-3` |
| `(int8_t)300` | `44` |
| `(uint8_t)-1` | `255` |
| `(int)(w32)0xFFFFFFF0` | `-16` |
| `(uint32_t)(w32)0xFFFFFFF0` | `4294967280` |

### 2.4 大きさと `sizeof`

変数 1 つは、メモリ上で 8 バイトの区画を 1 つ使う。`sizeof` は、バイト数ではなく区画の数を返す。1 バイトの型（`char`、`int8_t`、`uint8_t`）の配列だけは詰めて置くので、`sizeof` はバイト数になる。

| 式 | 値 |
| :--- | :--- |
| `sizeof(int)` | `1` |
| `sizeof(ugr)` | `1` |
| `sizeof(uint64_t)` | `1` |

`int a[5];` なら `sizeof a` は 5、`char c[10];` なら `sizeof c` は 10 になる。ポインタの足し算は C と同じく要素を単位とする。ポインタを `w32` にすると、バイト単位の番地が得られる。

## 3. 定数

| 書き方 | 例 | 意味 |
| :--- | :--- | :--- |
| `0t…` | `0t+0-` | 平衡三進の整数。上の桁から `+`（1）、`0`、`-`（−1） |
| `0b…`、`0x…` | `0b101`、`0xFF` | 二進と十六進の整数 |
| 小数点 | `0.25` | 有理数（1/4） |
| `q` を付ける | `1q` | 有理数型の 1 |
| `i` を付ける | `2i`、`1qi` | 虚数 |
| `_` を挟む | `1_000_000` | 桁の区切り。値には影響しない |

- `1/3` は整数の割り算なので 0 になる。分数は `1q/3` と書く。
- 整数の定数には桁の制限がほとんどない（十進で 127 桁まで）。
- `1e3`、`.5`、`1.` の形は書けない。`1000`、`0.5`、`1.0` と書く。
- `0t+0-` のすぐ後ろに `+` や `-` を続けると、数字の一部として読まれる。`0t+0- + 1` のように空白を入れる。

| 式 | 値 |
| :--- | :--- |
| `0t+0-` | `8` |
| `0b1010_1010` | `170` |
| `1/3` | `0` |
| `1q/3` | `1/3` |
| `0.25` | `1/4` |
| `1q/2 - 3i` | `1/2-3i` |
| `2qi/23` | `2/23i` |

定数だけの四則演算は、翻訳のときに厳密に計算する。このとき、6 章の上限と丸めは適用しない。

次の名前は、定義しなくても使える。

| 名前 | 値 |
| :--- | :--- |
| `T_FALSE`、`T_UNK`、`T_TRUE` | −1、0、1（三値論理の偽、未知、真） |
| `true`、`false`、`NULL` | 1、0、0 |
| `POL_TRAP`、`POL_ROUND_FAST`、`POL_ROUND_BEST`、`POL_BIGNUM` | −1、0、1、2（6 章） |
| `FMT_TERNARY`、`FMT_EXACT`、`FMT_DEC` | −1、0、1（`tjs_put_ugr` の書式） |
| `TRAP_DIV_ZERO`、`TRAP_DIGIT_LIMIT`、`TRAP_STACK`、`TRAP_ILLEGAL`、`TRAP_DOMAIN`、`TRAP_OOM`、`TRAP_USER` | 1 から 7（7 章） |

## 4. 演算子

### 4.1 割り算と余り

`/` と `%` の意味は、計算する型で変わる。

| 型 | `/` | `%` |
| :--- | :--- | :--- |
| 整数 | 商を 0 の方向へ切り捨てる（C99 と同じ） | 余りの符号は、割られる数に合わせる（C99 と同じ） |
| `ugr` | 厳密な商 | 平衡剰余。絶対値が、割る数の半分以下になる |

| 式 | 値 |
| :--- | :--- |
| `-7 / 2` | `-3` |
| `-7 % 4` | `-3` |
| `7 % 4` | `3` |
| `7q / 2` | `7/2` |
| `7q % 4` | `-1` |

整数に平衡剰余を使うときは `ugr_mod(a, b)` を呼ぶ。

### 4.2 三値の比較 `<=>`

`a <=> b` は、a < b なら −1、等しければ 0、a > b なら +1 を返す。結果の型は `trit` である。比較の命令 `CMP` 1 つになる。優先順位は `<` と同じである。

| 式 | 値 |
| :--- | :--- |
| `3 <=> 7` | `-1` |
| `1q/4 <=> 0.25` | `0` |
| `1q/3 <=> 0.25` | `1` |

結果を `if` に書くと、−1 と +1 の両方が真になる。3 つに分けるときは `branch3` を使う。

### 4.3 複素数と `ERR`

- **複素数**：`==` と `!=` は使える。大小の比較（`<`、`<=>` など）は `TRAP_DOMAIN` になる。
- **`ERR`**：「答えがない」ことを表す値で、`ugr_err()` で作る。四則演算の入力に含まれると、結果も `ERR` になる。大小を比べると `TRAP_DOMAIN` になる。
- **`ERR` の検査**：`if (x)` や `x == x` に `ERR` を使った結果は定めない。先に `ugr_is_err(x) > 0` で調べる。

### 4.4 ビット演算と三値論理

`&`、`|`、`^`、`~`、`<<`、`>>` は、C と同じ二進の演算である。`int` の値は、64 ビットの 2 の補数として扱う。三進の桁ごとの論理には、`tla_` で始まる関数を使う（8.1 節）。`<<` と `>>` は 2 のべき、`tjs_shl_t` と `tjs_shr_t` は 3 のべきでずらす。

| 式 | 値 |
| :--- | :--- |
| `-5 >> 1` | `-3` |
| `5 << 2` | `20` |
| `tjs_shl_t(5, 2)` | `45` |
| `6 & 3` | `2` |
| `tla_min(6, 3)` | `-3` |

## 5. 三方向の分岐 `branch3`

`branch3 (式) { … }` は、値の符号で 3 つに分かれる。分岐の命令 `BR3` 1 つになる。

```c
#include <ugr.h>
#include <tjsio.h>

void show(ugr a, ugr b) {
    branch3 (a - b) {
        neg:  tjs_puts("less ");    break;
        zero: tjs_puts("equal ");   break;
        pos:  tjs_puts("greater "); break;
        err:  tjs_puts("none ");    break;
    }
}

int main(void) {
    show(1q/3, 0.5);
    show(0.5, 1q/2);
    show(2, 1);
    show(ugr_err(), 1);
    tjs_puts("\n");
    return 0;
}
```

出力：

```text
less equal greater none 
```

- **見出し**：`neg:`、`zero:`、`pos:`、`err:` をどの順に書いてもよく、省いてもよい。省いた符号では何もしない。
- **次の節へは続かない**：`switch` と違い、`break` がなくても次の節へ進まない。`neg: zero: 文;` と並べても、`neg` では何もしない。
- **`break`**：節の最後に書くと、その節を終える。節の中の `if` などの内側に書いた `break` は、`branch3` の外側の繰り返しや `switch` を抜ける。
- **`err:`**：値が `ERR` のときに進む。`err:` がないと、`ERR` は `TRAP_DOMAIN` になる。複素数は、`err:` があっても `TRAP_DOMAIN` になる。

## 6. 桁数の上限と丸め：`#pragma tjs`

ファイルのどこに書いても、プログラム全体の開始時の設定になる。同じ設定を 2 回書くと、後のほうが有効になる。

| 書き方 | 意味 | 書かないとき |
| :--- | :--- | :--- |
| `#pragma tjs limit(N)` | 1 成分の上限を N バイト（3N トリット）にする。0 なら演算器の上限（99 トリット）まで | 16 バイト（48 トリット、十進で約 22 桁） |
| `#pragma tjs policy(…)` | 上限を超えたときの方針（下の表） | `trap` |
| `#pragma tjs name("…")` | `.tjs` に入れるプログラムの名前（31 文字まで） | `sgtcc_prog` |
| `#pragma tjs screen(1)` | 端末では画面モードで始める | `screen(0)` |

| 方針 | 上限を超えたとき |
| :--- | :--- |
| `trap` | `TRAP_DIGIT_LIMIT` になる |
| `round_fast` | 分母を 3 のべきにして丸める（`ROUND.T`） |
| `round_best` | 上限に収まる分母のうち、最もよい近似に丸める（`ROUND.Q`）。複素数は `round_fast` と同じ |
| `bignum` | `limit` を無視して厳密に計算する。99 トリットを超えると、ソフトウェア Bignum が 384 トリットまで引き継ぐ |

次のプログラムの方針を変えると、結果は表のようになる。厳密な答えは 68/1147 で、分母が 2 バイト（6 トリット、364 まで）に入らない。

```c
#pragma tjs limit(2)
#pragma tjs policy(round_best)
#include <ugr.h>
#include <tjsio.h>

int main(void) {
    ugr x = 1q/31, y = 1q/37;
    tjs_put_ugr(x + y, FMT_EXACT);
    tjs_puts("\n");
    return 0;
}
```

出力：

```text
15/253
```

| 方針 | 結果 |
| :--- | :--- |
| `trap` | `TRAP_DIGIT_LIMIT` |
| `round_fast` | `14/243` |
| `round_best` | `15/253` |
| `bignum` | `68/1147` |

- **整数は丸めで短くならない。** 整数部分が上限に入らなければ、`round_fast` と `round_best` でも `TRAP_DIGIT_LIMIT` になる。
- **`uint64_t` の乗算**：積は最大 81 トリットになる。既定の上限（48 トリット）を超えるので、`limit(0)` を書く。
- **実行中の変更**：`tjs_set_limit(n)` と `tjs_set_policy(p)` で変えられる。ソフトウェア Bignum だけは、`#pragma tjs policy(bignum)` を書いたプログラムにしか入らない。書かずに `tjs_set_policy(POL_BIGNUM)` を呼ぶと、99 トリットまでは厳密に計算し、それを超えると `TRAP_DIGIT_LIMIT` になる。
- **Bignum の費用**：コードが約 18 KB 増え、99 トリットを超える演算は遅くなる。結果の置き場は 256 KB で、回収しない。詳しい数値は設計仕様書の第 4 部 2 節にある。

## 7. トラップの処理 `__trap`

トラップは、0 での割り算のように命令を実行できないときに起こる。処理部がなければ、プログラムは停止し、`tjsvm` の終了コードはトラップ番号の符号を変えた値（下位 8 ビット）になる。処理部は、`__trap` を付けた関数として C で書ける。

```c
#include <ugr.h>
#include <tjsio.h>

__trap void on_trap(int code) {
    if (code == TRAP_DIGIT_LIMIT) {
        tjs_puts("limit off\n");
        tjs_set_limit(0);         /* 上限を外してやり直す */
    } else if (code == TRAP_DIV_ZERO) {
        tjs_puts("divide by zero\n");
        tjs_ctx_set_ret(1);       /* 割る数を 1 にしてやり直す */
    } else {
        tjs_exit(code);
    }
}

int main(void) {
    tjs_set_trap_handler(on_trap);
    int a = 1, z = 0;
    for (int i = 0; i < 60; i++) a = a * 3;
    tjs_put_int(a);
    tjs_puts("\n");
    tjs_put_int(5 / z);
    tjs_puts("\n");
    return 0;
}
```

出力：

```text
limit off
42391158275216203514294433201
divide by zero
5
```

- **形**：`__trap void 名前(int code)`。引数は省ける。`tjs_set_trap_handler` に渡せるのは、`__trap` を付けた関数だけである。
- **`code`**：トラップの番号（1 から 7）が入る。`tjs_sys_call(n)` では n − 240、外部割り込みでは −112 になる。
- **戻った後**：トラップでは、失敗した命令をもう一度実行する。原因を取り除かずに戻ると、同じトラップを繰り返す。`tjs_sys_call` では、次の命令へ進む。
- **一番上の値**：`tjs_ctx_get_arg()` で、失敗した命令が使う一番上の値（2 項演算なら右の値）を読める。`tjs_ctx_set_ret(v)` で置き換えられる。
- **処理部の中でのトラップ**：戻り先が上書きされるので、処理部の中でトラップを起こさないようにする。
- **Bignum との併用**：`policy(bignum)` のプログラムでは、登録した処理部は、Bignum が扱わないトラップを受け取る。

`tjs_sys_call(n)` は、処理部をサービスとして呼ぶ。n は 0 から 127 までの定数である。処理部がなければ、何もしない。

```c
#include <tjsio.h>

int request;

__trap void service(int code) {
    if (code + 240 == 3) request = request * 2;  /* 3 番のサービス */
}

int main(void) {
    tjs_set_trap_handler(service);
    request = 21;
    tjs_sys_call(3);
    tjs_put_int(request);
    tjs_puts("\n");
    return 0;
}
```

出力：

```text
42
```

## 8. 組み込み関数

どの関数も、`#include` なしで使える。`tjs_w32_from_bct` など 4 つの型変換を除いて、命令 1 つになる。同じ名前の関数をプログラムで定義すると、そちらが使われる。

命令の入力の条件とトラップは、`TJS_ISA_v07_Reference.md` の各命令の説明に示す。

### 8.1 三値論理

整数を平衡三進の桁の並びとして扱い、桁ごとに計算する。`+` が真、`0` が未知、`-` が偽を表す。分数と複素数は `TRAP_DOMAIN` になる。

| 関数 | 戻り値 | 命令 | 動作 |
| :--- | :--- | :--- | :--- |
| `tla_neg(a)` | `int` | `TLA.NEG` | 否定 |
| `tla_min(a, b)` | `int` | `TLA.MIN` | 小さいほう（論理積） |
| `tla_max(a, b)` | `int` | `TLA.MAX` | 大きいほう（論理和） |
| `tla_mul(a, b)` | `int` | `TLA.MUL` | 桁の積の符号を反転した値（排他的論理和） |
| `tla_cons(a, b)` | `int` | `TLA.CONS` | 同じならその値、違えば 0 |
| `tla_add3(a, b)` | `int` | `TLA.ADD3` | 桁上げのない加算（mod 3） |
| `tla_detp(a, w)` | `int` | `TLA.DETP` | 下位 w 桁の 0 を + に変える |
| `tla_detn(a, w)` | `int` | `TLA.DETN` | 下位 w 桁の 0 を − に変える |

| 式 | 値 |
| :--- | :--- |
| `tla_min(0t+0-, 0t+++)` | `8` |
| `tla_cons(0t+-, 0t++)` | `3` |
| `tla_add3(0t++, 0t++)` | `-4` |
| `tla_detp(0t+0-, 4)` | `38` |

### 8.2 有理数

| 関数 | 戻り値 | 命令 | 動作 |
| :--- | :--- | :--- | :--- |
| `ugr_re(z)`、`ugr_im(z)` | `ugr` | `RE`、`IM` | 実部、虚部 |
| `ugr_num(z)`、`ugr_den(z)` | `ugr` | `NUM`、`DEN` | 分子（複素数なら複素整数）、分母 |
| `ugr_pack(r, i, d)` | `ugr` | `PACK` | (r + i·虚数単位) / d を作り、約分する |
| `ugr_abs(x)` | `ugr` | `ABS` | 実数の絶対値 |
| `ugr_sgn(x)` | `trit` | `SGN` | 実数の符号 |
| `ugr_inv(z)` | `ugr` | `INV` | 逆数 |
| `ugr_conj(z)` | `ugr` | `CONJ` | 複素共役 |
| `ugr_norm2(z)` | `ugr` | `NORM2` | 絶対値の 2 乗 |
| `ugr_gcd(a, b)` | `ugr` | `GCD` | 最大公約数 |
| `ugr_mod(a, b)` | `int` | `MOD` | 平衡剰余 |
| `ugr_round_n(x)` | `ugr` | `ROUND.N` | 最も近い整数。ちょうど半分なら小さいほう |
| `ugr_round_t(x, k)` | `ugr` | `ROUND.T` | 分母が 3^k の、最も近い分数 |
| `ugr_round_q(x, m)` | `ugr` | `ROUND.Q` | 分母が m 以下の、最も近い分数 |
| `ugr_err()` | `ugr` | `LIT.ERR` | `ERR` を作る |
| `ugr_is_zero(x)`、`ugr_is_int(x)`、<br>`ugr_is_real(x)`、`ugr_is_err(x)` | `trit` | `IS.ZERO`、<br>`IS.INT`、<br>`IS.REAL`、<br>`IS.ERR` | 0 か、整数か、実数か、`ERR` か |
| `ugr_trit_len(x)`、`ugr_byte_len(x)` | `int` | `TRIT.LEN`、<br>`BYTE.LEN` | 分子の実部のトリット数、値全体のバイト数 |

**注意**：`ugr_is_` で始まる関数は、正しければ +1、違えば **−1** を返す。C では −1 も真なので、`if (ugr_is_int(x))` はいつも成り立つ。必ず `if (ugr_is_int(x) > 0)` と書く。

| 式 | 値 |
| :--- | :--- |
| `ugr_num(1q/2 + 1qi/3)` | `3+2i` |
| `ugr_pack(4, 2, -6)` | `-2/3-1/3i` |
| `ugr_norm2(3 + 4i)` | `25` |
| `ugr_mod(7, 4)` | `-1` |
| `ugr_round_n(5q/2)` | `2` |
| `ugr_round_t(1q/7, 3)` | `4/27` |
| `ugr_round_q(3.14159, 200)` | `355/113` |
| `ugr_is_int(1q/2)` | `-1` |

### 8.3 三進シフト

| 関数 | 戻り値 | 命令 | 動作 |
| :--- | :--- | :--- | :--- |
| `tjs_shl_t(a, k)`、`tjs_shr_t(a, k)` | `int` | `SHL.T`、`SHR.T` | 3^k を掛ける、3^k で割って最も近い整数へ丸める |
| `tjs_shl_m(a, k)`、`tjs_shr_m(a, k)` | `int` | `SHL.M`、`SHR.M` | 3 トリット単位（27^k） |

| 式 | 値 |
| :--- | :--- |
| `tjs_shr_t(5, 1)` | `2` |
| `tjs_shr_t(100, 2)` | `11` |
| `tjs_shl_m(2, 1)` | `54` |

### 8.4 32bit 語とメモリ

| 関数 | 戻り値 | 命令 | 動作 |
| :--- | :--- | :--- | :--- |
| `tjs_mmio_rd32(addr)`、`tjs_mmio_rd8(addr)` | `w32` | `LOAD.D`、`LOAD.B` | 番地から 32bit 語、1 バイトを読む |
| `tjs_mmio_wr32(addr, v)`、<br>`tjs_mmio_wr8(addr, v)` | なし | `STORE.D`、`STORE.B` | 番地へ書く |
| `tjs_w32_add(a, b)`、`tjs_w32_sub(a, b)` | `w32` | `W32.ADD`、`W32.SUB` | 加算、減算 |
| `tjs_w32_and(a, b)`、`tjs_w32_or(a, b)`、<br>`tjs_w32_xor(a, b)` | `w32` | `W32.AND`、<br>`W32.OR`、<br>`W32.XOR` | ビットごとの論理演算 |
| `tjs_w32_shl(a, n)`、`tjs_w32_shr(a, n)` | `w32` | `W32.SHL`、`W32.SHR` | 左シフト、論理右シフト |
| `tjs_w32_shl8(a, b)` | `w32` | `W32.SHL8` | 8 ビット左へずらし、b の下位 8 ビットを入れる |
| `tjs_bct_from_w32(w)` | `int` | `BCT.FROM.W32` | 符号つき整数にする。`(int)w` と同じ |
| `tjs_w32_from_bct(n)`、`tjs_lit_w32(n)` | `w32` | （型変換） | 下位 32 ビットを取る。`(w32)n` と同じ |
| `tjs_bits_of_int(n)`、`tjs_int_of_bits(w)` | `w32`、`int` | （型変換） | 4 バイト以下の整数の符号（BCT）を、そのまま 32bit 語として見る。その逆 |

`w32` どうしの `+`、`-`、`&`、`|`、`^`、`<<`、`>>` も、同じ命令になる。番地の計算とレジスタの読み書きには、演算子を使うほうが読みやすい。

### 8.5 設定と制御

| 関数 | 戻り値 | 命令 | 動作 |
| :--- | :--- | :--- | :--- |
| `tjs_set_limit(n)`、`tjs_get_limit()` | なし、`int` | `SET.LIM`、`GET.LIM` | 1 成分の上限（バイト）を変える、得る |
| `tjs_set_policy(p)` | なし | `SET.POL` | 上限を超えたときの方針を変える |
| `tjs_gc_stat()` | `w32` | `GC.STAT` | V-Heap の使用量（バイト） |
| `tjs_halt()`、`tjs_exit(n)` | なし | `HALT` | 停止する。n は終了コード |
| `tjs_jump(addr)` | なし | `JMP.IND` | 番地へ移る。戻らない |

### 8.6 トラップと割り込み

| 関数 | 戻り値 | 命令 | 動作 |
| :--- | :--- | :--- | :--- |
| `tjs_set_trap_handler(f)`、<br>`tjs_get_trap_handler()` | なし、`w32` | `SET.TH`、`GET.TH` | 処理部を登録する、番地を得る |
| `tjs_sys_call(n)`、`tjs_trap(n)` | なし | `SYS`、`TRAP` | サービスを呼ぶ、トラップを起こす。n は定数 |
| `tjs_irq_dis()`、`tjs_irq_en()` | なし | `IRQ.DIS`、`IRQ.EN` | 外部割り込みを禁止する、許可する |
| `tjs_ctx_get_cause()` | `w32` | `CTX.GET.CAUSE` | 原因の番号 |
| `tjs_ctx_get_arg()`、`tjs_ctx_set_ret(v)` | `int`、なし | `CTX.GET.ARG`、<br>`CTX.SET.RET` | 中断した側の一番上の値を読む、置き換える |
| `tjs_ctx_get_epc()`、`tjs_ctx_set_epc(w)` | `w32`、なし | `CTX.GET.EPC`、<br>`CTX.SET.EPC` | 戻り番地を得る、変える |
| `tjs_ctx_get_sp()`、`tjs_ctx_set_sp(w)` | `w32`、なし | `CTX.GET.SP`、<br>`CTX.SET.SP` | 戻り先のバンクとポインタを得る、変える |
| `tjs_ret_trap()` | なし | `RET.TRAP` | 処理部から戻る。`__trap` の関数は、終わりで自動的に戻る |

`tjs_ctx_` で始まる関数は、OS のタスク切り替えのためのものである。使用例は `tjs_beatos/` にある。

## 9. メモリと実行の上限

- **`__noinit`**：関数の外の変数に付けると、`.tjs` に入らない領域に置く。大きな配列に付けると、`.tjs` が小さくなり、起動も速くなる。最初の値は決まっていない。
- **局所変数**：よく使うものから、命令 1 つで読み書きできる区画（全体で 31 個）に置く。入らない分と、番地を取った変数、配列、構造体はメモリに置く。プログラムの書き方は変わらない。
- **初期値**：局所変数は、読む前に値を入れる。初期値を書かない関数外の変数は 0 で始まる（`__noinit` を除く）。
- **関数の呼び出し**：深さは 31 段まで。再帰で超えると `TRAP_STACK` になる。繰り返しに書き直す。
- **V-Heap**：4 バイト（12 トリット）を超える計算結果は、512 KB の V-Heap に置く。回収はしない。使い切ると `TRAP_OOM` になる。使用量は `tjs_gc_stat()` で分かる。

## 10. 付属のライブラリ

`include/` にあり、`-I` で場所を指定して使う。

| ファイル | 内容 |
| :--- | :--- |
| `tjsio.h` | 文字と数値の入出力 |
| `tjsmath.h` | 平方根、FFT、数論変換、三進の回転、複素数の順序 |
| `tjsbig.h` | ソフトウェア Bignum。`#pragma tjs policy(bignum)` が自動で組み込む |
| `tn20k.h` | Tang Nano 20K のレジスタの番地 |

`<stdint.h>`、`<stdbool.h>`、`<stddef.h>`、`<ugr.h>`、`<tla.h>` は、書いてもよいが中身は空である。型と関数は、初めから使える。`<stdio.h>` など、ほかの標準ヘッダはない。

### 10.1 `tjsio.h`

| 関数 | 動作 |
| :--- | :--- |
| `tjs_putc(ch)`、`tjs_puts(s)`、`tjs_write(s, len)` | 文字、文字列、長さを決めた文字列を出す。改行は付かない |
| `tjs_put_int(n)` | 整数を十進で出す |
| `tjs_put_trits(n)` | 整数を平衡三進で出す（`0t+0-`） |
| `tjs_put_ugr(z, fmt)` | 値を出す。`FMT_EXACT` は分数、`FMT_DEC` は小数（16 桁で切り捨て）、`FMT_TERNARY` は三進 |
| `tjs_getc()` | 1 文字を待って読む。入力の終わりでは −1（VM だけ） |
| `tjs_get_ugr()` | 空白までを数として読む（`12`、`-3/4`、`1.25`、`0t+0-`、`1/2-3i`）。読めなければ `ERR` |
| `tjs_cls()`、`tjs_locate(x, y)` | 画面を消す、文字の位置を決める（左上が 0, 0） |
| `tjs_time_ms()` | 起動からの時間（ミリ秒）。1 回呼ぶごとに V-Heap を約 22 バイト使うので、時間待ちの繰り返しに使うと `TRAP_OOM` になる（9 章） |

```c
#include <tjsio.h>

int main(void) {
    ugr x = 1q/3 - 2i;
    tjs_put_ugr(x, FMT_EXACT);   tjs_puts("\n");
    tjs_put_ugr(x, FMT_DEC);     tjs_puts("\n");
    tjs_put_ugr(x, FMT_TERNARY); tjs_puts("\n");
    return 0;
}
```

出力：

```text
1/3-2i
0.3333333333333333-2i
(0t+, 0t-+0i)/0t+0
```

### 10.2 `tjsmath.h`

| 関数 | 動作 |
| :--- | :--- |
| `ugr_sqrt(x, k, n)`、`ugr_inv_sqrt(x, k, n)` | 平方根とその逆数の近似。k は途中の分母（3^k）、n は反復の回数。`ugr_sqrt` の x は 0 以上、`ugr_inv_sqrt` の x は正の数 |
| `tjs_fft8_spectral(buf, dir, k)` | 8 点の複素 FFT。dir は −1 で順変換、+1 で逆変換 |
| `tjs_ntt16_shift(a, inv)`、<br>`tjs_convolve16_shift(out, a, b)` | mod 3281 の 16 点数論変換と畳み込み。乗算の代わりに三進シフトを使う |
| `tjs_ntt_prime16(a, inv)`、<br>`tjs_convolve16_prime(out, a, b)` | mod 139969 の 16 点数論変換と畳み込み |
| `tjs_mod_pow(b, e, m)` | b^e mod m |
| `tjs_rol_t(x, k, w)`、`tjs_ror_t(x, k, w)` | 幅 w トリットの左回転、右回転 |
| `ugr_cmp_lex(a, b)` | 複素数の辞書式の比較（実部、虚部の順）。結果は `trit` |

### 10.3 アセンブリから使う

`--lib` を付けると、`main` のないファイルを、アセンブラの `.include` で使える形に翻訳する。引数は左から順にスタックへ積み、`CALL` で呼ぶ。

```sh
bin/sgtcc --lib -Iinclude include/tjsio.h -o tjsio.tja
```

## 11. C99 と違うところ

### 11.1 意味が違うもの

| 書き方 | C99 | `sgtcc` |
| :--- | :--- | :--- |
| `int`、`unsigned int` | 幅がある | 幅がなく、折り返さない |
| `double` | 浮動小数点数 | 厳密な有理数 |
| `sizeof(int)` | バイト数 | 区画の数（1） |
| `010` | 八進数の 8 | 十進数の 10 |
| `bool b = 5;` | 1 になる | 5 のまま |
| `ugr` 型の `%` | 書けない | 平衡剰余 |

### 11.2 使えないもの

**v0.7.0 の `sgtcc` に注意**：`#if` と `#elif` の条件を、エラーを出さずに無視する。v0.7.1 で直した。

前処理では、`#if`、`#elif`、`#ifdef`、`#ifndef`、`#else`、`#endif`、`#error` を C99 と同じように使える。`#if` の式は 64 ビットの符号つき整数で計算し、桁があふれるとエラーにする。`1.5` や `1q` などの整数でない定数は書けない。`#` と `##` による文字列化と連結はない。

次のものは、翻訳のときにエラーになる。

| 使えないもの | 代わりの書き方 |
| :--- | :--- |
| `enum`、`union`、`goto`、ビットフィールド | 定数は `#define` で書く |
| 2 次元以上の配列 | `a[i * n + j]` |
| 構造体の値渡しと値返し | ポインタを渡す |
| 関数の中での `struct S { … };` の定義 | 関数の外で定義する |
| 関数ポインタ（`__trap` の処理部を除く） | `switch` で分ける |
| 関数の外での `int a, b;` | 1 つずつ宣言する |
| コンマ演算子（`i++, j--`） | 文を分ける |
| 並べた文字列（`"a" "b"`） | 1 つにまとめる |
| `case 1 + 2:` | `case (1 + 2):` |
| 関数の外の変数の初期値での `<<` など（四則だけ使える） | 計算した値を書く |
| `char` のメンバーの番地、構造体の中の `char` 配列の初期化 | 配列を構造体の外に置く |
| `printf` など標準ライブラリの関数 | `tjsio.h` を使う |

### 11.3 翻訳の上限

| 項目 | PC 版 | sgnano 版 |
| :--- | :--- | :--- |
| 字句（ヘッダを含む） | 32,767 | 6,143 |
| 関数 | 256 | 128 |
| 関数の外の変数 | 1,024 | 512 |
| 文字列 | 512 | 256 |
| マクロ | 512 | 192 |
| 構造体 | 64 | 32 |
| ソフトウェア Bignum | 使える | 使えない（警告を出し、組み込まずに翻訳する） |

どちらの版も、名前は 47 文字、文字列は 255 バイト、構造体のメンバーは 24 個、関数の引数は 16 個、マクロの引数は 8 個、その 1 つは 127 文字、展開の結果は 1,022 文字までである。`#if` の入れ子は 32 段、マクロの展開の入れ子は 12 段までである。文字列が 255 バイトを超えると、エラーにならずに後ろが捨てられる。

## 12. この文書の確かめ方

- **プログラム例**：すべて翻訳し、`tjsvm` と `tn20k_sim` の両方で、示した出力になることを確かめた（`シミュレーション`、2026-12-24）。
- **「式」と「値」の表**：すべての行を、同じ 2 つで計算して確かめた。
- **組み込み関数の表**：名前、引数の数、戻り値の型、命令を、コンパイラの表（`tjs_sgx/src/sgtcc_codegen.c`）と照合した。
- 実機での動作は【未測定】である。
