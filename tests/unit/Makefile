CC ?= gcc
CFLAGS ?= -Wall -Wextra -O2 -g
SRC = ../../kernel_module/src
TESTS = test_sector test_optimizer

all: $(TESTS)

test_%: test_%.c unit.h $(SRC)/tdisk_sector.h $(SRC)/tdisk_optimizer.h
	$(CC) $(CFLAGS) -o $@ $<

test: $(TESTS)
	@rc=0; for t in $(TESTS); do ./$$t || rc=1; done; exit $$rc

clean:
	rm -f $(TESTS)

.PHONY: all test clean
