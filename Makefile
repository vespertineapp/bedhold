# SPDX-License-Identifier: Apache-2.0
CC ?= cc
AR ?= ar
CFLAGS ?= -O2
CFLAGS += -std=c11 -Wall -Wextra -Wpedantic -ffp-contract=off
CPPFLAGS += -ISources/CBedhold/include
LDLIBS += -lm
CORE = Sources/CBedhold/bedhold.c
HEADER = Sources/CBedhold/include/bedhold.h
BUILD = build
LIB = $(BUILD)/libbedhold.a

.PHONY: all test fuzz sanitize demo plot cpp bench compare clean
all: $(LIB) $(BUILD)/bedhold-wav

$(BUILD):
	mkdir -p $@

$(BUILD)/bedhold.o: $(CORE) $(HEADER) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(LIB): $(BUILD)/bedhold.o
	$(AR) rcs $@ $<

$(BUILD)/bedhold-wav: examples/bedhold-wav.c $(LIB)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(BUILD)/test: tests/test.c $(LIB)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(BUILD)/options: tests/options.c $(LIB)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(BUILD)/fuzz: tests/fuzz.c $(LIB)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(BUILD)/masks: tests/masks.c $(LIB)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(BUILD)/bench: bench/bench.c $(LIB)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $^ $(LDLIBS) -o $@

bench: $(BUILD)/bench
	$(BUILD)/bench

$(BUILD)/recovery: bench/recovery.c $(LIB)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $^ $(LDLIBS) -o $@

compare: $(BUILD)/recovery
	python3 tools/compare.py $< $(ORIGINAL) > $(BUILD)/comparison.md
	cat $(BUILD)/comparison.md

$(BUILD)/playhead: examples/playhead.cpp $(LIB)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++11 -Wall -Wextra -Wpedantic $(LDFLAGS) $^ $(LDLIBS) -o $@

cpp: $(BUILD)/playhead
	$(BUILD)/playhead

demo: $(BUILD)/bedhold-wav
	python3 examples/demo.py $(BUILD)/demo $<

plot: $(BUILD)/bedhold-wav
	python3 -B examples/plot.py $< > $(BUILD)/output.svg

test: $(BUILD)/test $(BUILD)/options $(BUILD)/bedhold-wav
	$(BUILD)/test
	$(BUILD)/options
	python3 tests/wav.py $(BUILD)/bedhold-wav

fuzz: $(BUILD)/fuzz $(BUILD)/masks
	$(BUILD)/fuzz
	$(BUILD)/masks

sanitize:
	$(MAKE) BUILD=build/sanitize CFLAGS="$(CFLAGS) -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all" test fuzz compare

clean:
	rm -rf build
