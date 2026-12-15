# ELIZA core: C11 plus POSIX string functions. No graphics or speech dependencies.
CC ?= cc
CFLAGS ?= -O2 -g
CPPFLAGS += -Isrc -Itests -D_POSIX_C_SOURCE=200809L
CSTD := -std=c11
WARN := -Wall -Wextra
BUILD := build

ifeq ($(ASAN),1)
BUILD := build/asan
CFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer
LDFLAGS += -fsanitize=address,undefined
endif

CORE := src/eliza.c src/utils.c src/slip.c
HEADERS := $(wildcard src/*.h)
TESTS := test_eliza test_matching test_lexer test_slip test_utils
BINS := $(addprefix $(BUILD)/,$(TESTS))

.PHONY: all eliza test clean
all: $(BUILD)/eliza
eliza: $(BUILD)/eliza

$(BUILD):
	@mkdir -p $@

$(BUILD)/eliza: src/main.c $(CORE) $(HEADERS) Makefile | $(BUILD)
	$(CC) $(CPPFLAGS) $(CSTD) $(WARN) $(CFLAGS) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/test_eliza: tests/test_eliza.c $(CORE) $(HEADERS) tests/test.h Makefile | $(BUILD)
	$(CC) $(CPPFLAGS) $(CSTD) $(WARN) $(CFLAGS) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/test_matching: tests/test_matching.c $(CORE) $(HEADERS) tests/test.h Makefile | $(BUILD)
	$(CC) $(CPPFLAGS) $(CSTD) $(WARN) $(CFLAGS) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $@

# lexer.h defines functions; include it in only one translation unit per binary.
$(BUILD)/test_lexer: tests/test_lexer.c src/utils.c $(HEADERS) tests/test.h Makefile | $(BUILD)
	$(CC) $(CPPFLAGS) $(CSTD) $(WARN) $(CFLAGS) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/test_slip: tests/test_slip.c src/slip.c $(HEADERS) tests/test.h Makefile | $(BUILD)
	$(CC) $(CPPFLAGS) $(CSTD) $(WARN) $(CFLAGS) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/test_utils: tests/test_utils.c src/utils.c $(HEADERS) tests/test.h Makefile | $(BUILD)
	$(CC) $(CPPFLAGS) $(CSTD) $(WARN) $(CFLAGS) $(filter %.c,$^) $(LDFLAGS) $(LDLIBS) -o $@

# Run from the repository root; scripts and fixtures use relative paths.
test: $(BINS)
	@set -e; for t in $(BINS); do echo "Running $$t"; ./$$t; done

clean:
	rm -rf build
