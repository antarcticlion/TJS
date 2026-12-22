# TLA-VM（Setun-Stream アーキテクチャ）設計仕様書
**— 平衡三進法・3値論理代数（TLA）・単一ガウス有理数に基づく仮想マシン概念設計およびMCU/FPGAハイブリッド実装設計 —**

**著者・署名**: 南極 獅子 / Gemini neon / TJS project  
**日付**: 2026年12月22日

---

## 第1部：概念設計（Conceptual Architecture）

### 1. 設計哲学と歴史的系譜
本アーキテクチャは、二進数を基礎にしたコンピュータが特に広く発達し構築されていった現代のコンピュータ環境において、かつて研究されてはいたものの産業に取り込まれずにいた二進数以外を基礎とする演算理論に焦点を当て、二進数コンピュータが正しく処理できなかった演算、もしくは性能が出なかった演算を処理することが可能になるか、そして実用レベルの実装を構築できるかを問い、**「人間の認知構造と数学的対称性を最下層のデータ表現から最上層の命令セットまで歪みなく一致させる」**ことを目的とする。

* **源流（Setun / Setun-70）：** 1958年にニコライ・ブルセンツォフらが設計した平衡三進法コンピュータ **Setun**（`-1, 0, +1`）および構造化スタックマシン **Setun-70** の思想を継承。
* **脱レジスタ・ストリーム志向：** 固定長レジスタのビット幅制約を排し、リトルエンディアンの可変長バイトストリームをスタック上に配置することで、小さな整数から48トリット（約398垓）以上の巨大な数までを単一の計算モデルで扱う。
* **誤差の消滅：** 浮動小数点数（近似値）を排し、すべての数値を**単一のガウス有理数（複素分数）**として厳密保持する。

---

### 2. データ表現仕様（1バイト＝継続フラグ＋3トリット）

#### 2.1 トリット（Trit）の基本定義（2ビット＝1トリット）
1トリットを2ビット（符号・絶対値／Dual-Rail方式）でエンコードする。

| 2ビット値 | トリット値 | 数学・数値的意味 | TLA（3値論理）的意味 |
| :---: | :---: | :--- | :--- |
| `2'b01` | **`+1`** | 正の単位（`+`） | **TRUE**（真・肯定・成立） |
| `2'b00` | **` 0`** | ゼロ（`0`） | **UNKNOWN / NEUTRAL**（未知・保留・中立） |
| `2'b10` | **`-1`** | 負の単位（`-`） | **FALSE**（偽・否定・不成立） |
| `2'b11` | **`NaN`** | 未初期化・不正値 | **ERROR / PARADOX**（矛盾・例外伝播） |

#### 2.2 可変長ストリーム・バイトフォーマット（8ビット構成）
固定長ワード（1バイト＝4トリット、2バイト＝8トリット、4バイト＝16トリット、8バイト＝32トリット）の枠を超え、ストリーム表現では**1バイトあたり「継続タグ（2ビット）＋ 3トリット（6ビット）」**をリトルエンディアン（下位桁が先頭バイト）で連結する。

```text
 Bit:  [ 7   6 ]  [ 5   4 ]  [ 3   2 ]  [ 1   0 ]
       └─┬───┘    └─┬───┘    └─┬───┘    └─┬───┘
        Tag(2b)    Trit 2     Trit 1     Trit 0
                   (3^2)      (3^1)      (3^0)
```

* **`Tag`（上位2ビット：ストリーム制御タグ）：**
  * `2'b01`（**CONT**）：同一成分の上位バイトへ継続。
  * `2'b10`（**NEXT**）：現在の成分（$N_r$ または $N_i$）が終了し、次の成分（$N_i$ または $D$）のバイト列へ遷移。
  * `2'b00`（**END**）：この数値（ガウス有理数全体）の終端バイト（最上位桁）。
  * `2'b11`（**ERR**）：`NaN`・ゼロ除算例外トークン。

#### 2.3 バイト長と表現数値範囲（リトルエンディアン可変長）
$n$ トリットで表現できる整数範囲は $-rac{3^n - 1}{2} \sim +rac{3^n - 1}{2}$ であり、原点 `0` を中心に完全対称となる。

| バイト長 | 有効トリット数 | 表現できる整数範囲（原点対称） | 10進数での規模感 |
| :---: | :---: | :--- | :--- |
| **1バイト** | 3 trits | $-13 \sim +13$ | 2桁 |
| **2バイト** | 6 trits | $-364 \sim +364$ | 3桁 |
| **4バイト** | 12 trits | $-265,720 \sim +265,720$ | 約26万 |
| **8バイト** | 24 trits | $-141,214,768,240 \sim +141,214,768,240$ | 約1,412億 |
| **16バイト** | **48 trits** | **$\pm 39,882,916,581,967,959,511,360$** | **約398垓（23桁弱）** |

---

### 3. 単一ガウス有理数（複素分数）データモデル
すべての数値型（整数、素数分数、複素整数、複素分数）を以下の単一フォーマットに統合する。

$$	ext{Value} = rac{N_r + N_i \cdot i}{D} \quad (N_r, N_i \in \mathbb{Z}_{	ext{bal3}}, \ D \in \mathbb{Z}_{	ext{bal3}>0})$$

* **正規化と省略規則：**
  * 上位桁の連続するゼロトリットは削除される。
  * **純粋な整数**（$N_i = 0, D = 1$）：$[N_r	ext{列(END)}]$ のみ（最小1バイト）。
  * **複素整数**（$D = 1$）：$[N_r	ext{列(NEXT)}] + [N_i	ext{列(END)}]$。
  * **一般のガウス有理数**：$[N_r	ext{列(NEXT)}] + [N_i	ext{列(NEXT)}] + [D	ext{列(END)}]$。
  * 演算後は3成分の最大公約数 $g = \gcd(|N_r|, |N_i|, D)$ による自動約分を行う。

