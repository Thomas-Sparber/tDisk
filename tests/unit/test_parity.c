/**
  * Userspace unit tests for kernel_module/src/tdisk_parity.h:
  * capacity formula (against brute force), dirty bitmap, parity math
  * (xor and Reed-Solomon with random failures of 1 and 2 blocks), the
  * invariants of the stripe allocator (with sectors which are moved), merge,
  * attach and discard.
  * Build and run with: make -C tests/unit test
 **/
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../../kernel_module/src/tdisk_parity.h"
#include "unit.h"
/* ---------------------------------------------------------------- capacity */
/** Brute force: can S stripes of the width w be placed? (masks in ascending order removes symmetric orders) **/
static int bf_place(unsigned int left, unsigned int min_mask, unsigned int n, unsigned int w, uint64_t *cap)
{
	unsigned int mask, d;
	if(!left)return 1;
	for(mask = min_mask; mask < (1u << n); ++mask)
	{
		int ok = 1;
		if((unsigned int)__builtin_popcount(mask) != w)continue;
		for(d = 0; d < n; ++d)
			if((mask >> d & 1) && !cap[d])ok = 0;
		if(!ok)continue;
		for(d = 0; d < n; ++d)if(mask >> d & 1)cap[d]--;
		ok = bf_place(left - 1, mask, n, w, cap);
		for(d = 0; d < n; ++d)if(mask >> d & 1)cap[d]++;
		if(ok)return 1;
	}
	return 0;
}
static uint64_t bf_max_stripes(const uint64_t *c, unsigned int n, unsigned int w)
{
	uint64_t cap[8], s = 0;
	memcpy(cap, c, sizeof(uint64_t) * n);
	while(bf_place((unsigned int)s + 1, 0, n, w, cap))s++;
	return s;
}
/** Brute force with stripes of different widths: the most data blocks with stripes of P+1..w blocks on different disks **/
static uint64_t bf_mixed(unsigned int min_mask, unsigned int n, unsigned int parity, unsigned int w, uint64_t *cap)
{
	unsigned int mask, d;
	uint64_t best = 0;
	for(mask = min_mask; mask < (1u << n); ++mask)
	{
		unsigned int bits = (unsigned int)__builtin_popcount(mask);
		uint64_t v;
		int ok = 1;
		if(bits < parity + 1 || bits > w)continue;
		for(d = 0; d < n; ++d)
			if((mask >> d & 1) && !cap[d])ok = 0;
		if(!ok)continue;
		for(d = 0; d < n; ++d)if(mask >> d & 1)cap[d]--;
		v = bits - parity + bf_mixed(mask, n, parity, w, cap);
		for(d = 0; d < n; ++d)if(mask >> d & 1)cap[d]++;
		if(v > best)best = v;
	}
	return best;
}
static void test_capacity_mixed(void)
{
	unsigned int iter, d;
	uint64_t c[8], s;
	char msg[120];
	srand(13);
	for(iter = 0; iter < 300; ++iter)
	{
		unsigned int n = 2 + (unsigned int)rand() % 3, parity = 1 + (unsigned int)rand() % 2, w = parity + 1 + (unsigned int)rand() % 3;
		uint64_t cap[8], expect, got;
		if(w > n)w = n;
		if(w <= parity)continue;
		for(d = 0; d < n; ++d)cap[d] = c[d] = (uint64_t)rand() % 5;
		expect = bf_mixed(0, n, parity, w, cap);
		got = td_par_usable(c, n, parity, w, &s);
		snprintf(msg, sizeof(msg), "mixed widths: capacity equals brute force (n=%u P=%u w=%u)", n, parity, w);
		CHECK(expect == got, msg);
	}
	{
		//2 x 1000 + 100 blocks, P=1: 100 stripes over all three disks, 900 over two
		uint64_t e[3] = {1000, 1000, 100};
		CHECK(td_par_usable(e, 3, 1, 3, &s) == 1100 && s == 1000, "1000/1000/100: 1100 blocks with mixed widths");
		CHECK(td_par_usable(e, 3, 1, 2, &s) == 1050, "1000/1000/100 with width 2 only: 1050 blocks");
	}
	{
		uint64_t e[4] = {8, 16, 32, 64};
		CHECK(td_par_usable(e, 4, 1, 4, &s) == 56, "8/16/32/64, P=1: 56 blocks");
		CHECK(td_par_usable(e, 4, 2, 4, &s) == 24, "8/16/32/64, P=2: 24 blocks");
		CHECK(td_par_usable(e, 4, 1, 1, &s) == 0, "no width possible");
	}
	{
		uint64_t e[4] = {4000, 4000, 4000, 8000};
		CHECK(td_par_usable(e, 4, 1, 4, &s) == 12000, "4/4/4/8 TB, P=1: 12 TB");
		CHECK(td_par_usable(e, 4, 1, 8, &s) == 12000, "the width is limited by the amount of disks");
	}
	{
		uint64_t e[3] = {4000000000ull, 4000000000ull, 4000000000ull};
		CHECK(td_par_usable(e, 3, 1, 3, &s) == 8000000000ull, "large capacities");
	}
}
static void test_capacity(void)
{
	unsigned int iter, d;
	uint64_t c[8];
	srand(11);
	for(iter = 0; iter < 400; ++iter)
	{
		unsigned int n = 2 + (unsigned int)rand() % 4;
		unsigned int w = 2 + (unsigned int)rand() % 3;
		uint64_t expect, got;
		char msg[100];
		for(d = 0; d < n; ++d)c[d] = (uint64_t)rand() % 6;
		if(w > n)continue;
		expect = bf_max_stripes(c, n, w);
		got = td_par_max_stripes(c, n, w);
		snprintf(msg, sizeof(msg), "capacity formula equals brute force (n=%u w=%u)", n, w);
		CHECK(expect == got, msg);
	}
	{
		//Example: 1 big and 2 small disks. Every stripe of width 3 needs one block on each disk
		uint64_t e[3] = {100, 10, 10};
		CHECK(td_par_max_stripes(e, 3, 3) == 10, "big + 2 small, width 3");
		CHECK(td_par_max_stripes(e, 3, 2) == 20, "big + 2 small, width 2");
		CHECK(td_par_usable(e, 3, 1, 3, NULL) == 20, "usable with P=1");
		CHECK(td_par_max_stripes(e, 3, 4) == 0, "width larger than the amount of disks");
		CHECK(td_par_max_stripes(e, 3, 0) == 0, "width 0");
	}
	{
		uint64_t e[4] = {8, 16, 32, 64};
		CHECK(td_par_max_stripes(e, 4, 4) == 8, "8/16/32/64, width 4");
		CHECK(td_par_max_stripes(e, 4, 3) == 24, "8/16/32/64, width 3");
		CHECK(td_par_usable(e, 4, 1, 4, NULL) == 56, "8/16/32/64: P=1");
		CHECK(td_par_usable(e, 4, 2, 4, NULL) == 24, "8/16/32/64: P=2");
		CHECK(td_par_usable(e, 4, 1, 1, NULL) == 0, "no width possible");
	}
	{
		//Large numbers must not overflow
		uint64_t e[3] = {4000000000ull, 4000000000ull, 4000000000ull};
		CHECK(td_par_max_stripes(e, 3, 3) == 4000000000ull, "large capacities");
	}
}
/* ------------------------------------------------------------------ format */
static void test_format(void)
{
	struct td_par_layout l;
	uint64_t ms;
	unsigned int w;
	int ok = 1, ok2 = 1;
	uint8_t buf[128];
	uint32_t c1, c2;
	CHECK(sizeof(struct td_par_hdr) == 21, "parity header part is 21 bytes");
	CHECK(sizeof(struct td_par_member) == 5 && sizeof(struct td_par_ls) == 5, "5 bytes per block and per member");
	//CRC32 (crc32_le without inversion): known value of "123456789" with the usual init/final xor
	c1 = ~td_crc32(0xFFFFFFFFu, "123456789", 9);
	CHECK(c1 == 0xCBF43926u, "crc32 check value");
	memset(buf, 0x5A, sizeof(buf));
	c1 = td_crc32(0, buf, sizeof(buf));
	buf[77] ^= 1;
	c2 = td_crc32(0, buf, sizeof(buf));
	CHECK(c1 != c2, "crc32 detects a flipped bit");
	CHECK(td_crc32(td_crc32(0, buf, 50), buf + 50, 78) == c2, "crc32 can be continued");
	//Without parity the layout is the one of format 2
	td_par_layout(&l, 128, 1000, 6, 0);
	CHECK(l.total_bytes == 128 + 6000 && l.max_stripes == 0 && l.table_bytes == 0 && l.bitmap_bytes == 0, "no parity: layout of format 2");
	CHECK(td_par_header_blocks(128, 1000, 6, 0, 4096) == 2, "no parity: header blocks");
	CHECK(td_par_max_sectors_for_header(2, 128, 6, 0, 4096) == (2 * 4096 - 128) / 6, "no parity: max sectors for header");
	//With parity
	td_par_layout(&l, 128, 1000, 6, 4);
	CHECK(l.max_stripes == 1000 / 4 + 1000 / 16 + 16, "stripe table size");
	CHECK(l.table_off % 4096 == 0 && l.table_off >= 128 + 6000 && l.table_off < 128 + 6000 + 4096, "table behind the index, aligned to 4096");
	CHECK(l.table_bytes == (uint64_t)l.table_chunks * 4096 && l.table_chunks * l.spc >= l.max_stripes && (l.table_chunks - 1) * l.spc < l.max_stripes, "the table is made of chunks");
	CHECK(l.bitmap_off == l.table_off + l.table_bytes && l.bitmap_off % 4096 == 0, "bitmap behind the table");
	CHECK(l.total_bytes == l.bitmap_off + l.bitmap_alloc && l.bitmap_alloc % 4096 == 0 && l.bitmap_alloc >= l.bitmap_bytes && l.bitmap_bytes * 8 >= (l.max_stripes >> l.group_shift), "total size");
	CHECK(td_par_group_shift(1000) == 0 && td_par_group_shift(TD_PAR_MAX_GROUPS) == 0 && td_par_group_shift(TD_PAR_MAX_GROUPS + 1) == 1, "group shift");
	CHECK(td_par_group_shift(4000000000u) == 13, "group shift for a huge table");
	//header blocks and max sectors are consistent: monotonic and inverse of each other
	for(w = 0; w <= 8; w += (w ? 1 : 4))
	for(ms = 0; ms < 200000; ms += 997)
	{
		uint64_t blocks = td_par_header_blocks(128, ms, 6, w, 4096);
		uint64_t fit = td_par_max_sectors_for_header(blocks, 128, 6, w, 4096);
		if(fit < ms)ok = 0;
		if(td_par_header_blocks(128, fit, 6, w, 4096) > blocks)ok = 0;
		if(td_par_header_blocks(128, fit + 1, 6, w, 4096) <= blocks)ok2 = 0;
	}
	CHECK(ok, "all sectors of the layout fit into the header blocks");
	CHECK(ok2, "max sectors for header is maximal");
	//Overhead per block with width 8 and P = 1 (documented in the README)
	td_par_layout(&l, 128, 100000000ull, 6, 8);
	CHECK((l.total_bytes - 128) / 100000000ull >= 12 && (l.total_bytes - 128) / 100000000ull <= 13, "about 12.3 bytes per block on disk with width 8");
}
/* ------------------------------------------------------------ table chunks */
static void test_chunks(void)
{
	unsigned int width, iter;
	srand(61);
	for(width = 2; width <= 32; width += 5)
	{
		uint32_t stripes = 3 * td_par_spc(width) + 7;
		struct td_par_member *a = calloc((size_t)stripes * width, sizeof(struct td_par_member));
		struct td_par_member *b = calloc((size_t)stripes * width, sizeof(struct td_par_member));
		uint8_t buf[4096];
		uint32_t chunk, chunks = (stripes + td_par_spc(width) - 1) / td_par_spc(width);
		size_t i;
		int ok = 1;
		CHECK(td_par_spc(width) * width * 5 + 4 <= 4096 && (td_par_spc(width) + 1) * width * 5 + 4 > 4096, "stripes per chunk are maximal");
		for(i = 0; i < (size_t)stripes * width; ++i)
		{
			td_par_m_set(&a[i], (uint64_t)rand() * 1000 + (uint64_t)(rand() % 1000));
		}
		for(chunk = 0; chunk < chunks; ++chunk)
		{
			td_par_chunk_pack(a, stripes, width, chunk, buf);
			if(td_par_chunk_unpack(b, stripes, width, chunk, buf) != 0)ok = 0;
		}
		CHECK(ok && !memcmp(a, b, (size_t)stripes * width * sizeof(struct td_par_member)), "the table survives packing and unpacking");
		//A damaged chunk is detected and empties its stripes only
		for(iter = 0; iter < 20; ++iter)
		{
			uint32_t bad = (uint32_t)rand() % chunks;
			uint32_t spc = td_par_spc(width);
			uint32_t s;
			int clean = 1;
			memcpy(b, a, (size_t)stripes * width * sizeof(struct td_par_member));
			td_par_chunk_pack(a, stripes, width, bad, buf);
			buf[(unsigned int)rand() % 4096] ^= (uint8_t)(1 + rand() % 255);
			CHECK(td_par_chunk_unpack(b, stripes, width, bad, buf) == -1, "damaged chunk is detected");
			for(s = 0; s < stripes; ++s)
			{
				int in_chunk = s / spc == bad;
				int empty = 1;
				for(i = 0; i < width; ++i)if(td_par_m_get(&b[(size_t)s * width + i]) != TD_PAR_NO_SECTOR)empty = 0;
				if(in_chunk != empty)clean = 0;
				if(!in_chunk && memcmp(&a[(size_t)s * width], &b[(size_t)s * width], width * sizeof(struct td_par_member)))clean = 0;
			}
			CHECK(clean, "only the stripes of the damaged chunk are lost");
		}
		//A chunk which was never written (zeros) is valid and empty
		memset(buf, 0, sizeof(buf));
		memcpy(b, a, (size_t)stripes * width * sizeof(struct td_par_member));
		CHECK(td_par_chunk_unpack(b, stripes, width, 1, buf) == 0 && td_par_m_get(&b[(size_t)td_par_spc(width) * width]) == TD_PAR_NO_SECTOR, "an unwritten chunk is empty");
		free(a);
		free(b);
	}
}
/* ------------------------------------------------------------------ bitmap */
static void test_bitmap(void)
{
	struct td_par_bitmap bm;
	uint8_t bits[64];
	uint32_t g, n = 0;
	CHECK(td_par_bm_bytes(1000, 16) == 8, "bitmap size");
	CHECK(td_par_bm_bytes(1, 16) == 1, "bitmap size for 1 stripe");
	td_par_bm_init(&bm, bits, 1000, 16);
	CHECK(bm.groups == 63, "amount of groups");
	CHECK(td_par_bm_count(&bm) == 0, "empty bitmap");
	CHECK(td_par_bm_next(&bm, 0) == bm.groups, "no dirty group");
	CHECK(td_par_bm_set(&bm, 0), "set returns true for a new bit");
	CHECK(!td_par_bm_set(&bm, 15), "same group: not new");
	CHECK(td_par_bm_set(&bm, 16), "next group is new");
	CHECK(td_par_bm_set(&bm, 999), "last stripe");
	CHECK(td_par_bm_test(&bm, 7) && td_par_bm_test(&bm, 20) && !td_par_bm_test(&bm, 40), "test");
	CHECK(td_par_bm_count(&bm) == 3, "count");
	for(g = td_par_bm_next(&bm, 0); g < bm.groups; g = td_par_bm_next(&bm, g + 1))n += g;
	CHECK(n == 0 + 1 + 62, "iteration finds all dirty groups");
	td_par_bm_clear_group(&bm, 1);
	CHECK(!td_par_bm_test(&bm, 16) && td_par_bm_count(&bm) == 2, "clear group");
	CHECK(td_par_bm_next(&bm, 1) == 62, "next after clear");
}
/* ------------------------------------------------------------- parity math */
#define BLEN 96
static void fill_random(uint8_t *b, size_t len)
{
	size_t i;
	for(i = 0; i < len; ++i)b[i] = (uint8_t)rand();
}
static void test_gf(void)
{
	unsigned int a, b;
	int ok = 1;
	for(a = 1; a < 256; ++a)
	{
		if(td_gf_mul((uint8_t)a, td_gf_inv((uint8_t)a)) != 1)ok = 0;
		for(b = 1; b < 256; b += 17)
			if(td_gf_mul((uint8_t)a, (uint8_t)b) != td_gf_mul((uint8_t)b, (uint8_t)a))ok = 0;
	}
	CHECK(ok, "GF(256): inverse and commutativity");
	CHECK(td_gf_pow2(0) == 1 && td_gf_pow2(1) == 2 && td_gf_pow2(8) == 0x1d && td_gf_pow2(255) == 1, "GF(256): powers of 2 (polynomial 0x11d)");
}
static void test_xor_and_rs(void)
{
	unsigned int iter;
	srand(5);
	for(iter = 0; iter < 600; ++iter)
	{
		unsigned int k = 1 + (unsigned int)rand() % 12, i;
		int two = rand() % 2;
		uint8_t orig[14][BLEN], work[14][BLEN];
		uint8_t *ptr[12];
		uint8_t *p = work[k], *q = two ? work[k + 1] : NULL;
		unsigned int missing[2], nmiss, a, b;
		int rc, ok = 1;
		for(i = 0; i < k + 2; ++i)fill_random(orig[i], BLEN);
		//Some empty slots are zero blocks
		for(i = 0; i < k; ++i)
			if(rand() % 4 == 0)memset(orig[i], 0, BLEN);
		for(i = 0; i < k; ++i)ptr[i] = orig[i];
		td_par_gen(ptr, k, BLEN, orig[k], two ? orig[k + 1] : NULL);
		//NULL entries are zero blocks
		{
			uint8_t *ptr2[12];
			uint8_t pp[BLEN], qq[BLEN];
			for(i = 0; i < k; ++i)
			{
				uint8_t zero[BLEN] = {0};
				ptr2[i] = memcmp(orig[i], zero, BLEN) ? orig[i] : NULL;
			}
			td_par_gen(ptr2, k, BLEN, pp, qq);
			CHECK(!memcmp(pp, orig[k], BLEN), "NULL blocks are zero blocks (P)");
			if(two)CHECK(!memcmp(qq, orig[k + 1], BLEN), "NULL blocks are zero blocks (Q)");
		}
		//Fail 1 or (with Q) 2 positions out of k + P
		nmiss = two ? 1 + (unsigned int)rand() % 2 : 1;
		a = (unsigned int)rand() % (k + 1 + (two ? 1u : 0u));
		do b = (unsigned int)rand() % (k + 1 + (two ? 1u : 0u)); while(nmiss == 2 && b == a);
		missing[0] = a;
		missing[1] = b;
		for(i = 0; i < k + 1 + (two ? 1u : 0u); ++i)memcpy(work[i], orig[i], BLEN);
		for(i = 0; i < nmiss; ++i)memset(work[missing[i]], 0xAA, BLEN);
		for(i = 0; i < k; ++i)ptr[i] = work[i];
		rc = td_par_recover(ptr, k, BLEN, p, q, missing, nmiss);
		CHECK(rc == 0, "recover succeeds");
		for(i = 0; i < k + 1 + (two ? 1u : 0u); ++i)
			if(memcmp(work[i], orig[i], BLEN))ok = 0;
		CHECK(ok, "recovered blocks equal the original");
	}
	//Not possible: too many missing blocks
	{
		uint8_t buf[5][BLEN] = {{0}};
		uint8_t *ptr[3] = {buf[0], buf[1], buf[2]};
		unsigned int missing[3] = {0, 1, 2};
		CHECK(td_par_recover(ptr, 3, BLEN, buf[3], NULL, missing, 2) == -1, "P=1: 2 missing blocks are rejected");
		CHECK(td_par_recover(ptr, 3, BLEN, buf[3], buf[4], missing, 3) == -1, "P=2: 3 missing blocks are rejected");
	}
}
static void test_locate(void)
{
	unsigned int iter;
	srand(9);
	for(iter = 0; iter < 400; ++iter)
	{
		unsigned int k = 2 + (unsigned int)rand() % 10, i, bad;
		uint8_t blk[14][BLEN];
		uint8_t *ptr[12];
		int loc;
		for(i = 0; i < k; ++i)
		{
			fill_random(blk[i], BLEN);
			ptr[i] = blk[i];
		}
		td_par_gen(ptr, k, BLEN, blk[k], blk[k + 1]);
		loc = td_par_locate(ptr, k, BLEN, blk[k], blk[k + 1]);
		CHECK(loc == -1, "consistent stripe is not reported");
		//Corrupt one block in a few bytes
		bad = (unsigned int)rand() % (k + 2);
		for(i = 0; i < 1 + (unsigned int)rand() % 5; ++i)
			blk[bad][(unsigned int)rand() % BLEN] ^= (uint8_t)(1 + rand() % 255);
		loc = td_par_locate(ptr, k, BLEN, blk[k], blk[k + 1]);
		CHECK(loc == (int)bad, "single corrupt block is located");
		//Two corrupt blocks can not be located reliably, but must not be reported as consistent
		{
			unsigned int bad2 = (bad + 1) % (k + 2);
			blk[bad2][0] ^= 0x55;
			blk[bad][0] ^= 0x33;
			loc = td_par_locate(ptr, k, BLEN, blk[k], blk[k + 1]);
			CHECK(loc != -1, "two corrupt blocks are detected");
		}
	}
}
/* --------------------------------------------------------------- allocator */
struct world
{
	struct td_par_ctx c;
	struct sector_index *idx;
	uint32_t merge_cursor;
	/** State in which the work didn't help the admission the last time (see sim_fill) **/
	uint64_t full_sig;
};
/**
  * A tDisk with the given disks: the logical sectors are mapped to the
  * disks in order (like td_add_disk), with shuffle the placement is mixed
  * afterwards (like the optimizer would do). visible: percentage of the
  * visible sectors, cache: percentage of the cache reserve, the rest is the
  * parity reserve.
 **/
