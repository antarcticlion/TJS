# Tang Nano 20K TJS SoC（1コア）— Wishbone B4 レジスタマップ仕様書 (v0.3)

**著者・署名**: 南極 獅子 / Gemini Neon / Claude Opus / TJS project  
**日付**: 2026年12月24日（v0.3：ISA v0.7。ホスト VM が持つレジスタを追記。v0.2：2コアから1コアへ変更）

**ターゲット**: Sipeed Tang Nano 20K (`GW2AR-LV18QN88C8/I7`: 20,736 LUT4 / 15,552 FF / 46 BSRAM / 41.5Kb SSRAM / 48 DSP / 8MB 32-bit SDRAM / 8MB QSPI NOR Flash)
**アーキテクチャ**: 3t TJS 1コア（1リング・MMUなし・コプロなし）＋ `TJSBEATOS` ハードウェア支援 ＋ **DMA-L 8ch（チャネル別コンテキスト・Scatter-Gather・BCT `TAG_END` 終端）** ＋ 22ピン MCULINK ＋ UART0/1 ＋ SWD ＋ 16bit GPIO

---

## 1. Wishbone B4 メインアドレスマップ（32bit 空間）

マスタ 3 本（`M0`: TJS コア / `M2`: DMA-L 8ch / `M3`: SWD-to-Wishbone。`M1` は欠番）× スレーブ 6 窓。

**予約レジスタ**：以前の版で2つ目のコアに使っていたレジスタとビットは、アドレスを変えずに予約とした。読むと `0` を返し、書き込みは無視される。

| スレーブ | アドレス範囲 | サイズ | 名称 | 備考 |
| :---: | :--- | :---: | :--- | :--- |
| `S0` | `0x0000_0000` – `0x0000_0FFF` | 4 KB | **BootROM** (2 BSRAM) | リセット直後の QSPI / UART0 ローダ（Read-Only。書き込みは無視する） |
| `S1` | `0x1000_0000` – `0x1000_6FFF` | 28 KB | **Shared Fast SRAM** (14 BSRAM) | `TJSBEATOS` カーネル・共有 TCB・IPC ワーク（0ウェイト） |
| `S2` | `0x2000_0000` – `0x207F_FFFF` | 8 MB | **32-bit SDRAM** | `.tjs` の像（コードと変数。最大 1 MB）は先頭（`0x2000_0000`）から、V-Heap は `0x2010_0000` – `0x2017_FFFF`（512 KB。回収はなく、使い切ると `TRAP_OOM`） |
| `S3` | `0x3000_0000` – `0x307F_FFFF` | 8 MB | **QSPI NOR Flash (XIP)** | `0x3010_0000`〜 がユーザ領域（~7 MB、MSPI Dual-Purpose） |
| `S4` | `0x4000_0000` – `0x4000_FFFF` | 64 KB | **Peripheral Sub-Decoder** | 低速ペリフェラル群（下記 4 KB スロット割当） |
| `S5` | `0x5000_0000` – `0x5000_FFFF` | 64 KB | **Expansion Aperture** | 将来アクセラレータ予約（GCD/NTT 等を後から挿入可能） |

### ペリフェラル・サブデコーダ（`0x4000_0000` 配下）

| スロット | ベースアドレス | モジュール | 概要 |
| :---: | :--- | :--- | :--- |
| `P0` | `0x4000_0000` | `tjs_wb_smp_ipc` | Beat タイマ・16ch HW スピンロック＆3値セマフォ |
| `P1` | `0x4000_1000` | `tjs_wb_intc` | 割り込みコントローラ（32 IRQ・マスク・優先度・`BASEPRI` 閾値・Claim/Complete） |
| `P2` | `0x4000_2000` | `tjs_wb_dmal_8ch` | **DMA-L 8ch**（チャネル別コンテキスト・DREQ・`CHAIN_TO`・Scatter-Gather・BCT `TAG_END` 終端） |
| `P3` | `0x4000_3000` | `tjs_wb_mculink` | 22 ピン全二重 MCULINK（8b TX＋8b RX＋6b フロー制御・2KB+2KB FIFO） |
| `P4` | `0x4000_4000` | `tjs_wb_uart` (0) | UART0（オンボード BL616 USB-UART、1KB TX/RX FIFO） |
| `P5` | `0x4000_5000` | `tjs_wb_uart` (1) | UART1（外部 2 ピン、64B+64B SSRAM FIFO、DREQ 対応） |
| `P6` | `0x4000_6000` | `tjs_wb_gpio` | 16bit GPIO（ヘッダ 8＋LED 6＋Btn 2、原子的 SET/CLR/TGL・エッジ IRQ・3値 Tri-state） |
| `P7` | `0x4000_7000` | `tjs_wb_qspi` | QSPI NOR Flash コマンド／消去／ページプログラム制御 |
| `P8` | `0x4000_8000` | `tjs_wb_debug` | デバッグ制御（SWD 経由の Halt/Resume/Step・状態参照）。`DBG_STAT[0]` は、実行中の命令が終わってから `1` になる |
| `P9`〜`PF` | `0x4000_9000`〜 | 割り当てなし | バスエラーを返す（`0x4001_0000` 以降も同じ）。コアはエラーを無視して続け、読んだ値は `0` になる |