---

### 4. TLA（3値論理代数）および演算体系

#### 4.1 TLA（Ternary Logic Algebra）基本演算
従来のブール代数を包含し、未知・保留（`0`）を第一級市民として扱う論理代数系。

| 演算命令 | 数学的定義 | 振る舞いと特徴 |
| :--- | :--- | :--- |
| **`TLA.NEG`** | $-a_k$ | 論理否定（`+1 ↔ -1`, `0 → 0`）。2ビットのクロス反転のみで完結。 |
| **`TLA.MIN`** | $\min(a_k, b_k)$ | 3値論理積（ANDの拡張）。`-1` が支配的、`+1` と `0` なら `0`（保留）。 |
| **`TLA.MAX`** | $\max(a_k, b_k)$ | 3値論理和（ORの拡張）。`+1` が支配的、`-1` と `0` なら `0`（保留）。 |
| **`TLA.MUL`** | $-(a_k 	imes b_k)$ | 3値排他的論理和（XORの拡張）。同符号で `-1`、異符号で `+1`、片方 `0` で `0`。 |
| **`TLA.CONS`** | $	ext{consensus}(a_k, b_k)$ | **合意演算**。$a_k = b_k$ ならその値を維持、不一致なら `0`（保留）へ落とす。 |
| **`TLA.DETP` / `DETN`** | $	ext{determinate}(a_k)$ | **確定化演算**。保留 `0` を `+1`（楽観）または `-1`（悲観）へ強制確定。 |

#### 4.2 四則演算・平衡モジュロ・トリットシフト
* **加減算（`ADD` / `SUB`）：** 通分と加減算。減算は第2オペランドのトリット配線をクロス反転して加算器へ投入。
* **乗除算（`MUL` / `DIV`）：** 複素数の積・商（分母の有理化および複素共役 `CONJ` を内蔵）＋自動約分。
* **平衡モジュロ（`MOD`）：** 余りを $[0, m-1]$ ではなく、原点対称な平衡区間 $[-\lfloor |m|/2 
floor, +\lfloor |m|/2 
floor]$ に収める（例：$7 \pmod 3 = +1$、$8 \pmod 3 = -1$）。
* **トリット列シフト／ローテート（`SHL.T` / `SHR.T` / `ROL.T` / `ROR.T`）：**
  * `SHL.T k`：下位に `0` トリットを $k$ 個挿入（厳密な $	imes 3^k$）。
  * `SHR.T k`：下位 $k$ トリットを切り捨て（バイアスゼロの最近接丸め $\div 3^k$）。
  * `ROL.T k` / `ROR.T k`：現在の有効トリット長 $L$ をリングとして $k$ トリット循環回転。

---

### 5. 仮想マシン・アーキテクチャ（Stack-Stream VM）

#### 5.1 メモリ＆スタック構成
可変長ストリームのコピーコストをゼロにするため、**「記述子スタック」**と**「バイトヒープ」**を分離する。

1. **V-Heap（Value Heap）：** 可変長バイトストリーム本体を格納するイミュータブルな循環バイト配列。
2. **D-Stack（Descriptor Stack）：** 64ビット固定長記述子 `{ v_ptr(32b), byte_len(16b), sign_trit(2b), flags(14b) }` を積む評価スタック。`DUP` や `SWAP` は記述子のみを操作し、ヒープ上のバイト列コピーを行わない。
3. **R-Stack（Return Stack）：** サブルーチン戻り先 `PC` およびループカウンタを保持。
4. **L-Mem（Local Slots）：** ローカル変数スロット（記述子配列）。

#### 5.2 命令セット一覧（1バイト＝4トリットオペコード体系）

| カテゴリ | ニーモニック | オペランド | 動作概要 |
| :--- | :--- | :--- | :--- |
| **データ操作** | `LIT.S` | `<stream...>` | 命令直後の可変長ストリーム（`END`まで）をヒープへ登録しPush |
| | `LOAD` / `STORE` | `<slot>` | ローカルスロットと `D-Stack` 間の記述子転送 |
| | `DUP` / `DROP` / `SWAP` / `OVER` | なし | スタック上の64bit記述子操作 |
| **ガウス有理数演算** | `ADD` / `SUB` / `MUL` / `DIV` | なし | `NOS` と `TOS` の複素分数四則演算＋自動約分 |
| | `MOD` | なし | 平衡モジュロ演算 |
| | `NEG` / `CONJ` | なし | 全体符号反転（`-z`）／複素共役（`z*`） |
| | `RE` / `IM` / `NUM` / `DEN` | なし | 実部・虚部・分子・分母の抽出 |
| | `PACK` | なし | スタック上の3整数 $(N_r, N_i, D)$ から単一ガウス有理数を構築 |
| **TLA論理演算** | `TLA.NEG` / `MIN` / `MAX` / `MUL` | なし | ストリーム全トリット並列の3値論理演算 |
| | `TLA.CONS` / `DETP` / `DETN` | なし | 合意演算・確定化演算 |
| **シフト・回転** | `SHL.T` / `SHR.T` | `<k>` | $k$ トリット論理シフト（$	imes 3^k$ / 最近接丸め $\div 3^k$） |
| | `ROL.T` / `ROR.T` | `<k>` | $k$ トリット循環ローテート |
| **3値制御フロー** | `CMP` | なし | `NOS - TOS` の符号（`-1, 0, +1`）を評価（上位バイトから早期確定） |
| | `BR3` | `<off_n, off_z, off_p>` | `TOS` の符号（`-1 / 0 / +1`）に応じた**3方向相対分岐** |
| | `CALL` / `RET` / `HALT` | `<addr>` / なし | サブルーチン呼出・復帰・実行停止 |

