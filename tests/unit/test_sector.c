/**
  * Userspace unit tests for kernel_module/src/tdisk_sector.h:
  * index entry format, logarithmic access counter, header size calculation.
  * Build and run with: make -C tests/unit test
 **/
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../../kernel_module/src/tdisk_sector.h"
#include "unit.h"

/* ---- index entry ---- */

static void test_entry_format(void)
{
	CHECK(sizeof(struct sector_index) == 6, "a sector index entry needs 6 bytes");
}

/* ---- access byte bit layout ---- */

static void test_access_bits(void)
{
	uint8_t s = 0;

	CHECK(!SECTOR_USED(s), "a zero sector is unused");
	CHECK(ACCESS_COUNT(s) == 0, "a zero sector has access count 0");

	s = td_access_inc(s, 0);
	CHECK(SECTOR_USED(s), "incrementing marks the sector as used");
	CHECK(ACCESS_COUNT(s) == 1, "first increment gives count 1");

	/* regression: clearing the access count must NOT mark the sector unused.
	 * An unused sector gets remapped (index only, no data copy) by the initial
	 * optimization which destroys the data of an already written sector. */
	RESET_ACCESS_COUNT(s);
	CHECK(ACCESS_COUNT(s) == 0, "reset clears the count");
	CHECK(SECTOR_USED(s), "reset keeps the used flag");

	SET_ACCESS_COUNT(s, 40);
	CHECK(ACCESS_COUNT(s) == 40 && SECTOR_USED(s), "set access count keeps the used flag");

	SET_UNUSED_SECTOR(s);
	CHECK(!SECTOR_USED(s) && ACCESS_COUNT(s) == 40, "set unused only clears the used flag");

	s = 0;
	SET_ACCESS_COUNT(s, TD_ACCESS_MAX);
	CHECK(s == 0xFE, "max access count uses the 7 upper bits");
}

/* ---- logarithmic counter ---- */

static void test_access_counter(void)
{
	uint8_t s = 0;
	unsigned int i;
	uint64_t n;
	int monotonic = 1;
	uint32_t prev = 0;

	/* linear part: every access counts, no random number needed */
	for(i = 0; i < TD_ACCESS_LINEAR; ++i)
	{
		CHECK(!td_access_inc_needs_random(s), "linear part needs no random number");
		s = td_access_inc(s, 12345);
	}
	CHECK(ACCESS_COUNT(s) == TD_ACCESS_LINEAR, "linear part counts every access");
	CHECK(td_access_inc_needs_random(s), "above the linear part a random number is needed");

	/* probabilistic part: with rnd != 0 (low bits set) there is no increment */
	CHECK(ACCESS_COUNT(td_access_inc(s, 1)) == TD_ACCESS_LINEAR, "no increment if random bits are not 0");
	CHECK(ACCESS_COUNT(td_access_inc(s, 0)) == TD_ACCESS_LINEAR + 1, "increment if random bits are 0");

	/* saturation */
	s = 0; SET_ACCESS_COUNT(s, TD_ACCESS_MAX); s |= 1;
	CHECK(!td_access_inc_needs_random(s), "saturated counter needs no random number");
	CHECK(ACCESS_COUNT(td_access_inc(s, 0)) == TD_ACCESS_MAX, "counter saturates at the maximum");

	/* the estimate grows monotonically and covers a large range */
	for(i = 0; i <= TD_ACCESS_MAX; ++i)
	{
		uint32_t e = td_access_estimate(i);
		if(e < prev)monotonic = 0;
		prev = e;
	}
	CHECK(monotonic, "estimate is monotonic");
	CHECK(td_access_estimate(TD_ACCESS_MAX) > 100000, "7 bits cover more than 100000 accesses");

	/* statistical check: simulate accesses with a real random source and
	 * compare the estimate with the real number of accesses */
	srand(42);
	for(n = 1000; n <= 100000; n *= 10)
	{
		uint64_t k;
		double ratio;
		s = 0;
		for(k = 0; k < n; ++k)
			s = td_access_inc(s, (uint32_t)rand() ^ ((uint32_t)rand() << 15));
		ratio = (double)td_access_estimate(ACCESS_COUNT(s)) / (double)n;
		CHECK(ratio > 0.5 && ratio < 2.0, "estimate is within factor 2 of the real access count");
	}

	/* decay halves the represented accesses and keeps the used flag */
	for(i = 2; i <= TD_ACCESS_MAX; ++i)
	{
		uint8_t a = 0;
		double ratio;
		SET_ACCESS_COUNT(a, i);
		a |= 1;
		a = td_access_decay(a);
		ratio = (double)td_access_estimate(ACCESS_COUNT(a)) / (double)td_access_estimate(i);
		CHECK(SECTOR_USED(a), "decay keeps the used flag");
		if(i < 8)CHECK(ACCESS_COUNT(a) == i / 2, "decay of small counts halves (rounded down)");
		else CHECK(ratio >= 0.4 && ratio <= 0.6, "decay halves the represented access count");
	}
	s = 0;
	CHECK(td_access_decay(s) == 0, "decay of an unused sector stays unused");
}

/* ---- header / index size calculation ---- */

#define IDX ((uint64_t)sizeof(struct sector_index))

static void test_header_blocks(void)
{
	CHECK(td_header_blocks(128, 0, IDX, 16384) == 1, "header only needs one block");
	CHECK(td_header_blocks(0, 16384 / IDX, IDX, 16384) == 1, "indices which fit exactly need one block");
	CHECK(td_header_blocks(0, 16384 / IDX + 1, IDX, 16384) == 2, "one index more needs a second block");
	CHECK(td_header_blocks(0, 4096, 4, 16384) == 1, "exact fit with index size 4");
	CHECK(td_header_blocks(0, 4097, 4, 16384) == 2, "one over an exact fit");

	/* large disk: 1 TiB with 16 KiB blocks = 2^26 sectors */
	{
		uint64_t sectors = 1ULL << 26;
		uint64_t blocks = td_header_blocks(128, sectors, IDX, 16384);
		CHECK(blocks == (128 + sectors * IDX + 16383) / 16384, "large disk does not overflow");
		CHECK(td_max_sectors_for_header(blocks, 128, IDX, 16384) >= sectors, "header of a large disk can hold all sectors");
	}
}

static void test_max_sectors(void)
{
	uint64_t offset = 128, bs = 16384, n;
	for(n = 1; n < 200; n++)
	{
		uint64_t max = td_max_sectors_for_header(n, offset, IDX, bs);
		CHECK(td_header_blocks(offset, max, IDX, bs) <= n, "max sectors fit into the header");
		CHECK(td_header_blocks(offset, max + 1, IDX, bs) >= n, "one more sector would not be smaller");
	}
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
	test_entry_format();
	test_access_bits();
	test_access_counter();
	test_header_blocks();
	test_max_sectors();
	return unit_result("test_sector");
}
