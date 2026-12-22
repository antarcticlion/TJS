# TJS RP2350B 22-Pin MCULINK PIO Driver & I/O Bridge (v0.2)

**Tang Nano 20K (`tjs_wb_mculink.v` v0.5)** と **RP2350B（GPIO 16..37 上位バンク利用）** を 22 ピン 8bit＋8bit 全二重 4 相ハンドシェイクで直結する PIO ドライバ＆周辺 I/O ブリッジです。

## 特徴
- **4 相セルフタイミング全二重（`mculink_8b.pio`）**：各方向 5 PIO 命令のみ。54 MHz Tang Nano 20K ⇔ 150〜302.4 MHz RP2350B 間でクロック比に一切依存せず、メタスタビリティ／取りこぼしゼロで **片方向 ~9 MB/s（双方向計 ~18 MB/s）** を実現。
- **RP2350B `pio_set_gpio_base(pio, 16)` 活用**：GPIO 16〜37 の 22 本を 1 つの PIO ブロック（2 SM）に集約し、下位 GPIO 0〜15 を RP2350B 側の VGA/DVI・USB・SD・オーディオ用に無傷で温存。
- **L2 フレーム＋CRC-16/CCITT 周辺 I/O ブリッジ**：`PING`・コンソール（`CON_WRITE`/`READ`）・512B ブロックストレージ（`BLK_INFO`/`READ`/`WRITE`）・`RTC_GET`・`GPIO_EX`・`.tjs` アップロードを共通化。

## Tang Nano 20K ⇔ RP2350B 22 ピン結線表

| 方向 | 信号名 | Tang Nano 20K Pin (`.cst`) | RP2350B GPIO | 機能 |
| :---: | :--- | :---: | :---: | :--- |
| RP2350B → FPGA | `RX_D[0..7]` | 51, 52, 53, 54, 55, 56, 71, 72 | **GPIO 16..23** | 送信データ 8bit（PIO `mculink_tx` OUT） |
| RP2350B → FPGA | `RX_STB` | 76 | **GPIO 24** | 4 相 REQ（PIO `mculink_tx` SIDESET） |
| FPGA → RP2350B | `RX_RDY` | 77 | **GPIO 25** | 4 相 RDY/nACK（PIO `mculink_tx` IN） |
| RP2350B → FPGA | `RX_FRAME` | 80 | **GPIO 26** | フレーム／IRQ 通知（SW GPIO） |
| FPGA → RP2350B | `TX_D[0..7]` | 25, 26, 27, 28, 29, 30, 31, 41 | **GPIO 27..34** | 受信データ 8bit（PIO `mculink_rx` IN[0..7]） |
| FPGA → RP2350B | `TX_STB` | 42 | **GPIO 35** | 4 相 REQ（PIO `mculink_rx` IN[8] = base+8） |
| RP2350B → FPGA | `TX_RDY` | 48 | **GPIO 36** | 4 相 ACK（PIO `mculink_rx` SIDESET） |
| FPGA → RP2350B | `TX_FRAME` | 49 | **GPIO 37** | フレーム／IRQ 通知（SW GPIO） |

※ 基板間接続は **JST XH 12 ピン × 2 本**（各 11 信号＋GND、または Opposite リボンケーブル＋複数 GND）構成が配線長・クロストーク面で推奨です。

## ホスト C99 自己テスト（Linux / WSL2）

```sh
gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -Iinclude \
    src/tjs_mculink_proto.c src/rp2350_mculink_drv.c tests/test_mculink_bridge.c -o test_mculink
./test_mculink
```

## スタンドアロン RP2350B ブリッジファームウェア（`tjs_rp2350_bridge.uf2`）

`src/main_rp2350_bridge.c` を追加しました。USB-CDC コンソール、64 KB（128×512B、セクタ 0 へ `TJSF` マジック初期書込済）RAMDisk、RTC、補助 GPIO エクスパンダを 22 ピン PIO MCULINK 経由で Tang Nano 20K へ提供します（150 MHz / 302.4 MHz クロック自動分周対応）。