**ホスト VM（`tjsvm`）にあるもの**（ISA v0.7）：`S1`、`S2` のうち像と V-Heap、`P0` の `SYS_VER`・`MTIME`・スピンロック、`P4` の `DATA`・`STAT`。`MTIME` は PC の時計から 54 MHz に換算した値である。UART0 はいつでも送信でき、`DATA` を読むと入力を待つ（入力の終わりは `0xFFFF_FFFF`）。そのほかのレジスタは 0 を返し、書き込みを無視する。割り込みは起きない。

---

## 2. 割り込み（IRQ 0..31）＆ DMA DREQ マップ

### IRQ 番号割当（`tjs_wb_intc`）

| IRQ | ソース | 用途 |
| :---: | :--- | :--- |
| `0` | `BEAT_TIMER0` | プリエンプション用 Beat ティック割り込み（`1` は予約） |
| `2` | `SW_PEND0` | 遅延ディスパッチ（`3` は予約。`M33BEATOS` の PendSV 相当） |
| `4..7` | （周辺の割り当てなし） | タスク間・SWD ホストからの通知用。INTC の `SOFT_PEND` で立て、Claim で消える |
| `8` / `9` | `MCULINK_RX` / `MCULINK_TX` | MCULINK 受信／フレーム到着・送信空き通知 |
| `10` / `11` | `UART0` / `UART1` | UART0 / UART1 送受信割り込み |
| `12` | `GPIO_EDGE` | GPIO 16bit 立上り／立下りエッジ割り込み |
| `13` | `QSPI_DONE` | QSPI コマンド完了割り込み |
| `14` | `DMAL_ERR` | DMA-L 異常（BCT `TAG_ERR` 検知またはバスエラー） |
| `15` | `RESERVED` | 将来拡張用 |
| `16..23` | `DMAL_CH[0..7]` | DMA-L チャネル 0〜7 個別転送完了割り込み（`24..31` は予約） |

### DMA-L DREQ 番号割当（`CH_CTRL[8:5]`）

| DREQ | ペリフェラル | 方向 |
| :---: | :--- | :---: |
| `0` | `DREQ_NONE` (常時レディ) | Mem ⇔ Mem / BCT GC 退避 |
| `1` / `2` | `MCULINK_TX` / `MCULINK_RX` | Mem → MCULINK / MCULINK → Mem |
| `3` / `4` | `UART0_TX` / `UART0_RX` | Mem → UART0 / UART0 → Mem |
| `5` / `6` | `UART1_TX` / `UART1_RX` | Mem → UART1 / UART1 → Mem |
| `7` / `8` | `QSPI_TX` / `QSPI_RX` | Mem → QSPI / QSPI → Mem |

---

## 3. 主要ペリフェラル・レジスタ詳細

### 3.1 IPC (`0x4000_0000`)
* `0x000 CORE_ID` (R): アクセス元バスマスタ ID（コア=`0`, DMA=`2`, SWD=`3`）
* `0x004 SYS_VER` (R): `0x544A_2001`（`"TJ"` 20K v0.1）
* `0x008 CORE_CTRL` (R/W): `[0]` Run, `[8]` Reset（`[1]`・`[9]` は予約）
* `0x00C`: 予約
* `0x010 MTIME_LO` / `0x014 MTIME_HI` (R/W): 64bit グローバル Beat カウンタ
* `0x018 BEAT_CMP0` / `0x01C BEAT_RELOAD0`（`0x020`・`0x024` は予約）
* `0x028 BEAT_CTRL` (R/W): `[0]` en0, `[8]` pend0(W1C), `[16]` sw_pend0_set(W1S), `[24]` sw_pend0_clr(W1C)
* `0x02C..0x07C`: 予約（ドアベルとメールボックスは撤去した。通知は INTC の `SOFT_PEND`（`0x4000_101C`、W1S）、データの受け渡しは共有 SRAM とスピンロックで行う）
* `0x080..0x0BC SPINLOCK[0..15]`: **Read = 原子的 Test-and-Set**（未取得なら取得して `0` を返す、取得済なら `1`）、**Write `0` = 解放**
* `0x0C0..0x0FC TSEM[0..15]`: **3 値セマフォ**（`-1`: エラー/ロック中, `0`: 保留, `+1`: 完了/解放）

