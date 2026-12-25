# Runs the firmware in simavr. Needs the package libsimavr-dev.
HEX   = ../build/avr-spectrum-display.hex
TESTS = 1 2 3

SIMAVR_INCLUDE = /usr/include/simavr

CFLAGS = -std=gnu11 -O3 -flto -Wall -I$(SIMAVR_INCLUDE)
LIBS   = -l:libsimavr.so.2 -lm

test: $(TESTS:%=run-%)

$(TESTS:%=run-%): run-%: build/test_display
	build/test_display $(HEX) $*

build/test_display: test_display.c sim.c sim.h Makefile
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ $< sim.c $(LIBS)

clean:
	rm -rf build

.PHONY: test clean $(TESTS:%=run-%)
