CC ?= gcc
CFLAGS ?= -Wall -Wextra -O1 -g

all: test_sector

test_sector: test_sector.c ../../kernel_module/src/tdisk_sector.h
	$(CC) $(CFLAGS) -o $@ test_sector.c

test: test_sector
	./test_sector

clean:
	rm -f test_sector

.PHONY: all test clean