static void world_init(struct world *w, unsigned int ndisks, const uint32_t *blocks, unsigned int parity, unsigned int width, unsigned int visible, unsigned int cache, int shuffle)
{
	uint64_t n = 0, l = 0, i;
	unsigned int d;
	uint32_t b;
	memset(w, 0, sizeof(*w));
	for(d = 0; d < ndisks; ++d)n += blocks[d];
	w->idx = calloc(n, sizeof(struct sector_index));
	for(d = 0; d < ndisks; ++d)
		for(b = 0; b < blocks[d]; ++b, ++l)
		{
			w->idx[l].disk = (uint8_t)(d + 1);
			w->idx[l].sector = b;
		}
	if(shuffle)
		for(i = 0; i < n; ++i)
		{
			uint64_t j = (uint64_t)rand() % n;
			struct sector_index t = w->idx[i];
			w->idx[i] = w->idx[j];
			w->idx[j] = t;
		}
	w->c.ndisks = ndisks;
	w->c.parity = parity;
	w->c.width = width;
	w->c.idx = w->idx;
	w->c.nsectors = n;
	w->c.size_blocks = n * visible / 100;
	w->c.reserve_start = w->c.size_blocks + n * cache / 100;
	w->c.max_stripes = (uint32_t)(n / (parity + 1) + 1);
	w->c.members = malloc(sizeof(struct td_par_member) * width * (size_t)w->c.max_stripes);
	w->c.used = malloc(w->c.max_stripes);
	w->c.map = malloc(sizeof(struct td_par_ls) * n);
	td_par_init(&w->c);
}
static void world_free(struct world *w)
{
	free(w->idx);
	free(w->c.members);
	free(w->c.used);
	free(w->c.map);
}
/** Exchanges the blocks of two logical sectors (what td_swap_sectors does) **/
static void world_swap(struct world *w, uint64_t a, uint64_t b)
{
	unsigned int da = w->idx[a].disk, db = w->idx[b].disk;
	struct sector_index t = w->idx[a];
	w->idx[a].disk = w->idx[b].disk;
	w->idx[a].sector = w->idx[b].sector;
	w->idx[b].disk = t.disk;
	w->idx[b].sector = t.sector;
	td_par_disk_changed(&w->c, a, da, db);
	td_par_disk_changed(&w->c, b, db, da);
}
/** Is there any stripe the allocator could build? (a pending disk with P other disks which have free reserve sectors) **/
static int world_stripe_possible(const struct world *w)
{
	unsigned int d, e, others;
	if(w->c.used_stripes >= w->c.max_stripes)return 0;
	for(d = 0; d < w->c.ndisks; ++d)
	{
		if(!w->c.disk[d].pending)continue;
		others = 0;
		for(e = 0; e < w->c.ndisks; ++e)
			if(e != d && w->c.disk[e].free)others++;
		if(others >= w->c.parity)return 1;
	}
	return 0;
}
static uint64_t world_pending(const struct world *w)
{
	unsigned int d;
	uint64_t n = 0;
	for(d = 0; d < w->c.ndisks; ++d)n += w->c.disk[d].pending;
	return n;
}
/** Random worlds: marking, allocating, discarding and moving sectors keeps all invariants **/
static void test_allocator_random(void)
{
	unsigned int iter;
	uint64_t moves = 0, refused = 0;
	srand(21);
	for(iter = 0; iter < 300; ++iter)
	{
		struct world w;
		uint32_t blocks[8];
		unsigned int n = 3 + (unsigned int)rand() % 6, d, parity = 1 + (unsigned int)rand() % 2;
		unsigned int width = parity + 1 + (unsigned int)rand() % 5;
		unsigned int mark, steps = 0, bad = 0;
		uint64_t i, fill;
		if(width > n)width = n;
		if(width <= parity)continue;
		for(d = 0; d < n; ++d)blocks[d] = 8 + (uint32_t)rand() % 120;
		world_init(&w, n, blocks, parity, width, 30 + (unsigned int)rand() % 40, (unsigned int)rand() % 10, rand() % 2);
		fill = 10 + (uint64_t)rand() % 80;	//percent of the visible sectors which get data
		for(i = 0; i < w.c.size_blocks; ++i)
			if((uint64_t)rand() % 100 < fill)td_par_mark_pending(&w.c, i);
		CHECK(td_par_check(&w.c) == 0, "check after marking pending");
		for(mark = 0; mark < 100000; ++mark)
		{
			uint32_t s = td_par_alloc_stripe(&w.c);
			unsigned int j;
			if(s == TD_PAR_NO_STRIPE)break;
			steps++;
			if(td_par_check(&w.c))bad++;
			if(mark % 7 == 0)
			{
				//Discard a random visible sector now and then
				td_par_discard(&w.c, (uint64_t)rand() % w.c.size_blocks);
				if(td_par_check(&w.c))bad++;
			}
			//The optimizer moves sectors (only if the rule of the stripes allows it)
			for(j = 0; j < 5; ++j)
			{
				uint64_t a = (uint64_t)rand() % w.c.nsectors, b = (uint64_t)rand() % w.c.nsectors;
				if(td_par_swap_ok(&w.c, a, b))
				{
					world_swap(&w, a, b);
					moves++;
					if(td_par_check(&w.c))bad++;
				}
				else refused++;
			}
		}
		CHECK(bad == 0, "invariants hold after every step");
		CHECK(!world_stripe_possible(&w), "allocator only stops if no stripe is possible");
		CHECK(steps < 100000, "allocator terminates");
		world_free(&w);
	}
	printf("  info: %llu moves, %llu refused by td_par_swap_ok\n", (unsigned long long)moves, (unsigned long long)refused);
	CHECK(moves > 10000 && refused > 1000, "moves are allowed and refused");
}
/**
  * Data on 90% of the usable capacity, placement random: all of it must be
  * protected afterwards
 **/
