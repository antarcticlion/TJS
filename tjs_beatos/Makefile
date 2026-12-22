CC      = gcc
CFLAGS  = -std=c99 -O2 -Wall -Wextra -Werror -pedantic -Iinclude

.PHONY: all test check_tn20k clean

all: test_tjs_beatos_smp

test_tjs_beatos_smp: src/tjs_beatos_kernel.c src/tjs_beatos_hal_sim.c src/tjs_mculink_proto.c src/tjs_beatos_mculink.c tests/test_tjs_beatos_smp.c
	$(CC) $(CFLAGS) -DTJS_TARGET_SIM -o $@ $^

test: test_tjs_beatos_smp
	./test_tjs_beatos_smp

check_tn20k:
	$(CC) $(CFLAGS) -DTJS_TARGET_TN20K -c src/tjs_beatos_hal_tn20k.c -o /tmp/tjs_beatos_hal_tn20k.o
	$(CC) $(CFLAGS) -DTJS_TARGET_TN20K -c src/tjs_beatos_kernel.c    -o /tmp/tjs_beatos_kernel.o
	$(CC) $(CFLAGS) -DTJS_TARGET_TN20K -c src/tjs_mculink_proto.c    -o /tmp/tjs_mculink_proto.o
	$(CC) $(CFLAGS) -DTJS_TARGET_TN20K -c src/tjs_beatos_mculink.c   -o /tmp/tjs_beatos_mculink.o

clean:
	rm -f test_tjs_beatos_smp /tmp/tjs_beatos_*.o /tmp/tjs_mculink_proto.o