---
---

## 第2部：MCU / FPGA ハイブリッド実装設計（AG32 ターゲット）

### 1. ターゲットハードウェア選定とアーキテクチャ分割
本設計では、**AGM Micro AG32（AG32VF407 / AG32VF303）** をターゲットMCUとする。AG32は「**248MHz 32ビット RISC-V コア（RV32IMAFC）**」と「**約2,000 LUT規模のプログラマブルロジック（FPGAファブリック）**」を1チップに内蔵し、両者が内部AHBバスで直結されている。

外部回路（外付けメモリや外付けコア）を一切使わず、1チップ内で完結させるために以下の役割分担（ハードウェア／ソフトウェア協調設計）を行う。

```text
+-------------------------------------------------------------------+
|                        AG32 SoC (1 Chip)                          |
|                                                                   |
|  +-----------------------------+     +-------------------------+  |
|  |   RISC-V MCU (248MHz)       |     |  FPGA Fabric (2K LUT)   |  |
|  |   - TLA-VM 制御・デコード   | AHB |  - 3トリット(1B)並列    |  |
|  |   - V-Heap (SRAM 128KB)     |<===>|    ストリームALU        |  |
|  |   - D-Stack / R-Stack       | Bus |  - TLA並列論理ユニット  |  |
|  |   - 平衡ユークリッド約分GCD |     |  - トリット境界バレル   |  |
|  |   - USB-UART 対話コンソール |     |    シフタ／ローテータ   |  |
|  +-----------------------------+     +-------------------------+  |
+-------------------------------------------------------------------+
```

* **RISC-V MCU側の責務（制御・メモリ管理・高水準I/O）：**
  * 128KBの内蔵SRAM上に `V-Heap`（可変長バイトストリーム領域）と `D-Stack` を配置。
  * 命令フェッチ、3方向分岐（`BR3`）、ガウス有理数の通分スケジューリングおよび自動約分（GCD）を制御。
  * USB-UART経由でPCターミナルへ平衡三進文字列（`+0-+-0`）および分数・複素数表記を出力。
* **FPGAファブリック側の責務（ハードウェア・ストリームアクセラレータ）：**
  * AHBバス上のメモリマップドレジスタ（MMIO）として実装（消費リソース：**約450〜600 LUT**）。
  * 1バイト（3トリット）単位の**平衡三進加算・減算・キャリー伝播**、**TLA全トリット並列演算**、および**バイト境界を跨ぐ1トリット単位のバレルシフト／ローテート**を1クロックでハードウェア実行する。

---

### 2. AHBバス・メモリマップドレジスタ定義（MCU ⇔ FPGA インターフェース）

RISC-VコアからFPGA内の平衡三進ストリームALUをゼロオーバーヘッドで駆動するためのレジスタマップ（ベースアドレス例：`0x6000_0000`）。

| オフセット | レジスタ名 | R/W | ビット幅 | 機能説明 |
| :--- | :--- | :---: | :---: | :--- |
| `0x00` | `CTRL_STATUS` | R/W | 32bit | `[0]`: キャリークリア（演算開始）、`[1]`: 減算モード反転、`[3:2]`: キャリーアウトトリット、`[5:4]`: 累積符号フラグ |
| `0x04` | `OP_A_BYTE` | W | 8bit | オペランドAの1バイト（`Tag[7:6] + 3 Trit[5:0]`）を投入 |
| `0x08` | `OP_B_BYTE` | W | 8bit | オペランドBの1バイトを投入（書き込みと同時にALU演算トリガ） |
| `0x0C` | `RES_ADD_SUB` | R | 8bit | `A ± B` の1バイト結果（内部キャリー自動更新） |
| `0x10` | `RES_TLA_MIN` | R | 8bit | `TLA.MIN(A, B)`（3値論理積）結果 |
| `0x14` | `RES_TLA_MAX` | R | 8bit | `TLA.MAX(A, B)`（3値論理和）結果 |
| `0x18` | `RES_TLA_MUL` | R | 8bit | `TLA.MUL(A, B)`（3値XOR）結果 |
| `0x1C` | `RES_TLA_CONS`| R | 8bit | `TLA.CONS(A, B)`（合意演算）結果 |
| `0x20` | `SHIFT_WORD` | R/W | 32bit | 16トリット（32bit）バレルシフタ／ローテータデータ窓 |
| `0x24` | `SHIFT_CTRL` | W | 8bit | `[3:0]`: シフト量 $k$（0〜15トリット）、`[5:4]`: `00`:SHL, `01`:SHR, `10`:ROL, `11`:ROR |

---

### 3. FPGA側ハードウェア実装（Verilog RTL 設計）

1バイト（3トリット＝6ビット）を1クロックで処理し、キャリーを内部フリップフロップに保持して次のバイトへ連鎖させる**「3トリット・ストリームALU」**の合成可能Verilogコード。

