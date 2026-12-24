# TJS Tang Nano 20K Wishbone SoC（1コア、v0.9）

**Sipeed Tang Nano 20K (`GW2AR-LV18QN88C8/I7`)** 向けの **3t TJS SoC（1コア。実機ブート対応：4 KB BootROM・54 MHz 同期 32bit SDRAM コントローラ・27→54 MHz rPLL・DMA-L 8ch・22ピン MCULINK・UART0/1・SWD・16bit GPIO・8MB QSPI）** の完全 Verilog-2001 実装パッケージです。

## 回路規模の見積もり（GW2AR-18）

**部品ごとの見積もりの合計は、GW2AR-18 の上限の約72％です（`見積もり`）。** スタックを含むメモリも、BSRAM 46個のうち30個に収まります。ただし、Gowin EDA での合成と配置配線はまだ行っていません【未測定】。実際に載るか、54 MHz で動くかは確かめていません。

| 部品 | LUT＋ALU | FF | メモリなど |
| :--- | ---: | ---: | :--- |
| コア全体（制御部、多倍長演算器、スタック） | 9,025 | 1,817 | 乗算器 4個（18×18）と1個（9×9）、SSRAM 80個、BSRAM 5個 |
| DMA-L 8ch | 1,691 | 408 | BSRAM 1個 |
| MCULINK（2 KB FIFO×2） | 380 | 200 | BSRAM 2個 |
| UART0（1 KB FIFO×2） | 392 | 229 | BSRAM 2個 |
| 割り込みコントローラ | 619 | 155 | SSRAM 6個 |
| SWD ブリッジ | 469 | 298 | |
| IPC | 681 | 214 | |
| バス調停 | 428 | 3 | |
| QSPI | 405 | 146 | |
| UART1（64 B FIFO×2） | 335 | 165 | SSRAM 16個 |
| GPIO | 304 | 145 | |
| SDRAM コントローラ | 148 | 168 | |
| BootROM | 12 | 1 | BSRAM 2個 |
| 高速 SRAM | 10 | 1 | BSRAM 16個 |
| マイクロコード ROM | 0 | 0 | BSRAM 2個 |
| **合計** | **14,899** | **3,950** | BSRAM 30個 |
| GW2AR-18 の上限 | 20,736 | 15,552 | BSRAM 46個 |

