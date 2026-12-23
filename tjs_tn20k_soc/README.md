# TJS Tang Nano 20K Wishbone SoC（1コア、v0.9）

**Sipeed Tang Nano 20K (`GW2AR-LV18QN88C8/I7`)** 向けの **3t TJS SoC（1コア。実機ブート対応：4 KB BootROM・54 MHz 同期 32bit SDRAM コントローラ・27→54 MHz rPLL・DMA-L 8ch・22ピン MCULINK・UART0/1・SWD・16bit GPIO・8MB QSPI）** の完全 Verilog-2001 実装パッケージです。

## 回路規模の見積もり（GW2AR-18）

**1コアでも、現在の RTL は GW2AR-18 に収まらない見込みです。** 理由は2つあります。

1. **LUT が足りない（`見積もり`）。** yosys で部品ごとに合成した合計は、上限の約1.5倍です。約4割をコアの制御部が、約3割を多倍長演算器が占めます。
2. **スタックのメモリが足りない（`計算`）。** `dstack`・`rstack`・`lmem` は各 256×64bit で、合計 49,152 bit です。クロックを待たない読み出しをしているため、現在の書き方では BSRAM に置けません。SSRAM の容量（約 41,500 bit）にも収まりません。

| 部品 | LUT＋ALU | FF | メモリなど |
| :--- | ---: | ---: | :--- |
| コアの制御部（スタックと演算器を除く） | 14,042 | 2,089 | 乗算器 7個（18×18）と4個（9×9）、SSRAM 80個、BSRAM 1個 |
| 多倍長演算器 `tjs_bignum_160`（コア内、1個） | 10,807 | 1,492 | 乗算器 1個 |
| DMA-L 8ch | 1,771 | 407 | BSRAM 1個 |
| MCULINK（2 KB FIFO×2） | 380 | 200 | BSRAM 2個 |
| UART0（1 KB FIFO×2） | 392 | 229 | BSRAM 2個 |
| 割り込みコントローラ | 1,319 | 228 | |
| SWD ブリッジ | 822 | 298 | |
| IPC | 681 | 214 | |
| バス調停 | 428 | 3 | |
| QSPI | 405 | 146 | |
| UART1（64 B FIFO×2） | 335 | 165 | SSRAM 16個 |
| GPIO | 304 | 145 | |
| SDRAM コントローラ | 148 | 168 | |
| BootROM | 12 | 1 | BSRAM 2個 |
| 高速 SRAM | 10 | 1 | BSRAM 16個 |
| マイクロコード ROM | 0 | 0 | BSRAM 2個 |
| **合計** | **31,856** | **5,786** | |
| GW2AR-18 の上限 | 20,736 | 15,552 | BSRAM 46個 |

- 元の数値と条件は `docs/size_1core_yosys.txt` にあります。
- コアの制御部だけは、スタックを切り離した複製を、面積優先の LUT4 割り当てで測りました。FF には、切り離すために足した約365個を含みます。同じ方法では、演算器は 11,596（表の値より約7％大きい）になります。
- 2026-12-23 に、二進の小さな整数を BCT に変える回路を `tjs_int_bct.v` の1個にまとめました。以前は変換する命令ごとに割り算回路があり、制御部は 80,399、合計は 109,040 でした。`BCT.FROM.W32`・`TRIT.LEN`・`BYTE.LEN`・`GET.LIM`・`DEPTH` は、変換のために約15クロック長くかかります。
- 2026-12-23 にメールボックスとドアベルを撤去し、DMA-L を16chから8chに減らしました。IPC は 3,114 から 681、DMA-L は 13,687 から 7,265 になりました。
- 以前の表の合計 23,377 には、コアの制御部と DMA-L が入っておらず、UART0 も 64 B の FIFO として数えていました。
- 2026-12-23 に、UART と MCULINK の FIFO を共通の `tjs_fifo.v` に、コアの作業レジスタ `ureg`（160 bit×16本）を「書き込み1つ・読み出し2つ」のメモリに置き換えました。それ以前は、MCULINK が 4,391、UART0 が 1,716、制御部が 19,841 でした。割り算・UNPACK・PACK のマイクロ命令は、1〜3クロック長くかかります。
- 2026-12-23 に、DMA-L のチャネル表と、コアの出力バッファ `ugr_buf` を BSRAM に移しました。それ以前は、DMA-L 8ch が 7,265、制御部が 15,438 でした。DMA-L は、チャネルの読み込みに6クロック、保存に4クロックかかります。以前は各1クロックでした。コアの結果の書き出しは1クロック長くかかります。
- BSRAM は合計 26個です。SSRAM は LUT と同じ場所（CFU）を使いますが、LUT の列には数えていません。
- 部品をつなぐ回路、クロック生成、Gowin EDA での合成、最大動作周波数、実機での動作は【未測定】です。

