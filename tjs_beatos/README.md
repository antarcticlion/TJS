# TJSBEATOS v0.2 — Real-Time OS for 3t TJS (Tang Nano 20K)

`M33BEATOS` のアーキテクチャを **Tang Nano 20K 3t TJS Wishbone SoC（1コア、DMA-L 8ch）** へネイティブ移植したリアルタイム OS カーネルです。

## 主な実装機能

- **O(1) 27 優先度トレナリ・スケジューラ**：優先度 `0..26` を 27 トリット整数 `ready_trit_map`（$\sum 3^p$）で保持し、TJS 原生命令 **`TRIT.LEN(ready_trit_map) - 1`** の O(1) 単一操作で最高優先度を抽出。
- **推移的優先度継承（Priority Inheritance）ミューテックス**：`L → M → H` の多段ロック連鎖を辿って所有者を自動ブーストし、解放時に保持中ミューテックス群から元優先度へ厳密復帰。
- **プリエンプション閾値（Preemption Threshold）**：タスクごとに `preempt_thresh`（`base_prio..26`）を設定可能。閾値以下の不要なプリエンプションを抑止し、閾値引き下げ時に即時再スケジュール。
- **複数コアへの対応**：カーネルは複数コアで動く作りを残す。TN20K 向けは1コア（`TJS_OS_NUM_CORES` = 1）、ホスト上の試験は2コアの模擬環境で行う。`tjs_wb_smp_ipc` の 16ch 原子的 HW スピンロックをタスク間の排他制御に使う。コア間のドアベル IPI と 64bit UGR 記述子メールボックスは2コア以上のときだけ組み込み、TN20K 向けには含まない。
- **3 値 TLA セマフォ**：`-1`（異常・全待機者へ強制中断ブロードキャスト）／`0`（保留・待機）／`+1`（通知済）を第一級状態としてサポート。
- **DMA-L 8ch タスクローカル V-Heap GC 退避**：`tjs_os_gc_evacuate_ugr()` が `BCT_TERM_EN` で `TAG_END` 終端コピーを実行し、`TAG_ERR` 検知時は安全中断。

## ビルド＆テスト（Linux / WSL2）

```sh
make test check_tn20k
```

- **22 ピン MCULINK クライアント（`tjs_beatos_mculink.c`）**：優先度継承ミューテックスで保護された RP2350B 周辺 I/O クライアント（`PING`・コンソール書込・512B ブロック読書き・RTC 取得、CRC-16/CCITT 検証付）。