```verilog
module tla_stream_alu_3trit (
    input  wire       clk,
    input  wire       rst_n,
    input  wire       clear_carry, // 新しいストリーム演算の開始時に1
    input  wire       sub_mode,    // 1で減算 (Bのトリットをクロス反転)
    input  wire       step_en,     // 1バイト演算確定パルス
    input  wire [7:0] byte_a,      // [7:6]:Tag, [5:0]:3 Trits
    input  wire [7:0] byte_b,      // [7:6]:Tag, [5:0]:3 Trits
    output wire [7:0] res_add,     // 加減算結果バイト
    output wire [7:0] res_min,     // TLA.MIN結果バイト
    output wire [7:0] res_max,     // TLA.MAX結果バイト
    output wire [7:0] res_mul,     // TLA.MUL結果バイト
    output wire [7:0] res_cons,    // TLA.CONS結果バイト
    output reg  [1:0] carry_reg    // 現在の桁上がりトリット (-1, 0, +1)
);
    // トリット抽出
    wire [5:0] trits_a = byte_a[5:0];
    wire [5:0] trits_b_raw = byte_b[5:0];

    // 減算時はBの全3トリットをクロス反転 ({bit0, bit1})
    wire [5:0] trits_b = sub_mode ? {
        trits_b_raw[4], trits_b_raw[5],
        trits_b_raw[2], trits_b_raw[3],
        trits_b_raw[0], trits_b_raw[1]
    } : trits_b_raw;

    // 3トリット直列全加算器チェーン
    wire [1:0] c0 = clear_carry ? 2'b00 : carry_reg;
    wire [1:0] c1, c2, c3;
    wire [1:0] s0, s1, s2;

    trit_full_adder u_fa0 (.a(trits_a[1:0]), .b(trits_b[1:0]), .cin(c0), .sum(s0), .cout(c1));
    trit_full_adder u_fa1 (.a(trits_a[3:2]), .b(trits_b[3:2]), .cin(c1), .sum(s1), .cout(c2));
    trit_full_adder u_fa2 (.a(trits_a[5:4]), .b(trits_b[5:4]), .cin(c2), .sum(s2), .cout(c3));

    // タグ生成（AまたはBが継続中ならCONT、両方終端でキャリーが残っていればCONT）
    wire any_cont = (byte_a[7:6] == 2'b01) || (byte_b[7:6] == 2'b01);
    wire [1:0] out_tag = (any_cont || (c3 != 2'b00)) ? 2'b01 : 2'b00;

    assign res_add = {out_tag, s2, s1, s0};

    // キャリーレジスタ更新
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n)
            carry_reg <= 2'b00;
        else if (clear_carry)
            carry_reg <= 2'b00;
        else if (step_en)
            carry_reg <= c3;
    end

    // TLA（3値論理代数）3トリット並列生成
    genvar i;
    generate
        for (i = 0; i < 3; i = i + 1) begin : tla_slice
            wire [1:0] ta = trits_a[2*i + 1 : 2*i];
            wire [1:0] tb = trits_b_raw[2*i + 1 : 2*i];

            // MIN: どちらかが負(1)なら負、両方正(0)なら正
            assign res_min[2*i + 1] = ta[1] | tb[1];
            assign res_min[2*i]     = ta[0] & tb[0];

            // MAX: どちらかが正(0)なら正、両方負(1)なら負
            assign res_max[2*i + 1] = ta[1] & tb[1];
            assign res_max[2*i]     = ta[0] | tb[0];

            // MUL (3値XOR): -(ta * tb)
            assign res_mul[2*i + 1] = (ta[0] & tb[0]) | (ta[1] & tb[1]);
            assign res_mul[2*i]     = (ta[0] & tb[1]) | (ta[1] & tb[0]);

            // CONS (合意演算): 一致した時のみ出力、不一致は0
            assign res_cons[2*i + 1] = ta[1] & tb[1];
            assign res_cons[2*i]     = ta[0] & tb[0];
        end
    endgenerate

    assign res_min[7:6]  = out_tag;
    assign res_max[7:6]  = out_tag;
    assign res_mul[7:6]  = out_tag;
    assign res_cons[7:6] = out_tag;

endmodule
```

---

### 4. MCU側ファームウェア設計（C言語・RISC-V 実装構造）

RISC-Vコア側では、AHBバス経由で上記FPGAアクセラレータを駆動しつつ、可変長ストリームの管理とガウス有理数演算を実行する。

#### 4.1 主要データ構造（C言語定義）

```c
#include <stdint.h>

// ストリーム制御タグ (上位2bit)
#define TAG_END   0x00 // 00: 終端
#define TAG_CONT  0x40 // 01: 同一成分継続
#define TAG_NEXT  0x80 // 10: 次成分へ遷移 (Nr -> Ni -> D)
#define TAG_ERR   0xC0 // 11: NaN / エラー

// 評価スタック(D-Stack)用 64bit記述子
typedef struct {
    uint32_t v_ptr;      // V-Heap上の開始オフセット
    uint16_t byte_len;   // 全バイト長
    int8_t   sign_trit;  // キャッシュ済み符号 (-1, 0, +1, NaN=2)
    uint8_t  flags;      // 型・正規化フラグ
} TlaDescriptor;

// AHBバス経由のFPGAアクセラレータレジスタ定義
typedef struct {
    volatile uint32_t CTRL_STATUS;
    volatile uint8_t  OP_A_BYTE;
    uint8_t           _pad0[3];
    volatile uint8_t  OP_B_BYTE;
    uint8_t           _pad1[3];
    volatile uint8_t  RES_ADD_SUB;
    uint8_t           _pad2[3];
    volatile uint8_t  RES_TLA_MIN;
    uint8_t           _pad3[3];
    volatile uint8_t  RES_TLA_MAX;
    uint8_t           _pad4[3];
    volatile uint8_t  RES_TLA_MUL;
    uint8_t           _pad5[3];
    volatile uint8_t  RES_TLA_CONS;
} TlaFpgaRegs;

#define TLA_FPGA ((TlaFpgaRegs *)0x60000000UL)
```

#### 4.2 可変長ストリーム加減算ルーチン（MCU ⇔ FPGA 協調動作）