### 3.2 DMA-L 8ch (`0x4000_2000`)
* **グローバル制御 (`0x000..0x01C`)**: `DMA_GCTRL` (`0x000`), `DMA_CH_EN` (`0x004`), `DMA_CH_TRIG` (`0x008` W1S), `DMA_CH_ABORT` (`0x00C` W1S), `DMA_IRQ_STAT` (`0x010` R/W1C), `DMA_IRQ_EN` (`0x014`), `DMA_ERR_STAT` (`0x018` R/W1C), `DMA_ACTIVE_CH` (`0x01C`)
* **チャネル別コンテキスト (`0x100 + ch * 0x20`, `ch = 0..7`)**（`0x200` 以降は予約で、読むと 0、書いても無視）:
  * `+0x00 SRC_ADDR` (32bit)
  * `+0x04 DST_ADDR` (32bit)
  * `+0x08 XFER_CNT` (残り転送回数。`BCT_TERM_EN=1` 時は最大安全上限バイト数)
  * `+0x0C CH_CTRL`:
    * `[0]` `EN`、`[2:1]` `SIZE` (`00`=8b, `01`=16b, `10`=32b)、`[3]` `SRC_INC`、`[4]` `DST_INC`
    * `[8:5]` `DREQ_SEL` (0..8)、`[12:9]` `CHAIN_TO` (0..7; 自チャネル番号と 8..15 は無効)
    * `[13]` `SG_EN`（Scatter-Gather 連結記述子自動フェッチ有効）
    * `[14]` `BCT_TERM_EN`（バイト転送時に上位 2bit タグを監視し `TAG_END(2'b00)` で正常完了・`TAG_ERR(2'b11)` でエラー停止）
    * `[15]` `RING_SEL` (0=SRC, 1=DST)、`[19:16]` `RING_SIZE` ($2^N$ バイト折り返し, 0=無効)、`[20]` `IRQ_EN`
  * `+0x10 NEXT_DESC`: Scatter-Gather 時の次記述子先頭アドレス（`0` で終端。メモリ上 5 ワード配置：`{SRC, DST, CNT, CTRL, NEXT_DESC}`）
  * `+0x14 BCT_ACTUAL` (R): `[15:0]` 実転送バイト数、`[30]` `tag_end_hit`、`[31]` `tag_err_hit`

### 3.3 GPIO 16bit (`0x4000_6000`)
* `[7:0]` 外部ヘッダ 8 ピン、`[13:8]` オンボード LED 6 個、`[15:14]` オンボードボタン 2 個
* `0x000 DATA_IN` / `0x004 DATA_OUT` / `0x008 OUT_SET` / `0x00C OUT_CLR` / `0x010 OUT_TGL`
* `0x014 DIR_OE` / `0x018 OE_SET` / `0x01C OE_CLR`
* `0x020 TRIT_OUT` (W): 外部 8 ピンを 2bit×8 の平衡三進トリットで一括駆動（`2'b01`→High出力, `2'b10`→Low出力, `2'b00`→Hi-Z入力, `2'b11`→変更なし）
* `0x024 IRQ_RISE_EN` / `0x028 IRQ_FALL_EN` / `0x02C IRQ_STAT` (R/W1C)

### 3.4 UART0 / UART1 (`0x4000_4000` / `0x4000_5000`)
* `0x000 DATA`（W: 送信 FIFO、R: 受信 FIFO。空のときは `0xFFFF_FFFF`）/ `0x008 CTRL` / `0x00C BAUD_DIV`
* `0x004 STAT` (R): `[0]` tx_full、`[1]` tx_empty、`[2]` rx_empty、`[3]` rx_full、`[15:8]` tx_cnt、`[23:16]` rx_cnt（件数は 255 で頭打ち）

---

**署名**

1. 南極 獅子
2. Gemini Neon
3. Claude Opus
4. TJS project

**日付**: 2026年12月22日