static void test_allocator_protects_all(void)
{
	unsigned int iter, failed = 0, total = 0;
	srand(33);
	for(iter = 0; iter < 400; ++iter)
	{
		struct world w;
		uint32_t blocks[8];
		uint64_t cap[8], usable, total_blocks = 0, l;
		unsigned int n = 3 + (unsigned int)rand() % 5, d, parity = 1 + (unsigned int)rand() % 2, width = n < 5 ? n : 5;
		for(d = 0; d < n; ++d)
		{
			blocks[d] = 16 + (uint32_t)rand() % 112;
			cap[d] = blocks[d];
			total_blocks += blocks[d];
		}
		usable = td_par_usable(cap, n, parity, width, NULL);
		if(!usable)continue;
		world_init(&w, n, blocks, parity, width, (unsigned int)(usable * 90 / total_blocks), 0, 1);
		for(l = 0; l < w.c.size_blocks; ++l)td_par_mark_pending(&w.c, l);
		while(td_par_alloc_stripe(&w.c) != TD_PAR_NO_STRIPE);
		CHECK(td_par_check(&w.c) == 0, "invariants after protecting everything");
		total++;
		if(world_pending(&w))failed++;
		world_free(&w);
	}
	printf("  info: data on 90%% of the capacity: %u of %u cases fully protected\n", total - failed, total);
	CHECK(failed * 20 <= total, "data on 90% of the usable capacity is fully protected in at least 95% of the cases");
}
static void test_swap_ok(void)
{
	struct world w;
	uint32_t blocks[4] = {10, 10, 10, 10};
	uint32_t s;
	uint64_t d1, d2, p, l;
	unsigned int i;
	world_init(&w, 4, blocks, 1, 3, 50, 0, 0);
	//visible sectors 0..19 are on disk 1 and 2, the reserve 20..39 on disk 3 and 4
	td_par_mark_pending(&w.c, 0);	//disk 1
	td_par_mark_pending(&w.c, 10);	//disk 2
	w.c.disk[2].weight = 100;
	s = td_par_alloc_stripe(&w.c);
	d1 = td_par_member_logical(&w.c, s, 0);
	d2 = td_par_member_logical(&w.c, s, 1);
	p = td_par_member_logical(&w.c, s, 2);
	CHECK(s == 0 && td_par_member_disk(&w.c, s, 2) == 3 && p >= 20 && p < 30, "parity is a reserve sector on disk 3");
	CHECK(((d1 == 0 && d2 == 10) || (d1 == 10 && d2 == 0)) && td_par_check(&w.c) == 0, "the data sectors are members");
	CHECK(td_par_state(&w.c, p) == TD_LS_PARITY_BASE, "state of the parity sector");
	//moving a member to a disk of the same stripe is refused
	CHECK(!td_par_swap_ok(&w.c, 0, 15), "data to the disk of another data member: refused");
	CHECK(!td_par_swap_ok(&w.c, 0, 25), "data to the disk of the parity: refused");
	CHECK(!td_par_swap_ok(&w.c, p, 5), "parity to the disk of a data member: refused");
	//allowed: to a disk which the stripe doesn't use, within the same disk, members of the same stripe
	CHECK(td_par_swap_ok(&w.c, 0, 35), "data to an unused disk");
	CHECK(td_par_swap_ok(&w.c, 0, 5), "on the same disk");
	CHECK(td_par_swap_ok(&w.c, 0, p), "data and parity of the same stripe exchange their disks");
	CHECK(td_par_swap_ok(&w.c, 3, 13), "sectors without stripe");
	world_swap(&w, 0, p);
	CHECK(td_par_check(&w.c) == 0 && td_par_ldisk(&w.c, 0) == 3 && td_par_ldisk(&w.c, p) == 1, "exchange within the stripe keeps it valid");
	world_swap(&w, p, 35);
	CHECK(td_par_check(&w.c) == 0 && td_par_member_disk(&w.c, s, 2) == 4, "parity moved to disk 4");
	//free reserve and pending sectors are counted on the disk where they are
	td_par_mark_pending(&w.c, 1);
	CHECK(w.c.disk[0].pending == 1, "pending on disk 1");
	world_swap(&w, 1, 11);
	CHECK(w.c.disk[0].pending == 0 && w.c.disk[1].pending == 1 && td_par_check(&w.c) == 0, "pending moves with the sector");
	l = 26;
	CHECK(td_par_state(&w.c, l) == TD_LS_FREE && td_par_ldisk(&w.c, l) == 3, "a free reserve sector on disk 3");
	{
		uint64_t f3 = w.c.disk[2].free, f1 = w.c.disk[0].free;
		world_swap(&w, l, 7);
		CHECK(w.c.disk[2].free == f3 - 1 && w.c.disk[0].free == f1 + 1 && td_par_check(&w.c) == 0, "free reserve moves with the sector");
	}
	//random moves which are allowed never break the rule
	srand(5);
	for(i = 0; i < 10; ++i)td_par_mark_pending(&w.c, (uint64_t)rand() % 20);
	while(td_par_alloc_stripe(&w.c) != TD_PAR_NO_STRIPE)
		continue;
	{
		int bad = 0;
		for(i = 0; i < 20000; ++i)
		{
			uint64_t a = (uint64_t)rand() % 40, b = (uint64_t)rand() % 40;
			if(td_par_swap_ok(&w.c, a, b))
			{
				world_swap(&w, a, b);
				if(td_par_check(&w.c))bad++;
			}
		}
		CHECK(bad == 0, "allowed moves keep the members on different disks");
	}
	world_free(&w);
}
/** Builds a context with the same sector index, the data sectors of "from" are PENDING, the stripe table is copied **/
static void world_clone_table(struct world *to, const struct world *from)
{
	uint64_t l;
	memset(to, 0, sizeof(*to));
	to->c = from->c;
	to->idx = malloc(sizeof(struct sector_index) * from->c.nsectors);
	memcpy(to->idx, from->idx, sizeof(struct sector_index) * from->c.nsectors);
	to->c.idx = to->idx;
	to->c.members = malloc(sizeof(struct td_par_member) * from->c.width * (size_t)from->c.max_stripes);
	to->c.used = malloc(from->c.max_stripes);
	to->c.map = malloc(sizeof(struct td_par_ls) * from->c.nsectors);
	td_par_init(&to->c);
	for(l = 0; l < from->c.size_blocks; ++l)
	{
		uint8_t slot = from->c.map[l].slot;
		if(slot == TD_LS_PENDING || td_ls_is_data(slot))td_par_mark_pending(&to->c, l);
	}
	memcpy(to->c.members, from->c.members, sizeof(struct td_par_member) * from->c.width * (size_t)from->c.max_stripes);
}
static int world_same(const struct world *a, const struct world *b)
{
	unsigned int d;
	if(a->c.used_stripes != b->c.used_stripes)return 0;
	for(d = 0; d < a->c.ndisks; ++d)
		if(a->c.disk[d].free != b->c.disk[d].free || a->c.disk[d].pending != b->c.disk[d].pending)return 0;
	if(memcmp(a->c.map, b->c.map, sizeof(struct td_par_ls) * a->c.nsectors))return 0;
	return memcmp(a->c.used, b->c.used, a->c.max_stripes) == 0;
}
static void test_attach(void)
{
	unsigned int iter;
	srand(77);
	for(iter = 0; iter < 100; ++iter)
	{
		struct world a, b;
		struct td_par_bitmap bm;
		uint8_t bits[256];
		uint32_t blocks[6], s;
		uint64_t i;
		unsigned int n = 4 + (unsigned int)rand() % 3, d, parity = 1 + (unsigned int)rand() % 2, width = parity + 2 + (unsigned int)rand() % 3;
		if(width > n)width = n;
		for(d = 0; d < n; ++d)blocks[d] = 20 + (uint32_t)rand() % 60;
		world_init(&a, n, blocks, parity, width, 55, 5, 1);
		for(i = 0; i < a.c.size_blocks; ++i)
			if(rand() % 3 == 0)td_par_mark_pending(&a.c, i);
		//Protect a part of the data, the rest stays pending
		for(i = 0; i < a.c.max_stripes && rand() % 8; ++i)
			if(td_par_alloc_stripe(&a.c) == TD_PAR_NO_STRIPE)break;
		CHECK(td_par_check(&a.c) == 0, "source world is consistent");
		td_par_bm_init(&bm, bits, a.c.max_stripes, 1);
		//1. intact table: identical result, nothing dirty
		world_clone_table(&b, &a);
		CHECK(td_par_attach(&b.c, &bm) == 0, "intact table: nothing changed");
		CHECK(td_par_check(&b.c) == 0 && world_same(&a, &b) && td_par_bm_count(&bm) == 0, "intact table is taken over");
		world_free(&b);
		if(!a.c.used_stripes)
		{
			world_free(&a);
			continue;
		}
		s = 0;
		while(!a.c.used[s])s++;
		//2. a data sector was discarded in the meantime (it is FREE now)
		{
			struct world c2;
			unsigned int slot = 0, ndata = td_par_ndata(&a.c, s);
			uint64_t l;
			while(td_par_member_logical(&a.c, s, slot) == TD_PAR_NO_SECTOR)slot++;
			l = td_par_member_logical(&a.c, s, slot);
			world_clone_table(&c2, &a);
			td_par_set_free(&c2.c, l);
			td_par_bm_init(&bm, bits, c2.c.max_stripes, 1);
			td_par_attach(&c2.c, &bm);
			CHECK(td_par_check(&c2.c) == 0, "consistent after a discarded sector");
			if(ndata > 1)CHECK(td_par_bm_test(&bm, s) && c2.c.used[s], "stripe lost a member: dirty and kept");
			else CHECK(!c2.c.used[s], "stripe without data is released");
			world_free(&c2);
		}
		//3. the sector index changed (an old table): two members on the same disk
		{
			struct world c2;
			uint64_t l0 = TD_PAR_NO_SECTOR, l1 = TD_PAR_NO_SECTOR;
			unsigned int j;
			for(j = 0; j < a.c.width; ++j)
			{
				uint64_t l = td_par_member_logical(&a.c, s, j);
				if(l == TD_PAR_NO_SECTOR)continue;
				if(l0 == TD_PAR_NO_SECTOR)l0 = l;
				else if(l1 == TD_PAR_NO_SECTOR)l1 = l;
			}
			world_clone_table(&c2, &a);
			c2.idx[l1].disk = c2.idx[l0].disk;
			td_par_init(&c2.c);
			for(i = 0; i < a.c.size_blocks; ++i)
				if(a.c.map[i].slot == TD_LS_PENDING || td_ls_is_data(a.c.map[i].slot))td_par_mark_pending(&c2.c, i);
			memcpy(c2.c.members, a.c.members, sizeof(struct td_par_member) * a.c.width * (size_t)a.c.max_stripes);
			td_par_bm_init(&bm, bits, c2.c.max_stripes, 1);
			td_par_attach(&c2.c, &bm);
			CHECK(td_par_check(&c2.c) == 0, "two members on the same disk: the conflict is removed");
			CHECK(!c2.c.used[s] || td_par_bm_test(&bm, s), "the stripe is dirty or released");
			world_free(&c2);
		}
		//4. garbage in the table
		{
			struct world c2;
			world_clone_table(&c2, &a);
			td_par_m_set(td_par_member_at(&c2.c, s, 0), 999999999ull);
			td_par_m_set(td_par_member_at(&c2.c, c2.c.max_stripes - 1, 0), 0);	//data member which is not pending (maybe)
			td_par_m_set(td_par_member_at(&c2.c, c2.c.max_stripes - 1, 1), 0);	//the same sector twice
			td_par_m_set(td_par_member_at(&c2.c, c2.c.max_stripes - 1, a.c.width - 1), 1);	//parity member which is visible
			td_par_bm_init(&bm, bits, c2.c.max_stripes, 1);
			td_par_attach(&c2.c, &bm);
			CHECK(td_par_check(&c2.c) == 0, "garbage in the table is removed");
			world_free(&c2);
		}
		world_free(&a);
	}
}
static void test_chunk_members(void)
{
	struct td_par_member m;
	td_par_m_set(&m, 0);
	CHECK(td_par_m_get(&m) == 0 && (m.lo | m.hi) != 0, "logical sector 0 is not an empty member");
	td_par_m_set(&m, TD_PAR_NO_SECTOR);
	CHECK(td_par_m_get(&m) == TD_PAR_NO_SECTOR && m.lo == 0 && m.hi == 0, "an empty member is zero");
	td_par_m_set(&m, 0xFFFFFFFFFEull);
	CHECK(td_par_m_get(&m) == 0xFFFFFFFFFEull, "40 bit logical sectors");
	td_par_m_set(&m, 0x123456789Aull);
	CHECK(td_par_m_get(&m) == 0x123456789Aull && m.hi == 0x12, "byte order of a member");
}
/** Builds single block stripes, merges them and checks that everything stays consistent and parity sectors get free **/
static void test_merge(void)
{
	unsigned int iter;
	uint64_t total_merges = 0;
	srand(91);
	for(iter = 0; iter < 200; ++iter)
	{
		struct world w;
		uint32_t blocks[6], a, b, merges = 0, passes = 0, cursor = 0;
		uint64_t i, free_before = 0, free_after = 0, used_before;
		unsigned int n = 3 + (unsigned int)rand() % 4, d, parity = 1 + (unsigned int)rand() % 2;
		unsigned int width = parity + 1 + (unsigned int)rand() % (n - parity);
		bool wrapped;
		int bad = 0, left = 0;
		if(width > n)width = n;
		for(d = 0; d < n; ++d)blocks[d] = 20 + (uint32_t)rand() % 40;
		world_init(&w, n, blocks, parity, width, 40, 0, 1);
		//Data arrives disk by disk: every stripe gets data of one disk only
		for(d = 1; d <= n; ++d)
		{
			for(i = 0; i < w.c.size_blocks; ++i)
				if(td_par_ldisk(&w.c, i) == d && rand() % 2)td_par_mark_pending(&w.c, i);
			while(td_par_alloc_stripe(&w.c) != TD_PAR_NO_STRIPE);
		}
		used_before = w.c.used_stripes;
		for(d = 0; d < n; ++d)free_before += w.c.disk[d].free;
		CHECK(td_par_check(&w.c) == 0, "consistent before merging");
		while(passes < 3)
		{
			if(td_par_find_merge(&w.c, &cursor, 50, w.c.max_stripes, &a, &b, &wrapped))
			{
				uint64_t mv;
				unsigned int to;
				int r = td_par_merge_prepare(&w.c, &a, &b, &mv, &to);
				if(!td_par_can_merge_relaxed(&w.c, a, b))bad++;
				if(r != 0)continue;	//would need a relocation (see test_placement)
				if(!td_par_can_merge(&w.c, a, b))bad++;
				td_par_merge(&w.c, a, b);
				merges++;
				if(td_par_check(&w.c))bad++;
				passes = 0;
			}
			else if(wrapped)passes++;
		}
		for(d = 0; d < n; ++d)free_after += w.c.disk[d].free;
		CHECK(bad == 0, "merging keeps all invariants");
		CHECK(w.c.used_stripes == used_before - merges, "every merge releases a stripe");
		CHECK(free_after == free_before + (uint64_t)merges * parity, "every merge frees P parity sectors");
		for(a = 0; a < w.c.max_stripes; ++a)
			for(b = 0; b < w.c.max_stripes; ++b)
				if(td_par_ndata(&w.c, a) < td_par_k(&w.c) && td_par_can_merge(&w.c, a, b))left++;
		CHECK(left == 0, "nothing left to merge");
		total_merges += merges;
		world_free(&w);
	}
	printf("  info: %llu merges\n", (unsigned long long)total_merges);
	CHECK(total_merges > 1000, "single block stripes are merged");
}
static void test_discard(void)
{
	struct world w;
	uint32_t blocks[4] = {20, 20, 20, 20};
	uint32_t s;
	uint64_t f;
	world_init(&w, 4, blocks, 1, 4, 75, 0, 0);
	//visible 0..59 on disk 1-3, reserve 60..79 on disk 4
	td_par_mark_pending(&w.c, 3);
	td_par_mark_pending(&w.c, 24);
	td_par_mark_pending(&w.c, 45);
	f = w.c.disk[3].free;
	s = td_par_alloc_stripe(&w.c);
	CHECK(s == 0 && td_par_ndata(&w.c, s) == 3 && td_par_member_disk(&w.c, s, 3) == 4, "stripe with 3 data sectors, parity on disk 4");
	CHECK(w.c.disk[3].free == f - 1 && td_par_check(&w.c) == 0, "one reserve sector is used");
	CHECK(td_par_discard(&w.c, 3) == 0, "discard of a data sector: stripe is dirty");
	CHECK(td_par_check(&w.c) == 0, "check after discard");
	CHECK(td_par_discard(&w.c, 24) == 0, "second discard");
	CHECK(td_par_discard(&w.c, 45) == TD_PAR_NO_STRIPE, "last data sector: stripe is released");
	CHECK(w.c.used_stripes == 0 && w.c.disk[3].free == f, "no stripe left, the parity sector is free again");
	CHECK(td_par_check(&w.c) == 0, "check after release");
	CHECK(td_par_discard(&w.c, 7) == TD_PAR_NO_STRIPE, "discard of a free sector does nothing");
	CHECK(td_par_discard(&w.c, 70) == TD_PAR_NO_STRIPE && td_par_state(&w.c, 70) == TD_LS_FREE, "hidden sectors can't be discarded");
	CHECK(!td_par_mark_pending(&w.c, 65), "hidden sectors can't become pending");
	CHECK(td_par_mark_pending(&w.c, 7) && !td_par_mark_pending(&w.c, 7), "pending only once");
	td_par_mark_pending(&w.c, 27);
	s = td_par_alloc_stripe(&w.c);
	CHECK(s == 0, "the stripe number is reused");
	{
		unsigned int i;
		for(i = 0; i < 4; ++i)w.c.disk[i].usable = false;
	}
	td_par_mark_pending(&w.c, 8);
	CHECK(td_par_alloc_stripe(&w.c) == TD_PAR_NO_STRIPE, "no stripe on unusable disks");
	world_free(&w);
}
static void test_allocator_limits(void)
{
	struct world w;
	uint32_t blocks[4] = {10, 10, 10, 10};
	uint32_t s;
	uint64_t l;
	//P=2 with 3 disks and width 4: only 1 data sector per stripe
	world_init(&w, 3, blocks, 2, 4, 40, 0, 1);
	for(l = 0; l < w.c.size_blocks; ++l)td_par_mark_pending(&w.c, l);
	s = td_par_alloc_stripe(&w.c);
	CHECK(s != TD_PAR_NO_STRIPE, "stripe with 1 data sector and 2 parity sectors");
	CHECK(td_par_member_logical(&w.c, s, 1) == TD_PAR_NO_SECTOR && td_par_member_logical(&w.c, s, 0) != TD_PAR_NO_SECTOR, "the unused data slot is empty");
	CHECK(td_par_check(&w.c) == 0, "check");
	world_free(&w);
	//Parity count equals disk count: no stripe possible
	world_init(&w, 2, blocks, 2, 3, 50, 0, 1);
	td_par_mark_pending(&w.c, 0);
	CHECK(td_par_alloc_stripe(&w.c) == TD_PAR_NO_STRIPE, "not enough disks for the parity");
	world_free(&w);
	//Weights: the parity goes to the disk with the highest weight*free
	world_init(&w, 4, blocks, 1, 2, 25, 0, 1);
	w.c.disk[0].weight = 1;
	w.c.disk[1].weight = 1;
	w.c.disk[2].weight = 1000;
	w.c.disk[3].weight = 1;
	td_par_mark_pending(&w.c, 0);
	s = td_par_alloc_stripe(&w.c);
	CHECK(td_par_ldisk(&w.c, 0) == 3 || td_par_member_disk(&w.c, s, 1) == 3, "parity placement prefers the disk with the highest weight");
	world_free(&w);
	//The reserve is empty: nothing can be protected
	world_init(&w, 3, blocks, 1, 3, 100, 0, 1);
	td_par_mark_pending(&w.c, 0);
	CHECK(td_par_alloc_stripe(&w.c) == TD_PAR_NO_STRIPE && world_pending(&w) == 1, "no parity reserve: no stripe");
	world_free(&w);
}
/** When the parity reserve is used up, free sectors of the cache reserve become parity sectors **/
static void test_cache_as_parity(void)
{
	struct world w;
	uint32_t blocks[3] = {20, 20, 20};
	uint64_t l, cfree_before = 0, cfree_after = 0;
	uint32_t s, n = 0;
	unsigned int d;
	//visible 0..23 (disk 1 and 2), cache 24..41 (disk 2 and 3), parity reserve 42..59 (disk 3)
	world_init(&w, 3, blocks, 1, 3, 40, 30, 0);
	for(d = 0; d < 3; ++d)cfree_before += w.c.disk[d].cfree;
	CHECK(cfree_before == 18 && w.c.disk[2].free == 18, "18 cache sectors and 18 reserve sectors");
	for(l = 0; l < 20; ++l)td_par_mark_pending(&w.c, l);
	while((s = td_par_alloc_stripe(&w.c)) != TD_PAR_NO_STRIPE)n++;
	for(d = 0; d < 3; ++d)cfree_after += w.c.disk[d].cfree;
	CHECK(n == 20 && world_pending(&w) == 0, "all 20 sectors on disk 1 are protected");
	CHECK(w.c.disk[2].free == 0 && cfree_after == cfree_before - 2, "the reserve is used first, then 2 cache sectors");
	CHECK(td_par_check(&w.c) == 0, "check with parity in the cache");
	//the parity reserve is preferred as long as there is some
	td_par_discard(&w.c, 0);
	CHECK(td_par_check(&w.c) == 0, "check after releasing a stripe");
	{
		uint64_t c2 = 0;
		for(d = 0; d < 3; ++d)c2 += w.c.disk[d].cfree;
		CHECK(c2 + w.c.disk[2].free == cfree_after + 1, "the parity sector of the released stripe is free again");
	}
	//moving a free cache sector keeps the counters right
	{
		uint64_t c = 30;
		CHECK(td_par_state(&w.c, c) == TD_LS_FREE && td_par_is_cache(&w.c, c), "sector 30 is a free cache sector");
		world_swap(&w, c, 41);
		CHECK(td_par_check(&w.c) == 0, "counters after moving a cache sector");
	}
	CHECK(td_par_admit(&w.c, 1), "the free cache sectors count for the admission");
	world_free(&w);
}
static void test_xor(void)
{
	uint64_t a[8], b[8], c[8];
	uint8_t *pa = (uint8_t*)a, *pb = (uint8_t*)b, *pc = (uint8_t*)c;
	int i;
	for(i = 0; i < 64; ++i)
	{
		pa[i] = (uint8_t)rand();
		pb[i] = (uint8_t)rand();
		pc[i] = pa[i];
	}
	td_par_xor(pc, pb, 64);
	for(i = 0; i < 64; ++i)
		if(pc[i] != (pa[i] ^ pb[i]))break;
	CHECK(i == 64, "td_par_xor");
}
/* --------------------------------------------------------------- placement */
/** Merges one pair of stripes (with moving members if needed, like the kernel). Returns true if a pair was merged **/
static int sim_merge_one(struct world *w)
{
	uint32_t a, b;
	bool wrapped = false;
	unsigned int guard;
	for(guard = 0; guard < 8; ++guard)
	{
		uint64_t move;
		unsigned int to, steps = 0;
		int r;
		if(!td_par_find_merge(&w->c, &w->merge_cursor, 1024, 64, &a, &b, &wrapped))
		{
			if(!wrapped)continue;
			return 0;
		}
		while((r = td_par_merge_prepare(&w->c, &a, &b, &move, &to)) == 1 && steps++ <= w->c.width)
		{
			uint64_t x = td_par_find_nonmember(&w->c, to);
			if(x == TD_PAR_NO_SECTOR || !td_par_swap_ok(&w->c, move, x))break;
			world_swap(w, move, x);
		}
		if(r == 0)
		{
			td_par_merge(&w->c, a, b);
			return 1;
		}
	}
	return 0;
}
/** Background work of the simulation (like td_par_work): builds stripes, moves reserve if needed, merges. Returns true if something changed **/
static int sim_par_work(struct world *w, unsigned int budget)
{
	unsigned int n;
	int changed = 0;
	for(n = 0; n < budget; ++n)
	{
		uint64_t x, r;
		if(td_par_alloc_stripe(&w->c) != TD_PAR_NO_STRIPE)
		{
			changed = 1;
			continue;
		}
		if(world_pending(w) && td_par_rebalance_pick(&w->c, &x, &r))
		{
			world_swap(w, x, r);
			changed = 1;
			continue;
		}
		break;
	}
	for(n = 0; n < budget / 4 + 1; ++n)
	{
		if(!sim_merge_one(w))break;
		changed = 1;
	}
	return changed;
}
/**
  * Writes all visible sectors in order (like copying files onto an empty
  * tDisk) with admission control, spreading and the background work every
  * "every" writes. Returns the amount of refused writes (ENOSPC); *left
  * gets the amount of pending sectors after all work is done.
 **/