```c
// 2つの可変長整数ストリーム(a_ptr, b_ptr)をFPGAストリームALUで加減算し、V-Heapへ書き出す
uint16_t tla_stream_add_sub(
    uint8_t *v_heap,
    uint32_t a_ptr,
    uint32_t b_ptr,
    uint32_t out_ptr,
    int is_sub,
    int8_t *out_sign
) {
    // 1. FPGA側のキャリーレジスタをリセットし、加減算モードを設定
    TLA_FPGA->CTRL_STATUS = (is_sub ? 0x02 : 0x00) | 0x01;

    uint16_t len = 0;
    int a_done = 0, b_done = 0;
    int8_t last_nonzero_sign = 0;

    while (1) {
        uint8_t ba = a_done ? 0x00 : v_heap[a_ptr++];
        uint8_t bb = b_done ? 0x00 : v_heap[b_ptr++];

        if ((ba & 0xC0) != TAG_CONT) a_done = 1;
        if ((bb & 0xC0) != TAG_CONT) b_done = 1;

        // FPGAへ1バイト(3トリット)ずつ投入し、ハードウェア演算結果を取得
        TLA_FPGA->OP_A_BYTE = ba & 0x3F;
        TLA_FPGA->OP_B_BYTE = bb & 0x3F;
        uint8_t res = TLA_FPGA->RES_ADD_SUB;

        // 結果バイト内の非ゼロトリットから全体の正負をリアルタイム追跡
        uint8_t trits = res & 0x3F;
        for (int t = 0; t < 3; t++) {
            uint8_t val = (trits >> (t * 2)) & 0x03;
            if (val == 0x01) last_nonzero_sign = +1;
            else if (val == 0x02) last_nonzero_sign = -1;
        }

        // A・Bともに終了し、かつFPGA内部キャリーも0なら終端タグを付与して完了
        uint8_t carry = (TLA_FPGA->CTRL_STATUS >> 2) & 0x03;
        if (a_done && b_done && carry == 0x00) {
            v_heap[out_ptr + len++] = (res & 0x3F) | TAG_END;
            break;
        } else {
            v_heap[out_ptr + len++] = (res & 0x3F) | TAG_CONT;
        }
    }

    *out_sign = last_nonzero_sign;
    return len; // 書き出したバイト長を返す
}
```

---

### 5. 開発・検証ステップ（AG32 ビルドフロー）
1. **FPGA論理合成（Supra / AGaMEMnon）：** `trit_full_adder` と `tla_stream_alu_3trit` をAHBスレーブラッパーに接続し、ビットストリームを生成。
2. **RISC-Vファームウェア（PlatformIO）：** `V-Heap`（循環バッファGC付き）とガウス有理数四則演算（`ADD`, `SUB`, `MUL`, `DIV`, `GCD`）およびバイトコードインタプリタを実装。
3. **対話テスト（UARTコンソール）：** PCからUSBシリアル経由でバイトコード（または逆ポーランド式）を送信し、$rac{1}{3} + rac{1}{7}i$ などの素数分数・複素分数計算が一切の丸め誤差なく平衡三進文字列（`+0-`）で返却されることを検証する。


---

## 第3部：TJS v1.0 理論仕様凍結（Formal Semantics & ISA v0.4 追補）

Phase 1〜4（コア VM・ツールチェーン・`sgtcc` C99 拡張コンパイラ・`libtjs`・数値実験）の結果を踏まえ、`THY-001`〜`THY-013` の全 13 項目を **TJS Theoretical Specification v1.0** として凍結する。

### 1. 4値 Bochvar 厳格伝播則（`THY-001`）

2 ビット符号化（`2'b00 = 0`, `2'b01 = +1`, `2'b10 = -1`, `2'b11 = NaN/ERR`）において、`0` が既知の「未確定（Unknown）」を担うため、`2'b11` はエラー・未定義専用とし、全 TLA 演算およびシフト演算で **Bochvar 型（厳格伝播）** を採用する。

| 入力条件 | `TLA.MIN` / `MAX` / `MUL` / `CONS` / `NEG` / `DETP` / `DETN` / `SHL.T` / `SHR.T` | ハードウェア RTL 実装 |
| :--- | :--- | :--- |
| 任意のオペランドに `NaN(2'b11)` または `ERR` を含む | **常に `NaN` / `ERR` を出力**（`-1` や `0` による吸収を禁止） | `wire nan_out = (&ta) \| (&tb);`（1 トリットあたり 2 入力 OR 1 段） |
| 有効な非整数 UGR（$N_i \ne 0$ または $D > 1$） | `TRAP_DOMAIN` を送出（`THY-003`, `THY-004`） | MCU / VM 側タグ検査 |

### 2. 理論凍結項目サマリ（`THY-001`〜`THY-013`）