## ディレクトリ構成

- `docs/TJS_TN20K_Register_Map.md`：Wishbone B4 アドレスマップ・IRQ/DREQ 表・全レジスタ定義
- `fw/tjs_tn20k_regs.h`：`TJSBEATOS` 向け C99 MMIO ドライバヘッダ（厳密オフセット検証済）
- `bootrom/`：
  - `build_bootrom.py`：TJS 4 KB BootROM アセンブラ＆両経路自己検証シミュレータ
  - `bootrom.hex` / `bootrom.lst`：**718 バイト BootROM**（QSPI `0x3010_0000` `"TJS0"` 自動検出→ISA v0.6 の版検査（合わなければ `VER?` を表示して UART ローダへ）→DMA-L Ch0→SDRAM ロード、および S2 押下／Flash 空時の UART0 `'TJ'` バイナリローダ）
- `tools/tjs_uart_boot.py`：ホスト PC から BL616 USB-UART 経由で `.tjs`／生バイナリを転送・実行するアップローダ
- `rtl/core/`：3t 演算器（5 モジュール。`tjs_trit_shifter.v` は v0.8 からコアでは使わず、シフトはコア内のストリームエンジンが処理）＋ `tjs_bignum_160.v`＋ `tjs_int_bct.v`（二進の小さな整数→BCT、1クロック1トリット）＋ `tjs_ucode_rom_dp.v`（604 語・共有 True Dual-Port 2 BSRAM）＋ `tjs_core_3t_wb.v`（v0.8：ISA v0.6 の全命令、未定義符号の `TRAP_ILLEGAL`、スタックの不足・超過（1 バンク 31 段）の `TRAP_STACK`、除算の事前約分、自動丸め。回路の増加量は【未測定】＋v0.5：8バンク二重スタックHWコンテキスト切替＋`OP_SYS`＋`CTX.GET/SET`＋`W32.XOR/SHL/SHR`＋v0.4：64bit `TjsDesc`・V-Heap 48t UGR・`JMP.IND`/`CALL.IND`・`LOAD.B`/`STORE.B`・多バイト BCT 分岐・`W32.*`）
- `rtl/soc/`：
  - `tjs_tn20k_board_top.v`（**Gowin EDA 実機合成トップ**：rPLL・IOBUF・GW2AR-18 内蔵 SDRAM マジックポート接続）
  - `tjs_tn20k_clk_rst.v`（27→54 MHz `rPLL`［VCO=864 MHz］＋180°位相 `O_sdram_clk`＋リセット同期）
  - `tjs_wb_sdram_32b.v`（**オープンソース合成可能 64Mbit 32bit 内蔵 SDRAM Wishbone B4 コントローラ**、CL=2・Auto-Precharge・14.4µs リフレッシュ）
  - `tjs_tn20k_soc_top.v`, `tjs_wb_xbar.v`, `tjs_wb_smp_ipc.v`, `tjs_wb_intc.v`, `tjs_wb_dmal_8ch.v`, `tjs_wb_mculink.v`, `tjs_wb_uart.v`, `tjs_wb_gpio.v`, `tjs_wb_qspi.v`, `tjs_wb_swd_bridge.v`, `tjs_wb_sram.v`
- `gowin/`：`tang_nano_20k.cst`（51 ピン 1 対 1 検証済）, `tang_nano_20k.sdc`, `build_tn20k.tcl`（`gw_sh` 一発合成スクリプト）
- `tb/`：`sdram_32b_model.v`（32bit SDRAM チップモデル）, `tb_tjs_tn20k_soc.v`（Test 1〜18、65項目）, `tb_tjs_tn20k_boot.v`（BootROM QSPI→DMA-L→SDRAM→自動起動 End-to-End 検証）

## シミュレーション＆実機ビルド手順

