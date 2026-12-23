/**
  * Userspace unit tests for kernel_module/src/tdisk_optimizer.h.
  * A tDisk is simulated as an index array. The optimizer is run in the
  * same way as the kernel worker does (scan in chunks, plan, validate,
  * swap) until it doesn't find anything to do anymore. Then the
  * placement must be optimal and every physical block must still be
  * used exactly once.
  * Build and run with: make -C tests/unit test
 **/
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../../kernel_module/src/tdisk_optimizer.h"
#include "unit.h"

static unsigned int hysteresis = 0;
static bool (*opt_swap_ok)(const void *ctx, uint64_t a, uint64_t b) = NULL;
static bool (*opt_cold)(const void *ctx, uint64_t logical) = NULL;

struct sim
{
	unsigned int devices;
	uint64_t capacity[8];	//blocks per device
	uint64_t perf[8];	//performance per device (lower = faster)
	uint64_t max_sectors;	//logical sectors (= sum of capacities)
	uint64_t size_blocks;	//logical sectors visible to the user, the rest are cache sectors
	struct sector_index *indices;
};

/** swaps the physical location of two logical sectors (what td_swap_sectors does) **/
static void sim_swap(struct sim *s, uint64_t a, uint64_t b)
{
	struct sector_index ta = s->indices[a];
	s->indices[a].disk = s->indices[b].disk;
	s->indices[a].sector = s->indices[b].sector;
	s->indices[b].disk = ta.disk;
	s->indices[b].sector = ta.sector;
}

static void sim_init(struct sim *s, unsigned int devices, const uint64_t *capacity, const uint64_t *perf, unsigned int cache_percent, unsigned int seed)
{
	uint64_t i, d, pos = 0;

	memset(s, 0, sizeof(*s));
	s->devices = devices;
	for(d = 0; d < devices; ++d)
	{
		s->capacity[d] = capacity[d];
		s->perf[d] = perf[d];
		s->max_sectors += capacity[d];
	}
	s->size_blocks = s->max_sectors - s->max_sectors * cache_percent / 100;
	s->indices = calloc(s->max_sectors + 10, sizeof(struct sector_index));

	//Map logical sectors to devices in order (like td_add_disk does)
	for(d = 0; d < devices; ++d)
		for(i = 0; i < capacity[d]; ++i, ++pos)
		{
			s->indices[pos].disk = (uint8_t)(d + 1);
			s->indices[pos].sector = (uint32_t)i;
		}

	//Random shuffle of the placement and random access counts
	srand(seed);
	for(i = 0; i < s->max_sectors; ++i)
	{
		uint64_t j = (uint64_t)rand() % s->max_sectors;
		sim_swap(s, i, j);
		s->indices[i].access = (uint8_t)(((rand() % 128) << 1) | (rand() % 2));
	}
}

/** Runs the optimizer like the kernel worker until nothing is to do. Returns the amount of swaps **/
static uint64_t sim_optimize(struct sim *s, uint64_t chunk, uint64_t max_rounds, uint64_t *rounds_out)
{
	struct td_opt_state *st = calloc(1, sizeof(*st));
	struct td_opt_device *dev = calloc(s->devices, sizeof(*dev));
	uint64_t swaps = 0, rounds = 0;
	unsigned int d;

	while(rounds < max_rounds)
	{
		unsigned int i;
		for(d = 0; d < s->devices; ++d)st->perf[d] = s->perf[d];
		st->hysteresis = hysteresis;
		st->swap_ok = opt_swap_ok;
		st->cold = opt_cold;
		td_opt_begin(st, dev, s->devices);
		while(!td_opt_scan(st, s->indices, s->max_sectors, s->size_blocks, chunk));
		rounds++;
		if(td_opt_plan(st, s->indices) == 0)break;

		for(i = 0; i < st->plan_count; ++i)
		{
			if(!td_opt_swap_valid(st, &st->plan[i], s->indices, s->max_sectors, s->size_blocks))continue;
			sim_swap(s, st->plan[i].a, st->plan[i].b);
			swaps++;
		}
	}

	free(dev);
	free(st);
	if(rounds_out)*rounds_out = rounds;
	return swaps;
}