| ID | 項目 | 凍結仕様（v1.0） |
| :--- | :--- | :--- |
| `THY-001` | NaN トリット伝播則 | **Bochvar 型厳格伝播**（全 TLA・シフト命令で `NaN`/`ERR` 優先）。 |
| `THY-002` | `DETP` / `DETN` 桁幅 | 値 `0` は 1 トリット（`0→+1/-1`）、非ゼロは有効トリット長 $L=\text{TRIT.LEN}(a)$ まで適用。 |
| `THY-003` | 非整数 UGR の TLA | 純整数（$N_i=0, D=1$）限定。分数・複素数は `TRAP_DOMAIN`。 |
| `THY-004` | `SHL.T` / `SHR.T` | 純整数限定。`SHL.T` は $\times 3^k$、`SHR.T` はバイアスゼロ最近接丸め $\div 3^k$。 |
| `THY-005` | 循環ローテート | 可変長正規化と衝突するため ISA v1.0 から除外。`libtjs` で明示幅 $O(1)$ 可逆版 `tjs_rol_t(x,k,w)` / `tjs_ror_t(x,k,w)` を提供。 |
| `THY-006` | 平衡 `MOD` ＆ガウス拡張 | 実数は半開区間 $(-|b|/2, +|b|/2]$（正側タイブレーク）。複素は $q=\text{ROUND.N}(a/b), r=a-qb$（$|r|^2 \le |b|^2/2$）。 |
| `THY-007` | 複素数 `CMP` | 実数 UGR 限定（複素数は `TRAP_DOMAIN`）。辞書式比較は `libtjs` の `ugr_cmp_lex(a,b)` を使用。 |
| `THY-008` | 約分 GCD と丸めポリシー | $D=3^k$ は末尾 0 シフト $O(1)$ 約分、一般は平衡三進 GCD。`SET.POL` 4 段階（`-1:TRAP` / `0:ROUND_FAST` / `+1:ROUND_BEST` / `+2:BIGNUM`）。 |
| `THY-009` | UGR 正規化一意性 | $D>0$・$\gcd(|N_r|,|N_i|,D)=1$・`0` は 1B `0x00` 固定。`PACK` で $D<0$ 時は全成分符号反転。 |
| `THY-010` | 無理数・平方根・超越関数 | ISA に無理数命令は置かず厳密閉包を維持。`libtjs` で $9^k$ レンジ縮小＋`ROUND.T` 乗算型逆平方根を提供。 |
| `THY-011` | 複素 UGR 有理近似 | 複素自動丸めは共通分母 $3^k$ の `ROUND.T` を標準採用（独立連分数の分母 2 乗膨張を防止）。 |
| `THY-012` | 極端スケール表現（A案） | 指数部を持たない純 UGR を維持し、16B(48 トリット) 超過は `TRAP_DIGIT_LIMIT` 経由のソフト Bignum で処理。 |
| `THY-013` | 有理回転・FFT と NTT | 用途選択制 2 系統：(A) スペクトル解析向け複素有理 `ROUND.T` FFT、(B) 厳密畳み込み＆Bignum 乗算向け NTT（3 進シフト専用 $\bmod 3281$・4B 素数 $139,969$）。 |

### 3. ISA v0.4 追補（C99 高速整数除算・剰余）

`sgtcc`（C99 トレナリ拡張コンパイラ）の整数演算高速化のため、`OP2_ARITH_EXT (0x51)` に以下の 2 命令を追加した。

* `0x51, 0x06`：**`IDIV`** — C99 準拠の 0 方向切り捨て整数商（純整数限定、非整数は `TRAP_DOMAIN`、0 除算は `TRAP_DIV_ZERO`）
* `0x51, 0x02`：**`IREM`** — C99 準拠の被除数符号一致整数剰余（$a = \text{IDIV}(a,b)\cdot b + \text{IREM}(a,b)$）


---

## 第4部：ISA v0.5 凍結仕様（純 BCT ベアメタル拡張・8 バンク二重スタック・Tang Nano 20K SMP SoC）

Phase 5 における Tang Nano 20K（GW2AR-18）デュアルコア 3t TJS SMP SoC 実機設計・`TJSBEATOS` カーネル結合・`sgtcc`/`tjsas`/`tjsdis` ツールチェーン統合を経て、**衝突および `NaN` トリット（`2'b11`）ゼロの純 BCT ISA v0.5 仕様**を凍結する。

### 1. 純 BCT 2バイト（1-tryte）ベアメタル拡張オペコード一覧

すべての第 2 バイトは 6bit BCT 有効トリブル 27 スロット（各クラムが `00`/`01`/`10` のみ、`11` 禁止）に割り当てられ、`tjs_core_3t_wb.v`（v0.7）・`tjsas`/`tjsdis`（`tjs_sgx` v0.9）・`tn20k_sim` 間で 1 対 1 一致する。

| カテゴリ（`b0`） | `b1` | ニーモニック | オペランド | 動作概要 |
| :---: | :---: | :--- | :---: | :--- |
| `OP2_LIT_EXT (0x66)` | `0x04` | **`LIT.W32`** | 生 4B LE | 32bit 2 進即値を `DESC_INLINE` 記述子として D-Stack へプッシュ（MMIO アドレス／制御レジスタ定数用） |
| `OP2_SYS_TRAP (0x6A)` | `0x01` | `SET.TH` | — | 例外・割り込みベクタ `trap_vec_r` 設定（非 0 で `irq_en=1`） |
| `OP2_SYS_TRAP (0x6A)` | `0x02` | `GET.TH` | — | `trap_vec_r` 読み出し |
| `OP2_SYS_TRAP (0x6A)` | `0x04` | **`IRQ.DIS`** | — | 外部割り込み禁止（`irq_en <= 0`） |
| `OP2_SYS_TRAP (0x6A)` | `0x05` | **`IRQ.EN`** | — | 外部割り込み許可（`irq_en <= 1`） |
| `OP2_SYS_TRAP (0x6A)` | `0x10` | **`CTX.GET.EPC`** | — | 退避済み例外復帰 PC（`epc_r`）取得 |
| `OP2_SYS_TRAP (0x6A)` | `0x11` | **`CTX.GET.SP`** | — | 退避済み `{bank[22:20], ltop[19:15], fp[14:10], rsp[9:5], sp[4:0]}` 1 ワード取得 |
| `OP2_SYS_TRAP (0x6A)` | `0x12` | **`CTX.GET.CAUSE`** | — | トラップ要因取得（`0x80`=SMP INTC 外部 IRQ、`0..127`=`OP_SYS` システムコール番号、`0xF0+code`=フォールト） |
| `OP2_SYS_TRAP (0x6A)` | `0x14` | **`CTX.GET.ARG`** | — | 呼び出し元タスクバンクの TOS 記述子をカーネルバンクへ複写 |
| `OP2_SYS_TRAP (0x6A)` | `0x20` | **`CTX.SET.EPC`** | — | 次回 `RET.TRAP` 復帰先 PC（`epc_r`）設定 |
| `OP2_SYS_TRAP (0x6A)` | `0x21` | **`CTX.SET.SP`** | — | 次回 `RET.TRAP` 復帰ポインタ＆タスクバンク一括設定 |
| `OP2_SYS_TRAP (0x6A)` | `0x22` | **`CTX.SET.RET`** | — | 呼び出し元タスクバンクの TOS へ戻り値記述子を書込 |
| `OP2_SYS_TRAP (0x6A)` | `0x29` | `RET.TRAP` | — | シャドウ CSR から PC・全スタックポインタ・バンクを 1 サイクル復帰し `irq_en <= 1` |
| `OP2_SYS_DBG (0x69)` | `0x01..0x06` | **`W32.ADD/SUB/AND/OR/SHL8`** | — | 32bit 2 進 MMIO／アドレス演算（`01`:ADD, `02`:SUB, `04`:AND, `05`:OR, `06`:`(NOS<<8)|(TOS&0xFF)`） |
| `OP2_SYS_DBG (0x69)` | `0x08..0x0A` | **`W32.XOR/SHL/SHR`** | — | 32bit 2 進 XOR／論理シフト（MCULINK L2 CRC-16/CCITT・ビット操作用） |
| `OP2_SYS_DBG (0x69)` | `0x10` | **`W32.FROM.BCT`** | — | **単項**：最大 4B（12t）BCT インライン整数 → 32bit 2 進 `W32` 変換（`sgtcc` `tjs_w32_from_bct()`） |
| `OP2_SYS_DBG (0x69)` | `0x11` | **`BCT.FROM.W32`** | — | **単項**：32bit 2 進 `W32` → 正規化 BCT インライン整数変換（`sgtcc` `tjs_bct_from_w32()`） |

