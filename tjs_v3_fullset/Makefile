# TJS V3-ISA Fullset Top-Level Makefile
.PHONY: all sw verify verify-iverilog soc-demos synth clean

all: sw soc-demos

sw:
	$(MAKE) -C tjs_v3 all

verify:
	bash ./verify_all.sh

verify-iverilog: sw
	cd tjs_v3_tn20 && python3 scripts/verify_iverilog_diff.py --sw-dir ../tjs_v3

soc-demos: sw
	mkdir -p tjs_v3_tn20/build_soc
	./tjs_v3/build/sgtcc3 -I tjs_v3/include -I tjs_v3_tn20/include \
		tjs_v3_tn20/samples_soc/01_wb_timer_irq.c -o tjs_v3_tn20/build_soc/01_wb_timer_irq.tj3a
	./tjs_v3/build/tjsv3as --alias=preset \
		tjs_v3_tn20/build_soc/01_wb_timer_irq.tj3a -o tjs_v3_tn20/build_soc/01_wb_timer_irq.tj3
	./tjs_v3/build/sgtcc3 -I tjs_v3/include -I tjs_v3_tn20/include \
		tjs_v3_tn20/samples_soc/02_multitask_8bank.c -o tjs_v3_tn20/build_soc/02_multitask_8bank.tj3a
	./tjs_v3/build/tjsv3as --alias=none \
		tjs_v3_tn20/build_soc/02_multitask_8bank.tj3a -o tjs_v3_tn20/build_soc/02_multitask_8bank.tj3

synth: soc-demos
	cd tjs_v3_tn20 && bash scripts/synth_yosys_tn20.sh build_soc/01_wb_timer_irq.tj3

clean:
	$(MAKE) -C tjs_v3 clean
	rm -rf tjs_v3_tn20/build_soc tjs_v3_tn20/build_sim tjs_v3_tn20/build_yosys tjs_v3_tn20/build_diff