/** rank of a device: amount of faster devices **/
static unsigned int sim_rank(const struct sim *s, unsigned int disk)
{
	unsigned int d, r = 0;
	for(d = 0; d < s->devices; ++d)
		if(s->perf[d] < s->perf[disk-1] || (s->perf[d] == s->perf[disk-1] && d < disk-1))r++;
	return r;
}

/** Checks: optimal placement (no inversion) and every physical block used exactly once **/
static void sim_check(const struct sim *s, const char *name)
{
	int min_key[8], max_key[8];
	uint64_t used[8] = {0};
	unsigned char *seen[8];
	unsigned int d, r;
	uint64_t i;
	int optimal = 1, unique = 1;
	char msg[200];

	for(d = 0; d < s->devices; ++d)
	{
		min_key[d] = 1000;
		max_key[d] = -1;
		seen[d] = calloc(s->capacity[d], 1);
	}

	for(i = 0; i < s->max_sectors; ++i)
	{
		const struct sector_index *e = &s->indices[i];
		int key = td_opt_key(e, i, s->size_blocks);
		r = sim_rank(s, e->disk);
		if(key < min_key[r])min_key[r] = key;
		if(key > max_key[r])max_key[r] = key;
		used[e->disk-1]++;
		if(e->sector >= s->capacity[e->disk-1] || seen[e->disk-1][e->sector]++)unique = 0;
	}

	//The coldest sector on a faster device must not be colder than the hottest
	//on a slower device (by more than the hysteresis)
	for(r = 0; r + 1 < s->devices; ++r)
		if(min_key[r] + (int)hysteresis < max_key[r+1])optimal = 0;

	snprintf(msg, sizeof(msg), "%s: placement is optimal", name);
	CHECK(optimal, msg);
	snprintf(msg, sizeof(msg), "%s: every physical block is used exactly once", name);
	CHECK(unique, msg);
	for(d = 0; d < s->devices; ++d)
	{
		snprintf(msg, sizeof(msg), "%s: device %u keeps its amount of blocks", name, d+1);
		CHECK(used[d] == s->capacity[d], msg);
		free(seen[d]);
	}
}

static void run_case(const char *name, unsigned int devices, const uint64_t *cap, const uint64_t *perf, unsigned int cache, uint64_t chunk, unsigned int seed)
{
	struct sim s;
	uint64_t rounds, swaps;
	char msg[200];

	sim_init(&s, devices, cap, perf, cache, seed);
	swaps = sim_optimize(&s, chunk, 100000, &rounds);
	snprintf(msg, sizeof(msg), "%s: optimizer terminates (%llu swaps, %llu rounds)", name, (unsigned long long)swaps, (unsigned long long)rounds);
	CHECK(rounds < 100000, msg);
	sim_check(&s, name);

	//A second run on an optimal placement must not do anything
	swaps = sim_optimize(&s, chunk, 10, &rounds);
	snprintf(msg, sizeof(msg), "%s: optimal placement causes no swaps", name);
	CHECK(swaps == 0 && rounds == 1, msg);

	free(s.indices);
}

static void test_cache_sectors(void)
{
	/* the cache sectors must all end up on the fastest device */
	uint64_t cap[2] = {100, 1000};
	uint64_t perf[2] = {10, 1000};
	struct sim s;
	uint64_t i, cache_on_fast = 0;

	sim_init(&s, 2, cap, perf, 5, 7);
	sim_optimize(&s, 64, 100000, NULL);
	for(i = s.size_blocks; i < s.max_sectors; ++i)
		if(s.indices[i].disk == 1)cache_on_fast++;
	CHECK(cache_on_fast == s.max_sectors - s.size_blocks, "all cache sectors are on the fastest device");
	free(s.indices);
}

