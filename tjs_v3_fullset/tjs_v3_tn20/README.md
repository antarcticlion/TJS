# TJS V3-ISA Tang Nano 20K（GW2AR-LV18QN88C8/I7）フル SoC パッケージ（Phase 1–4 完了）

純 3 進 12 トリット RISC＋全 27 スロット・ホットエイリアス（V3-ISA v3.0）の **全 81 命令対応・C99 VM 厳密一致・BSRAM-Clean・5 スレーブ Wishbone B4 SoC（SysCtrl / Timer / GPIO / UART / SPI）＋ハードウェア UART `.tj3` ブートローダ＋Gowin EDA プロジェクト（`.gprj`）** 一式です。

## ローカル検証・合成・実機実行手順（WSL2 / Ubuntu + OSS CAD Suite / Gowin EDA）

```bash
# 1. Python 静的監査・BSRAM/ram_wait 監査・81 命令整合・2,000 件シャドウ検証
python3 scripts/lint_and_audit.py

# 2. C99 リファレンス VM (tjs_v3/) vs iverilog RTL の全 67 バイナリ＋SoC デモ 2 本自動差分検証
python3 scripts/verify_iverilog_diff.py --sw-dir ../tjs_v3

# 3. 単体 iverilog 実行（ALU・UART ローダ・任意 .tj3 の Wishbone SoC 実行）
bash scripts/run_iverilog.sh /path/to/prog.tj3

# 4. Yosys (synth_gowin) + nextpnr-himbaechel + gowin_pack でビットストリーム生成
bash scripts/synth_yosys_tn20.sh /path/to/prog.tj3
# または Gowin EDA で tjs_v3_tn20.gprj をそのまま開いて合成

# 5. Tang Nano 20K へビットストリーム書込後、任意の .tj3 を UART で動的アップロード＆実行
python3 tools/tn20_send_tj3.py /dev/ttyUSB1 /path/to/prog.tj3 --monitor
```