static uint64_t sim_fill(struct world *w, unsigned int every, uint64_t *left)
{
	uint64_t l, refused = 0;
	for(l = 0; l < w->c.size_blocks; ++l)
	{
		uint64_t x;
		int tries = 0;
		if(!td_par_admit(&w->c, 1))
		{
			//Like the kernel: the work is only tried again if something changed since it didn't help the last time
			uint64_t sig = (td_par_free_total(&w->c) << 40) ^ (td_par_pending_total(&w->c) << 20) ^ w->c.used_stripes;
			if(sig != w->full_sig)
			{
				while(!td_par_admit(&w->c, 1) && tries++ < 1000)
					if(!sim_par_work(w, 64))break;
				if(!td_par_admit(&w->c, 1))w->full_sig = (td_par_free_total(&w->c) << 40) ^ (td_par_pending_total(&w->c) << 20) ^ w->c.used_stripes;
			}
		}
		if(!td_par_admit(&w->c, 1))
		{
			refused++;
			continue;
		}
		x = td_par_spread_pick(&w->c, l, 1);
		if(x != TD_PAR_NO_SECTOR)world_swap(w, l, x);
		td_par_mark_pending(&w->c, l);
		w->idx[l].access = 1;	//used
		if(every && l % every == 0)sim_par_work(w, 8);
	}
	while(sim_par_work(w, 1000))
		continue;
	*left = world_pending(w);
	return refused;
}
static void test_placement(void)
{
	struct {
		unsigned int n;
		uint32_t blocks[6];
		unsigned int parity, width;
	} cfg[] = {
		{3, {600, 600, 600}, 1, 3},
		{4, {200, 400, 800, 1600}, 1, 4},
		{4, {200, 400, 800, 1600}, 2, 4},
		{5, {500, 500, 500, 500, 500}, 2, 5},
		{6, {300, 900, 300, 900, 300, 900}, 1, 6},
		{2, {700, 700}, 1, 2},
		{3, {100, 1000, 1000}, 1, 3},
	};
	unsigned int i, every;
	srand(101);
	for(i = 0; i < sizeof(cfg) / sizeof(cfg[0]); ++i)
		for(every = 0; every <= 50; every += 50)
		{
			struct world w;
			uint64_t cap[6], total = 0, usable, refused, left;
			unsigned int d, wd = cfg[i].width, visible;
			char msg[160];
			for(d = 0; d < cfg[i].n; ++d)
			{
				cap[d] = cfg[i].blocks[d] - cfg[i].blocks[d] / 10;	//10% cache reserve
				total += cfg[i].blocks[d];
			}
			usable = td_par_usable(cap, cfg[i].n, cfg[i].parity, cfg[i].width, NULL);
			//visible: usable minus 5% headroom
			visible = (unsigned int)(usable * 95 / 100 * 100 / total);
			world_init(&w, cfg[i].n, cfg[i].blocks, cfg[i].parity, wd, visible, 10, 0);
			refused = sim_fill(&w, every, &left);
			snprintf(msg, sizeof(msg), "config %u (work every %u writes): at most 1%% of the writes refused with 5%% headroom (%llu of %llu refused)", i, every, (unsigned long long)refused, (unsigned long long)w.c.size_blocks);
			CHECK(refused * 100 <= w.c.size_blocks, msg);
			if(refused)printf("  info: config %u (work every %u writes): %llu of %llu writes refused at the end\n", i, every, (unsigned long long)refused, (unsigned long long)w.c.size_blocks);
			snprintf(msg, sizeof(msg), "config %u (work every %u writes): all data protected (%llu pending)", i, every, (unsigned long long)left);
			CHECK(left == 0, msg);
			CHECK(td_par_check(&w.c) == 0, "invariants after filling");
			world_free(&w);
		}
	//Without headroom and with more visible sectors than the parity allows: writes may be refused,
	//but everything which was accepted is protected
	for(i = 0; i < sizeof(cfg) / sizeof(cfg[0]); ++i)
	{
		struct world w;
		uint64_t refused, left;
		char msg[160];
		world_init(&w, cfg[i].n, cfg[i].blocks, cfg[i].parity, cfg[i].width, 80, 0, 1);
		refused = sim_fill(&w, 20, &left);
		snprintf(msg, sizeof(msg), "config %u, too many visible sectors: %llu writes refused, everything accepted is protected (%llu pending)", i, (unsigned long long)refused, (unsigned long long)left);
		CHECK(refused > 0 && left == 0, msg);
		CHECK(td_par_check(&w.c) == 0, "invariants after filling too much");
		world_free(&w);
	}
}
static void test_spread(void)
{
	struct world w;
	uint32_t blocks[3] = {100, 100, 100};
	uint64_t l, x;
	world_init(&w, 3, blocks, 1, 3, 60, 0, 0);
	//sectors 0..99 on disk 1, 100..179 on disk 2 (visible), the rest is the reserve
	td_par_mark_pending(&w.c, 0);
	w.idx[0].access = 1;
	x = td_par_spread_pick(&w.c, 1, 1);
	CHECK(x != TD_PAR_NO_SECTOR && td_par_ldisk(&w.c, x) == 2 && td_par_is_empty(&w.c, x), "new data on disk 1 goes to the empty disk 2");
	CHECK(td_par_spread_pick(&w.c, 100, 1) == TD_PAR_NO_SECTOR, "disk 2 has fewer pending sectors: nothing to do");
	CHECK(td_par_spread_pick(&w.c, 1, 2) == TD_PAR_NO_SECTOR, "the slack is respected");
	//disk 2 without empty sectors: nothing to spread
	for(l = 100; l < 180; ++l)w.idx[l].access = 1;
	x = td_par_spread_pick(&w.c, 1, 1);
	CHECK(x != TD_PAR_NO_SECTOR && x >= 180 && td_par_ldisk(&w.c, x) != 1 && td_par_state(&w.c, x) == TD_LS_FREE, "no empty visible sector: a hidden free sector is taken");
	CHECK(!td_par_is_empty(&w.c, 0) && !td_par_is_empty(&w.c, 200), "pending and hidden sectors are not empty");
	CHECK(td_par_admit(&w.c, 100) && !td_par_admit(&w.c, 120), "admission: free reserve for every pending sector");
	world_free(&w);
}
int main(void)
{
	test_capacity();
	test_capacity_mixed();
	test_format();
	test_chunks();
	test_chunk_members();
	test_bitmap();
	test_gf();
	test_xor_and_rs();
	test_locate();
	test_allocator_random();
	test_allocator_protects_all();
	test_swap_ok();
	test_attach();
	test_merge();
	test_discard();
	test_allocator_limits();
	test_xor();
	test_cache_as_parity();
	test_spread();
	test_placement();
	return unit_result("test_parity");
}