static void test_stale_plan(void)
{
	/* a plan which became stale (index changed) must be rejected */
	uint64_t cap[2] = {4, 4};
	uint64_t perf[2] = {1, 2};
	struct sim s;
	struct td_opt_state *st = calloc(1, sizeof(*st));
	struct td_opt_device dev[2];
	uint64_t i;

	st->hysteresis = 0;
	sim_init(&s, 2, cap, perf, 0, 1);
	for(i = 0; i < 8; ++i)
	{
		s.indices[i].disk = (uint8_t)(i < 4 ? 1 : 2);
		s.indices[i].sector = (uint32_t)(i % 4);
		s.indices[i].access = (uint8_t)((i < 4 ? 1 : 100) << 1 | 1);
	}
	st->perf[0] = 1; st->perf[1] = 2;
	td_opt_begin(st, dev, 2);
	td_opt_scan(st, s.indices, 8, 8, 100);
	CHECK(td_opt_plan(st, s.indices) == 4, "4 swaps planned for 4 inverted pairs");
	CHECK(td_opt_swap_valid(st, &st->plan[0], s.indices, 8, 8), "fresh plan is valid");

	//The cold sector got hot in the meantime
	SET_ACCESS_COUNT(s.indices[st->plan[0].b].access, 120);
	CHECK(!td_opt_swap_valid(st, &st->plan[0], s.indices, 8, 8), "plan is invalid when the key order changed");
	SET_ACCESS_COUNT(s.indices[st->plan[0].b].access, 1);

	//The sector was moved by the initial optimization in the meantime
	sim_swap(&s, st->plan[0].a, st->plan[1].a);
	s.indices[st->plan[0].a].disk = 1;
	CHECK(!td_opt_swap_valid(st, &st->plan[0], s.indices, 8, 8), "plan is invalid when the sector moved to another device");

	//index got smaller
	CHECK(!td_opt_swap_valid(st, &st->plan[1], s.indices, 2, 8), "plan is invalid for sectors beyond max_sectors");

	free(st);
	free(s.indices);
}

static void test_priority(void)
{
	/* Hot data must be moved before cache sectors. Fast device: only cold
	 * data. Slow device: many cache sectors and one hot data sector. */
	uint64_t cap[2] = {50, 200};
	uint64_t perf[2] = {1, 100};
	struct sim s;
	struct td_opt_state *st = calloc(1, sizeof(*st));
	struct td_opt_device dev[2];
	uint64_t i, hot;

	sim_init(&s, 2, cap, perf, 0, 1);
	s.size_blocks = 150;	/* logical 150..249 are cache sectors */
	for(i = 0; i < 250; ++i)
	{
		/* logical 0..49 on fast (cold data), the rest on slow */
		s.indices[i].disk = (uint8_t)(i < 50 ? 1 : 2);
		s.indices[i].sector = (uint32_t)(i < 50 ? i : i - 50);
		s.indices[i].access = 1;	/* used, count 0 */
	}
	hot = 120;
	SET_ACCESS_COUNT(s.indices[hot].access, 40);

	st->perf[0] = 1; st->perf[1] = 100;
	td_opt_begin(st, dev, 2);
	td_opt_scan(st, s.indices, 250, s.size_blocks, 1000);
	CHECK(td_opt_plan(st, s.indices) > 0, "swaps are planned");
	CHECK(st->plan[0].a == hot, "the hot data sector is moved first, before the cache sectors");
	for(i = 1; i < st->plan_count; ++i)
		CHECK(st->plan[i].a >= s.size_blocks, "cache sectors are moved after the hot data");

	/* sectors which were never accessed are no candidates for faster devices */
	for(i = 0; i < 250; ++i)s.indices[i].access = 1;
	s.size_blocks = 250;
	SET_ACCESS_COUNT(s.indices[10].access, 5);	/* on the fast device */
	td_opt_begin(st, dev, 2);
	td_opt_scan(st, s.indices, 250, s.size_blocks, 1000);
	CHECK(td_opt_plan(st, s.indices) == 0, "no swaps when only sectors on the fast device were accessed");

	free(st);
	free(s.indices);
}