```sh
# 1. SoC 全機能＋実 32bit SDRAM コントローラ＋V-Heap UGR 検証 (Test 1..18)
iverilog -g2001 -Wall -o sim_tn20k rtl/core/*.v rtl/soc/tjs_fifo.v rtl/soc/tjs_wb_*.v rtl/soc/tjs_tn20k_soc_top.v tb/sdram_32b_model.v tb/tb_tjs_tn20k_soc.v
vvp sim_tn20k

# 2. BootROM 自動起動 End-to-End 検証 (QSPI -> DMA-L Ch0 -> SDRAM -> Core)
iverilog -g2001 -Wall -o sim_boot rtl/core/*.v rtl/soc/tjs_fifo.v rtl/soc/tjs_wb_*.v rtl/soc/tjs_tn20k_soc_top.v tb/sdram_32b_model.v tb/tb_tjs_tn20k_boot.v
vvp sim_boot

# 3. Gowin EDA 実機ビットストリーム生成 (MSPI=GPIO 自動有効化)
gw_sh gowin/build_tn20k.tcl

# 4. USB-UART (BL616) 経由で .tjs を Tang Nano 20K へ転送・実行 (S2押下またはFlash空時)
python3 tools/tjs_uart_boot.py --port /dev/ttyUSB1 --file firmware/tjsbeatos_tn20k_demo/boot_demo.tjs
```

- `firmware/tjsbeatos_tn20k_kernel/`：**完全版実機ブート可能 `TJSBEATOS` プリエンプティブ・カーネルイメージ**（`tjsbeatos_tn20k.tjs` / `.bin` / `_flash.hex` / `.lst`：複数タスク・Beat タイマ `IRQ0` プリエンプション・優先度継承・22ピン 4 相 MCULINK CRC-16 `CON_WRITE`/`BLK_READ`・`IRQ5` ソフト割り込み＆共有 SRAM のメッセージ）。
- `tb/tb_tjs_tn20k_os_boot.v`：コールドブート（BootROM → QSPI → DMA-L → 32bit SDRAM → `TJSBEATOS` プリエンプティブ・カーネル＋22ピン 4 相 RP2350B 応答モデル）一括検証テストベンチ。
- `tb/tb_tjs_fifo.v`：`tjs_fifo.v`（64 B と 2 KB）のランダム試験。
- `tb/tb_tjs_int_bct.v`：`tjs_int_bct.v` の全数照合（−265,720〜265,720 の 531,441 個を、割り算で作った期待値と比べる）。`+from=`・`+to=` で範囲を分けられます。

```sh
# 5. 完全版 TJSBEATOS プリエンプティブ・カーネル＋4相MCULINK コールドブート検証
iverilog -g2001 -Wall -o sim_os_boot rtl/core/*.v rtl/soc/tjs_fifo.v rtl/soc/tjs_wb_*.v rtl/soc/tjs_tn20k_soc_top.v tb/sdram_32b_model.v tb/tb_tjs_tn20k_os_boot.v
vvp sim_os_boot

# 6. 実機 Tang Nano 20K へ完全版 TJSBEATOS カーネルを USB-UART 転送起動
python3 tools/tjs_uart_boot.py --port /dev/ttyUSB1 --file firmware/tjsbeatos_tn20k_kernel/tjsbeatos_tn20k.tjs
```

- `tools/tjs_tn20k_swd.cfg`：OpenOCD ADIv5 SWD デバッグ設定（`tn20k_status` / `tn20k_halt` / `tn20k_step` / `tn20k_load_bin`）。
- `tools/tjs_pack_qspi.py`：QSPI NOR Flash（`0x100000` ユーザパーティション／ビットストリーム結合）パッカー＆CRC-32 検証ツール。

- `sim/tn20k_sim.c`：**高速 C99 実機レジスタ準拠 Tang Nano 20K（1コア）＋RP2350B MCULINK エミュレータ**（実 `bootrom.hex` からの QSPI/UART コールドブート・対話実行 `-i` / スクリプト入力 `--rx` 対応）。
- `firmware/tjssh_tn20k/`：**対話型 `TJSBEATOS` ハードウェアモニタ＆シェル**（`tjssh_tn20k.tjs`：`h` ヘルプ / `i` ライブ HW 情報 / `p` RP2350B PING / `b` RP2350B BLK0 読込 / `u` 共有 SRAM とソフト割り込み経由の UGR+TRIT.LEN / `l` LED・3値 GPIO / `q` 協調終了）。

```sh
# 7. 高速 C99 実機エミュレータ (tn20k_sim) のビルド＆対話型シェル (tjssh) 実行
gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -I../tjs_sgx/src -I../tjs_rp2350_mculink/include \
    sim/tn20k_sim.c ../tjs_sgx/src/tjs_bct.c ../tjs_sgx/src/tjs_ugr.c ../tjs_rp2350_mculink/src/tjs_mculink_proto.c -o tn20k_sim
./tn20k_sim --qspi-tjs firmware/tjssh_tn20k/tjssh_tn20k.tjs -i
```