- 元の数値と条件は `docs/size_1core_yosys.txt` にあります。
- 以前は、コアを制御部と多倍長演算器に分け、制御部だけを面積優先の LUT4 割り当て（`abc -lut 4`）で測っていました。同じ方法で測ると、いまの制御部は 7,751、多倍長演算器は 2,565、全体の合計は 16,190 です。以前の値と比べるときは、こちらを使います。
- 2026-12-23 に、多倍長演算器の160 bit 加算器を1本にして使い回す形に変えました（10,807 → 2,565）。割り算は1クロックに1 bit のままです。足し算は1→3クロック、BCT を1バイト読む計算は1→約6クロックになりました。割り算と BCT の書き出しは数クロック短くなりました。
- 同じ日に、3種類のスタックを1つの BSRAM にまとめ、57か所あった書き込みを1つの口に集めました。トラップの処理、PC と SP の計算、作業レジスタへの書き込みも、それぞれ1か所にまとめました（制御部 14,042 → 8,233。以前の値にスタックは入っていません）。`CALL` と `RET` は1クロック長くかかります。
- 割り込みコントローラは、32本を8本ずつ調べる形に変えました（1,319 → 619）。割り込みの受付は最大8クロック遅れます。
- 適合試験の1,775プログラムを変更前後のコアで動かした結果はすべて同じで、合計は 1,314,373 → 1,313,936 クロックでした（`シミュレーション`）。プログラムごとの比は 0.42〜1.68倍です。
- 2026-12-24 に、BCT を二進に変える回路（コア内）の計算の幅を必要な桁だけにし、SWD の受け渡しをシフトレジスタに変え、DMA-L のアドレス計算を1つにまとめました。コア全体は 9,726 → 9,025、SWD は 822 → 469、DMA-L は 1,771 → 1,691、合計は 16,033 → 14,899 です。変更前後で、SWD は全クロックの信号が、DMA-L は560ジョブの転送結果が一致しました（`シミュレーション`）。
- 2026-12-23 に、二進の小さな整数を BCT に変える回路を `tjs_int_bct.v` の1個にまとめました。以前は変換する命令ごとに割り算回路があり、制御部は 80,399、合計は 109,040 でした。`BCT.FROM.W32`・`TRIT.LEN`・`BYTE.LEN`・`GET.LIM`・`DEPTH` は、変換のために約15クロック長くかかります。
- 2026-12-23 にメールボックスとドアベルを撤去し、DMA-L を16chから8chに減らしました。IPC は 3,114 から 681、DMA-L は 13,687 から 7,265 になりました。
- 以前の表の合計 23,377 には、コアの制御部と DMA-L が入っておらず、UART0 も 64 B の FIFO として数えていました。
- 2026-12-23 に、UART と MCULINK の FIFO を共通の `tjs_fifo.v` に、コアの作業レジスタ `ureg`（160 bit×16本）を「書き込み1つ・読み出し2つ」のメモリに置き換えました。それ以前は、MCULINK が 4,391、UART0 が 1,716、制御部が 19,841 でした。割り算・UNPACK・PACK のマイクロ命令は、1〜3クロック長くかかります。
- 2026-12-23 に、DMA-L のチャネル表と、コアの出力バッファ `ugr_buf` を BSRAM に移しました。それ以前は、DMA-L 8ch が 7,265、制御部が 15,438 でした。DMA-L は、チャネルの読み込みに6クロック、保存に4クロックかかります。以前は各1クロックでした。コアの結果の書き出しは1クロック長くかかります。
- 上の表は V1 のものです。V2 の手順1（`LOAD.V`／`STORE.V`、V-Heap の移動、`DIVMOD`・`SGN` の修正）の後のコアは 9,048（+23）で、ほかの部品が同じなら合計は 14,922（LUT の上限の約72%）です（`見積もり`）。
- SSRAM は LUT と同じ場所（CFU）を使いますが、LUT の列には数えていません。
- 部品をつなぐ回路、クロック生成、Gowin EDA での合成、最大動作周波数、実機での動作は【未測定】です。

## ディレクトリ構成

- `docs/TJS_TN20K_Register_Map.md`：Wishbone B4 アドレスマップ・IRQ/DREQ 表・全レジスタ定義
- `fw/tjs_tn20k_regs.h`：`TJSBEATOS` 向け C99 MMIO ドライバヘッダ（厳密オフセット検証済）
- `bootrom/`：
  - `build_bootrom.py`：TJS 4 KB BootROM アセンブラ＆両経路自己検証シミュレータ
  - `bootrom.hex` / `bootrom.lst`：**718 バイト BootROM**（QSPI `0x3010_0000` `"TJS0"` 自動検出→ISA v0.7 の版検査（合わなければ `VER?` を表示して UART ローダへ）→DMA-L Ch0→SDRAM ロード、および S2 押下／Flash 空時の UART0 `'TJ'` バイナリローダ）