static void test_hysteresis(void)
{
	/* Two devices, every sector on the slow one is exactly "h" hotter than
	 * every sector on the fast one: no swap with hysteresis h, swaps with h-1 */
	uint64_t cap[2] = {100, 100};
	uint64_t perf[2] = {1, 100};
	struct sim s;
	struct td_opt_state *st = calloc(1, sizeof(*st));
	struct td_opt_device dev[2];
	unsigned int h = 4;
	uint64_t i;

	sim_init(&s, 2, cap, perf, 0, 1);
	for(i = 0; i < 200; ++i)
	{
		s.indices[i].disk = (uint8_t)(i < 100 ? 1 : 2);
		s.indices[i].sector = (uint32_t)(i % 100);
		s.indices[i].access = (uint8_t)(((i < 100 ? 10 : 10 + h) << 1) | 1);
	}
	st->perf[0] = 1; st->perf[1] = 100;

	st->hysteresis = h;
	td_opt_begin(st, dev, 2);
	td_opt_scan(st, s.indices, 200, 200, 1000);
	CHECK(td_opt_plan(st, s.indices) == 0, "no swap if the difference equals the hysteresis");

	st->hysteresis = h - 1;
	td_opt_begin(st, dev, 2);
	td_opt_scan(st, s.indices, 200, 200, 1000);
	CHECK(td_opt_plan(st, s.indices) > 0, "swap if the difference is larger than the hysteresis");
	CHECK(td_opt_swap_valid(st, &st->plan[0], s.indices, 200, 200), "planned swap is valid");
	st->hysteresis = h;
	CHECK(!td_opt_swap_valid(st, &st->plan[0], s.indices, 200, 200), "swap is invalid with a larger hysteresis");

	/* noise: random access counts in a small range -> a few swaps at most */
	sim_init(&s, 2, cap, perf, 0, 9);
	for(i = 0; i < 200; ++i)
		SET_ACCESS_COUNT(s.indices[i].access, 20 + (unsigned int)(rand() % 4));
	hysteresis = h;
	{
		uint64_t rounds, swaps = sim_optimize(&s, 1000, 1000, &rounds);
		CHECK(swaps == 0, "access counts which only differ by noise cause no swaps");
	}
	hysteresis = 0;

	free(st);
	free(s.indices);
}

static void test_unmapped(void)
{
	/* unmapped logical sectors (disk 0) are ignored */
	uint64_t cap[2] = {50, 50};
	uint64_t perf[2] = {1, 2};
	struct sim s;
	uint64_t i;

	sim_init(&s, 2, cap, perf, 0, 3);
	s.indices = realloc(s.indices, (s.max_sectors + 20) * sizeof(struct sector_index));
	for(i = s.max_sectors; i < s.max_sectors + 20; ++i)
		memset(&s.indices[i], 0, sizeof(struct sector_index));
	s.max_sectors += 20;
	sim_optimize(&s, 13, 100000, NULL);
	for(i = 100; i < 120; ++i)
		CHECK(s.indices[i].disk == 0, "unmapped sectors stay unmapped");
	s.max_sectors -= 20;
	sim_check(&s, "with unmapped sectors");
	free(s.indices);
}

