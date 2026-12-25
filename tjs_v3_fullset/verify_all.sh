#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT"

echo "================================================================================"
echo "  [1/4] TJS V3-ISA Software Toolchain + sgtcc3 + 81-Insn + ctestsuite (7 stages)"
echo "================================================================================"
bash ./tjs_v3/verify_v3.sh

echo ""
echo "================================================================================"
echo "  [2/4] Tang Nano 20K RTL Static Lint, BSRAM/ram_wait Audit, .gprj & ALU Shadow"
echo "================================================================================"
python3 ./tjs_v3_tn20/scripts/lint_and_audit.py
python3 - <<'PYEOF'
import os, xml.etree.ElementTree as ET
pkg = "tjs_v3_tn20"
tree = ET.parse(os.path.join(pkg, "tjs_v3_tn20.gprj"))
files = [el.attrib["path"] for el in tree.findall(".//FileList/File")]
for rel in files:
    assert os.path.exists(os.path.join(pkg, rel)), f"Missing .gprj file: {rel}"
print(f"[PASS] tjs_v3_tn20.gprj XML & file audit: {len(files)}/{len(files)} files verified")
PYEOF

echo ""
echo "================================================================================"
echo "  [3/4] Build SoC C99 Demos + Generate \$readmemh HEX & UART Loader Frames"
echo "================================================================================"
mkdir -p tjs_v3_tn20/build_soc
./tjs_v3/build/sgtcc3 -I tjs_v3/include -I tjs_v3_tn20/include \
    tjs_v3_tn20/samples_soc/01_wb_timer_irq.c -o tjs_v3_tn20/build_soc/01_wb_timer_irq.tj3a
./tjs_v3/build/tjsv3as --alias=preset \
    tjs_v3_tn20/build_soc/01_wb_timer_irq.tj3a -o tjs_v3_tn20/build_soc/01_wb_timer_irq.tj3
python3 tjs_v3_tn20/tools/tj3_to_mem.py tjs_v3_tn20/build_soc/01_wb_timer_irq.tj3 \
    --code-out tjs_v3_tn20/build_soc/01_code.hex --data-out tjs_v3_tn20/build_soc/01_data.hex
python3 tjs_v3_tn20/tools/tn20_send_tj3.py --dump-frame \
    tjs_v3_tn20/build_soc/01_wb_timer_irq.tj3 -o tjs_v3_tn20/build_soc/01_wb_timer_irq.uart

./tjs_v3/build/sgtcc3 -I tjs_v3/include -I tjs_v3_tn20/include \
    tjs_v3_tn20/samples_soc/02_multitask_8bank.c -o tjs_v3_tn20/build_soc/02_multitask_8bank.tj3a
./tjs_v3/build/tjsv3as --alias=none \
    tjs_v3_tn20/build_soc/02_multitask_8bank.tj3a -o tjs_v3_tn20/build_soc/02_multitask_8bank.tj3
python3 tjs_v3_tn20/tools/tj3_to_mem.py tjs_v3_tn20/build_soc/02_multitask_8bank.tj3 \
    --code-out tjs_v3_tn20/build_soc/02_code.hex --data-out tjs_v3_tn20/build_soc/02_data.hex
python3 tjs_v3_tn20/tools/tn20_send_tj3.py --dump-frame \
    tjs_v3_tn20/build_soc/02_multitask_8bank.tj3 -o tjs_v3_tn20/build_soc/02_multitask_8bank.uart

echo ""
echo "================================================================================"
echo "  [4/4] Optional Icarus Verilog Differential Simulation (67 Core + 2 SoC Demos)"
echo "================================================================================"
if command -v iverilog >/dev/null 2>&1 && command -v vvp >/dev/null 2>&1; then
    (cd tjs_v3_tn20 && python3 scripts/verify_iverilog_diff.py --sw-dir ../tjs_v3)
else
    echo "  [SKIP] iverilog/vvp not installed in this environment; run on WSL2/Ubuntu with iverilog."
fi

echo ""
echo "=== ALL TJS V3-ISA FULLSET VERIFICATIONS PASSED ==="
