/**
  * Userspace unit tests for the pure helpers in kernel_module/src/tdisk_sector.h
  * Build and run with: make -C tests/unit test
 **/
#include <stdio.h>
#include <stdint.h>
#include <string.h>

typedef uint16_t u16;
#include "../../kernel_module/src/tdisk_sector.h"

static int failed = 0;
static int passed = 0;

#define CHECK(cond, msg) do { \
	if(cond) { passed++; } \
	else { failed++; printf("  FAIL (line %d): %s\n", __LINE__, msg); } \
} while(0)

/* ---- access count bit layout ---- */

static void test_access_count(void)
{
	u16 s = 0;

	CHECK(!SECTOR_USED(s), "a zero sector is unused");
	CHECK(ACCESS_COUNT(s) == 0, "a zero sector has access count 0");

	INC_ACCESS_COUNT(s);
	CHECK(SECTOR_USED(s), "incrementing marks the sector as used");
	CHECK(ACCESS_COUNT(s) == 1, "first increment gives count 1");

	INC_ACCESS_COUNT(s);
	INC_ACCESS_COUNT(s);
	CHECK(ACCESS_COUNT(s) == 3, "count increments by one");
	CHECK(SECTOR_USED(s), "sector stays used");

	/* regression: clearing the access count must NOT mark the sector unused.
	 * An unused sector gets remapped (index only, no data copy) by the initial
	 * optimization which destroys the data of an already written sector. */
	RESET_ACCESS_COUNT(s);
	CHECK(ACCESS_COUNT(s) == 0, "reset clears the count");
	CHECK(SECTOR_USED(s), "reset keeps the used flag");

	SET_ACCESS_COUNT(s, 40);
	CHECK(ACCESS_COUNT(s) == 40, "set access count");
	CHECK(SECTOR_USED(s), "set access count keeps the used flag");

	SET_UNUSED_SECTOR(s);
	CHECK(!SECTOR_USED(s), "set unused clears the used flag");
	CHECK(ACCESS_COUNT(s) == 40, "set unused keeps the count");

	s = 0;
	SET_ACCESS_COUNT(s, 7);
	CHECK(!SECTOR_USED(s) && ACCESS_COUNT(s) == 7, "set access count on unused sector keeps it unused");

	/* the maximum count must fit into the 15 available bits */
	s = 0;
	SET_ACCESS_COUNT(s, 0x7FFF);
	CHECK(s == 0xFFFE, "max access count uses 15 bits");
}

/* ---- header / index size calculation ---- */

#define IDX 11 /* sizeof(struct sector_index): u64 + u16 + u8, packed */

static void test_header_blocks(void)
{
	/* nothing to store besides the header: one block */
	CHECK(td_header_blocks(128, 0, IDX, 16384) == 1, "header only needs one block");

	/* exactly fills a block */
	CHECK(td_header_blocks(0, 16384 / IDX, IDX, 16384) == 1, "indices which fit exactly need one block");
	CHECK(td_header_blocks(0, 16384 / IDX + 1, IDX, 16384) == 2, "one index more needs a second block");

	/* exact multiple of the blocksize (no rounding up) */
	CHECK(td_header_blocks(0, 4096, 4, 16384) == 1, "exact fit with index size 4");
	CHECK(td_header_blocks(0, 4097, 4, 16384) == 2, "one over an exact fit");

	/* large disk: 1 TiB with 16 KiB blocks = 2^26 sectors, > 32 bit byte count */
	{
		uint64_t sectors = 1ULL << 26;
		uint64_t blocks = td_header_blocks(128, sectors, IDX, 16384);
		CHECK(blocks == (128 + sectors * IDX + 16383) / 16384, "large disk does not overflow");
		CHECK(td_max_sectors_for_header(blocks, 128, IDX, 16384) >= sectors, "header of a large disk can hold all sectors");
	}
}

static void test_max_sectors(void)
{
	/* the number of sectors that fit into n header blocks must really fit */
	uint64_t offset = 128, bs = 16384, n;
	for(n = 1; n < 200; n++)
	{
		uint64_t max = td_max_sectors_for_header(n, offset, IDX, bs);
		CHECK(td_header_blocks(offset, max, IDX, bs) <= n, "max sectors fit into the header");
		CHECK(td_header_blocks(offset, max + 1, IDX, bs) >= n, "one more sector would not be smaller");
	}
	/* round trip: growing the sector count never shrinks the header */
	{
		uint64_t s, prev = 0;
		int monotonic = 1;
		for(s = 0; s < 100000; s += 7)
		{
			uint64_t b = td_header_blocks(offset, s, IDX, bs);
			if(b < prev)monotonic = 0;
			prev = b;
		}
		CHECK(monotonic, "header size is monotonic in the sector count");
	}
}

int main(void)
{
	test_access_count();
	test_header_blocks();
	test_max_sectors();
	printf("unit tests: %d passed, %d failed\n", passed, failed);
	return failed ? 1 : 0;
}