/** Forbidden swaps: sectors whose numbers have the same remainder modulo 3 (like members of the same stripe) never change their disk with each other **/
static uint64_t forbidden_count = 0;
static bool swap_mod3(const void *ctx, uint64_t a, uint64_t b)
{
	(void)ctx;
	if(a % 3 == b % 3)
	{
		forbidden_count++;
		return false;
	}
	return true;
}
/** Sectors 0..99 are "pinned": they are never moved at all **/
static bool swap_pinned(const void *ctx, uint64_t a, uint64_t b)
{
	(void)ctx;
	return a >= 100 && b >= 100;
}
static void test_swap_ok(void)
{
	struct sim s;
	uint64_t cap[3] = {200, 1000, 400};
	uint64_t perf[3] = {900, 1, 50};
	struct sector_index *before;
	uint64_t i, swaps, moved = 0;
	int same = 1;
	sim_init(&s, 3, cap, perf, 10, 99);
	before = malloc(sizeof(struct sector_index) * s.max_sectors);
	memcpy(before, s.indices, sizeof(struct sector_index) * s.max_sectors);
	opt_swap_ok = swap_pinned;
	swaps = sim_optimize(&s, 100, 100000, NULL);
	opt_swap_ok = NULL;
	for(i = 0; i < s.max_sectors; ++i)
	{
		if(before[i].disk != s.indices[i].disk || before[i].sector != s.indices[i].sector)moved++;
		if(i < 100 && (before[i].disk != s.indices[i].disk || before[i].sector != s.indices[i].sector))same = 0;
	}
	CHECK(same, "sectors which swap_ok refuses are never moved");
	CHECK(moved > 100 && swaps > 50, "the other sectors are still optimized");
	free(before);
	free(s.indices);
	//With a rule which refuses many pairs the optimizer still terminates
	sim_init(&s, 3, cap, perf, 10, 98);
	opt_swap_ok = swap_mod3;
	{
		uint64_t rounds = 0;
		swaps = sim_optimize(&s, 100, 100000, &rounds);
		CHECK(rounds < 100000, "the optimizer terminates with refused pairs");
		CHECK(swaps > 50 && forbidden_count > 0, "pairs are refused and others swapped");
	}
	opt_swap_ok = NULL;
	free(s.indices);
}
/** Cache sectors with an odd number are "parity sectors": cold, they must not be on the fastest device afterwards **/
static uint64_t cold_size_blocks = 0;
static bool cold_odd_cache(const void *ctx, uint64_t logical)
{
	(void)ctx;
	return logical >= cold_size_blocks && (logical & 1);
}
static void test_cold(void)
{
	struct sim s;
	uint64_t cap[2] = {300, 3000};
	uint64_t perf[2] = {5, 500};
	uint64_t i;
	unsigned int cold_fast = 0, cache_fast = 0, cold_total = 0;
	sim_init(&s, 2, cap, perf, 10, 17);
	//no data was accessed: the cache sectors (even ones) go to the fast device, the cold ones don't
	for(i = 0; i < s.max_sectors; ++i)s.indices[i].access = 0;
	cold_size_blocks = s.size_blocks;
	opt_cold = cold_odd_cache;
	sim_optimize(&s, 100, 100000, NULL);
	opt_cold = NULL;
	for(i = s.size_blocks; i < s.max_sectors; ++i)
	{
		if(i & 1)
		{
			cold_total++;
			if(s.indices[i].disk == 1)cold_fast++;
		}
		else if(s.indices[i].disk == 1)cache_fast++;
	}
	CHECK(cold_fast == 0 || cache_fast == (s.max_sectors - s.size_blocks + 1) / 2, "cold sectors make room for the cache on the fast device");
	CHECK(cache_fast > 0, "the cache is on the fast device");
	free(s.indices);
}
int main(void)
{
	uint64_t cap2[2] = {300, 3000};
	uint64_t perf2[2] = {5, 500};
	uint64_t cap2r[2] = {3000, 300};
	uint64_t perf2r[2] = {500, 5};
	uint64_t cap3[3] = {200, 1000, 5000};
	uint64_t perf3[3] = {900, 1, 50};
	uint64_t cap5[5] = {64, 128, 256, 512, 1024};
	uint64_t perf5[5] = {7, 7, 3, 9, 1};
	uint64_t cap1[1] = {500};
	uint64_t perf1[1] = {1};

	run_case("2 devices", 2, cap2, perf2, 10, 1000, 1);
	run_case("2 devices, slow one first", 2, cap2r, perf2r, 10, 1000, 2);
	run_case("3 devices, small chunks", 3, cap3, perf3, 10, 7, 3);
	run_case("5 devices, equal performance", 5, cap5, perf5, 0, 100, 4);
	run_case("1 device", 1, cap1, perf1, 10, 100, 5);
	hysteresis = 4;
	run_case("2 devices, hysteresis 4", 2, cap2, perf2, 10, 1000, 6);
	run_case("3 devices, hysteresis 4", 3, cap3, perf3, 10, 7, 7);
	hysteresis = 0;
	test_cache_sectors();
	test_priority();
	test_hysteresis();
	test_stale_plan();
	test_unmapped();
	test_swap_ok();
	test_cold();
	return unit_result("test_optimizer");
}