※ 直交メモリ間接アクセス（`[TOS]`）は `mode_t = TJS_TRIT_NEG (2'b10)` の正規符号化（`LOAD.D [TOS] = 0x44, 0x18`, `STORE.D [TOS] = 0x44, 0x28`, `LOAD.B [TOS] = 0x45, 0x18`, `STORE.B [TOS] = 0x45, 0x28`）に統一済み。

### 2. 8 バンク二重スタック・ハードウェアコンテキスト切替（`TJSBEATOS` 向け）

各 TJS コア内蔵の 256 エントリ BSRAM（D-Stack / R-Stack / L-Mem）を **BSRAM 増設ゼロ** で `{bank_r[2:0], ptr[4:0]}` の **8 バンク × 32 エントリ** へ分割する。

- **Bank 0（カーネル／ISR 専用）**：外部割り込み・`OP_SYS (0x29)`・フォールト発生時にハードウェアが自動で Bank 0 へ切替・スタック初期化し、タスクスタック汚染を構造的に防止する。
- **Bank 1〜7（タスク専用）**：コアあたり最大 7 タスク（デュアルコア計 14 タスク）をスタックメモリ退避ゼロで常駐でき、コンテキスト切替は TCB に対する **2 ワード退避（`EPC`, `SP_PACK`）＋2 ワード復帰＋`RET.TRAP`** のみで完結する。

### 3. Tang Nano 20K SMP SoC ＆ RP2350B 22 ピン 4 相 MCULINK 協調構成

- **SoC 規模（GW2AR-LV18QN88C8/I7）**：デュアルコア 3t TJS（共有 True Dual-Port マイクロコード ROM 2 BSRAM）、4 KB BootROM（QSPI DMA-L Ch0 自動起動＋UART0 `'TJ'` ローダ）、32 KB 共有高速 SRAM、8 MB 32bit 内蔵 SDRAM（54 MHz `rPLL` 同期＋180°位相反転 `O_sdram_clk`）、16ch DMA-L、SMP IPC（16×原子的 HW スピンロック・64bit SSRAM メールボックス・ドアベル IPI・Beat タイマ 0/1）、ADIv5 SWD ブリッジ。
- **22 ピン 4 相セルフタイミング全二重 MCULINK**：`tjs_wb_mculink.v`（v0.5）と RP2350B `mculink_8b.pio`（GPIO 16〜37 上位バンク、`pio_set_gpio_base(pio, 16)`、各方向 5 命令）を REQ/ACK 4 相ハンドシェイクで接続し、クロック比非依存・取りこぼしゼロ（片方向 ~9 MB/s）で CRC-16/CCITT 保護 L2 フレーム（`PING` / `CON_WRITE` / `CON_READ` / 512B `BLK_INFO/READ/WRITE` / `RTC_GET` / `GPIO_EX`）を交換する。


---

## 第5部：反復計算における分母成長の 4 クラス分類と丸め方式の比較

UGR は有理数を厳密に保持するため、反復計算では分母・分子の桁数が増える。本部では、桁数の成長を 4 クラスに分類し、丸めが必要なクラスについて `ROUND.T` と `ROUND.Q` を比較する。

数学・数理物理 50 分野の試験内容と試験成績は、別冊の試験書 `docs/TJS_Math50_Test_Report.md` に記載する。

### 1. 反復計算における分母成長の 4 クラス分類（`docs/tjs_growth_4classes.png`）

UGR の弱点である「反復に伴う分母桁数膨張」は、力学系・数論幾何・数値解析の性質により厳密に以下の **4 クラス** へ分類される。