- `tools/tjs_uart_boot.py`：ホスト PC から BL616 USB-UART 経由で `.tjs`／生バイナリを転送・実行するアップローダ
- `rtl/core/`：3t 演算器（5 モジュール。`tjs_trit_shifter.v` は v0.8 からコアでは使わず、シフトはコア内のストリームエンジンが処理）＋ `tjs_bignum_160.v`＋ `tjs_int_bct.v`（二進の小さな整数→BCT、1クロック1トリット）＋ `tjs_ucode_rom_dp.v`（606 語・共有 True Dual-Port 2 BSRAM）＋ `tjs_core_3t_wb.v`（v0.9：ISA v0.7 の `LOAD.V`／`STORE.V`（値を8バイト境界の2語で保存）と、`0x2010_0000` から 512 KB の V-Heap＋v0.8：ISA v0.6 の全命令、未定義符号の `TRAP_ILLEGAL`、スタックの不足・超過（1 バンク 31 段）の `TRAP_STACK`、除算の事前約分、自動丸め。回路の増加量は【未測定】＋v0.5：8バンク二重スタックHWコンテキスト切替＋`OP_SYS`＋`CTX.GET/SET`＋`W32.XOR/SHL/SHR`＋v0.4：64bit `TjsDesc`・V-Heap 48t UGR・`JMP.IND`/`CALL.IND`・`LOAD.B`/`STORE.B`・多バイト BCT 分岐・`W32.*`）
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
- `tools/tjs_rtl_run.py`・`tb/tb_tjs_tn20k_prog.v`：`.tjs` を SoC 全体の RTL で動かし、UART0 の出力、クロック数、トラップの番号、V-Heap の使用量を表示します。像は SDRAM に直接置きます（SPI Flash からの転送は `tb_tjs_tn20k_boot.v` が確かめます）。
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
./tn20k_sim --qspi-tjs firmware/tjssh_tn20k/tjssh_tn20k.tjs -i                        # 制限なし（既定）
./tn20k_sim --qspi-tjs firmware/tjssh_tn20k/tjssh_tn20k.tjs -i --speed real --clocks  # 54 MHz の実機と同じ速さ
```

#### エミュレータの時間

- `--speed max`（既定）は PC の速さのまま動かします。`--speed real` は、54,000,000 クロックが1秒になるように待ちを入れます。PC が追いつかないときは、遅れをためずにそこから合わせ直します。`--clocks` は、終了時に命令数、クロック数、実時間、実機に対する倍率を表示します。次の行には、起動時の読み込みを除いたプログラムだけの命令数、クロック数、V-Heap の使用量を表示します。
- どちらの速さでも、プログラムから見える時間（`MTIME`、Beat、UART）は同じ 54 MHz のクロックで進みます。ただし、`-i` で `--speed max` のときは、キー入力を待つ間クロックが止まります。
- 1命令のクロック数は RTL に合わせています。命令の取り込み、マイクロコード、V-Heap の読み書き、接続先ごとのバスの待ち（SRAM と周辺回路 3、SDRAM 7、QSPI 132）、DMA-L とのバスの取り合いを数えます。
- マイクロコードの表 `../tjs_sgx/src/tjs_ucode_rom.h`（ホスト VM と共用）は `tools/tjs_ucode_table.py` が RTL から作ります。RTL のマイクロコードを変えたら作り直してください（`verify_all.sh` が一致を確かめます）。
- 命令ごとのクロック数は、設計仕様書 第4部3節の表にあります。`tools/tjs_insn_clocks.py` が `tb/tb_insn_clocks.v` を使って V1 と V2 の RTL を測り、表を書き込みます。`--check` は、表と今の RTL が一致するかを確かめます。
- 1成分の上限（33バイト、二進の160 bit）、`SYS_VER`、V-Heap の位置と大きさ（`0x2010_0000` から 512 KB）も RTL と同じです。
- UART0 は1文字に10ビット分の時間がかかり、送信 FIFO（1,024バイト）が満杯のときに書いた文字は失われます。
- RTL との差（`シミュレーション`、2026-12-24、V1 の RTL で測定）：
  - 適合試験の1,775プログラムのうち1,737本で、合計クロックが一致。残る38本は、BCT でない値や V-Heap の不足などを検出してトラップする経路です。
  - `TJSBEATOS` の起動から停止まで：RTL 813,240、エミュレータ 812,666（−0.07%）。MCULINK の相手が返すデータは、RTL の試験台と同じ16バイトにそろえて比べました。
- 時間に入れていないもの：SDRAM のリフレッシュと電源投入後の約200 µs の初期化、MCULINK の転送時間。DMA-L の Scatter-Gather、折り返し（リング）、割り込みは動作自体を模擬していません。RP2350B 側の応答時間は【未測定】です。