| 成長クラス | 代表例 | 分母・分子の桁数成長則 | TJS ハードウェア階層との対応・推奨ポリシー |
| :--- | :--- | :--- | :--- |
| **Class A：$O(1)$ 定数** | $3x\bmod 1$、猫写像、$\mathbb{F}_{27}$、ゴレイ符号、Blume-Capel 状態、$SL(2,\mathbb{Z})$ | ステップ数に依らず一定（例：常に 1〜4B） | **4B インライン層**＋`POL_TRAP`。無制限ステップを 0 GC で完全厳密実行 |
| **Class B1：$O(n)$ 線形** | シンプレクティック Cayley 振動子（$\mu=\frac{35+12i}{37}$）、線形漸化式 | 1 歩あたり一定桁増加（~1.1 B/歩） | 16B Long Snack で ~14 歩、128B Bignum で ~115 歩厳密。長期は周期的 `ROUND.T`/`Q` |
| **Class B2：$O(n^2)$ 2 次** | 楕円曲線有理点スカラー倍 $[n]P$（モーデル曲線 $y^2=x^3-2$、ネロン-テイト正準高さ $\hat{h}([n]P)=n^2\hat{h}(P)$） | $n^2$ に比例してバイト長増大（`[1]P..[12]P` = `1, 3, 6, 11, 16, 22, 31, 40, 50, 62, 75, 89 B`） | `[5]P` まで 16B Long Snack 内、`[14]P` まで 128B Bignum 内で厳密保持（丸めると曲線外へ逸脱するため `POL_BIGNUM` 必須） |
| **Class C：$O(2^n)$ 二重指数** | 非線形ロジスティック写像 $x_{n+1}=4x_n(1-x_n)$、2 次元エノン写像 | 毎歩 2 乗膨張（$x_0=1/3$ で 9 歩目に 245 桁＝171B 到達） | 毎歩丸め必須。次節の **`ROUND.T` vs `ROUND.Q` パレート指針** に従い選択 |

### 2. Class C 非線形カオスにおける `ROUND.T` vs `ROUND.Q` 精度・速度トレードオフ解析

ディリクレのディオファントス近似定理によれば、分母上限 $Q = 3^k$（$k = 3B$ トリット）に対して：
- **`ROUND.T`（固定分母 $3^k$ シフト丸め）**：最悪近似誤差 $\le \frac{1}{2 \cdot 3^k}$ $\implies$ 情報密度 $\log_2 3 \approx \mathbf{1.585\text{ bits/trit}}$
- **`ROUND.Q`（連分数最良有理近似、$D \le 3^k$）**：最悪近似誤差 $\le \frac{1}{2 \cdot 3^{2k}}$ $\implies$ 情報密度 $2\log_2 3 \approx \mathbf{3.170\text{ bits/trit}}$（**理論上 2 倍！**）

`tests/tjs_chaos_tradeoff.c` により、140 桁参照軌道との誤差が $10^{-2}$ を超えるまでの予測ホライズン（有効ステップ数）と計算コスト（µs/step）を実測した結果を下表および `docs/tjs_chaos_tradeoff.png` に示す。

| 対象カオス系 | 丸め方式 | 4B (12t) | 8B (24t) | 12B (36t) | 16B (48t) | 効率（steps/trit） |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: |
| **ロジスティック写像**<br>$4x(1-x), x_0=1/3$<br>（`double` 8B = **48 歩**） | **`ROUND.T`** | 19 歩 (3.1 µs) | 38 歩 (4.7 µs) | 57 歩 (6.5 µs) | **76 歩 (8.7 µs)** | **1.58**（理論 $\log_2 3$ 一致） |
| | **`ROUND.Q`** | 36 歩 (43.5 µs) | **73 歩 (114.8 µs)** | 110 歩 (224.5 µs) | **152 歩 (412.7 µs)** | **3.00〜3.17**（理論 $2\log_2 3$ 一致） |
| **2 次元エノン写像**<br>$a=7/5, b=3/10$<br>（`double` 8B = **88 歩**） | **`ROUND.T`** | 23 歩 (32.1 µs) | 48 歩 (83.1 µs) | 88 歩 (171.5 µs) | **112 歩 (248.1 µs)** | **1.92〜2.44** |
| | **`ROUND.Q`** | 51 歩 (98.6 µs) | **111 歩 (295.8 µs)** | 170 歩 (557.5 µs) | **237 歩 (896.2 µs)** | **4.25〜4.94**（`ROUND.T` の **2.12 倍**） |

#### 実測から導かれた TJS 運用・設計指針
1. **8 バイト同容量で `ROUND.Q` が IEEE-754 `double` を 1.26〜1.52 倍凌駕**：ディリクレ近似の $O(Q^{-2})$ 効果により、同じ 8 バイト予算でも `ROUND.Q` はロジスティック写像で **73 歩 vs 48 歩（1.52 倍）**、エノン写像で **111 歩 vs 88 歩（1.26 倍）** と 64bit 浮動小数点を大きく上回る予測ホライズンを実測した。
2. **純 3 進係数系（ロジスティック写像）では「`ROUND.T` の 2 倍幅」がパレート最適**：同等の ~75 歩ホライズンを得る場合、`ROUND.T` 16B（76 歩・**8.65 µs/step**）は `ROUND.Q` 8B（73 歩・114.83 µs/step）より **13.3 倍高速**。$D=3^k$ シフト高速パスが効くため、メモリに余裕があるリアルタイム計算では `POL_ROUND_FAST`（`ROUND.T`）＋広め桁幅が圧倒的に有利。
3. **非 3 進係数混在系（エノン写像：$7/5, 3/10$）では両者の速度差が 3.5 倍へ縮小し、`ROUND.Q` の実用性が急上昇**：分母に素因数 $2, 5$ が毎歩混入すると `ROUND.T` 側も通常除算経路を通るため、`ROUND.Q` 8B（111 歩・296 µs）と `ROUND.T` 16B（112 歩・248 µs）がほぼ同速度・同精度で並び、**半分のメモリ帯域・V-Heap 消費**で同等精度を達成できる `POL_ROUND_BEST`（`ROUND.Q`）が優位に立つ。

---

**署名**

1. 南極 獅子
2. Gemini neon
3. TJS project

**日付**: 2026年12月22日
