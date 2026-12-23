/**
  *
  * tDisk Driver
  * Parity: pure helpers (capacity, stripe allocator, dirty bitmap and a
  * reference implementation of the parity math).
  *
  * Model: the parity is attached to logical sectors. A stripe has up to
  * K = width - P data sectors and P parity sectors. The parity sectors are
  * hidden logical sectors (the parity reserve behind the visible sectors
  * and the cache reserve), so the sector index manages where they are
  * stored like for every other sector. All members of a stripe must be
  * stored on different disks. Data slots are 0..K-1, parity slot j is
  * member K+j. Empty data slots count as zero blocks for the parity.
  *
  * The optimizer can move members to other disks without touching the
  * parity (the content of a sector doesn't change when it is moved), as
  * long as the members of a stripe stay on different disks
  * (td_par_swap_ok).
  *
  * Every logical sector has one of these states:
  *  - FREE: no data (not written yet, cache reserve, free parity reserve)
  *  - PENDING: a visible sector with data which is not part of a stripe yet
  *  - DATA(stripe, slot), PARITY(stripe, slot)
  * The allocator (td_par_alloc_stripe) builds stripes lazily: it combines
  * pending sectors of different disks into a stripe and takes the parity
  * sectors from FREE sectors of the parity reserve on other disks.
  *
  * This header has no kernel dependencies so it can be unit tested in
  * userspace (see tests/unit). The kernel module uses the raid6 library
  * for the fast parity math; the functions td_par_gen / td_par_recover
  * are a simple reference implementation to test against.
  *
 **/
#ifndef TDISK_PARITY_H
#define TDISK_PARITY_H
#include "tdisk_sector.h"
#ifdef __KERNEL__
#include <linux/types.h>
#include <linux/string.h>
#else
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#endif
/** Maximum amount of parity blocks per stripe supported by the format **/
#define TD_PAR_MAX_PARITY 6
/** Maximum stripe width (data + parity) **/
#define TD_PAR_MAX_WIDTH 32
/** Maximum amount of disks (disk index is 1-based, u8) **/
#define TD_PAR_MAX_DISKS 255
/** Returned instead of a stripe number if there is none **/
#define TD_PAR_NO_STRIPE 0xFFFFFFFFu

/* ---------------------------------------------------------------------
 * On-disk format 3: parity part of the disk header and the layout of the
 * header area (header, sector indices, stripe table, dirty bitmap)
 * ------------------------------------------------------------------ */
/** Format version which is written to the header (format 2 has no parity, its header contains zeros here) **/
#define TD_PAR_FORMAT 3
/** Device states (td_par_hdr.state) **/
#define TD_PAR_DEV_OK 0
#define TD_PAR_DEV_FAILED 1
#define TD_PAR_DEV_MISSING 2
/** The dirty bitmap has at most this amount of groups (bits): 64 KiB **/
#define TD_PAR_MAX_GROUPS (1u << 19)
/**
  * The parity part of the disk header (21 bytes, it replaces the
  * placeholder of format 2).
  *  - format: 0 = format 2 (no parity), 3 = this format
  *  - parity: P, 0 = no parity
  *  - width: maximum stripe width (data + parity), 0 if P = 0
  *  - state: TD_PAR_DEV_* of this disk
  *  - generation: counts the assemblies of the tDisk. If the disks differ
  *    the one with the highest valid generation is right.
  *  - crc: CRC32 (td_crc32 with seed 0) of the whole header (128 bytes)
  *    while this field is 0
  *  - max_stripes: size of the stripe table (entries)
  *  - table_crc: reserved (0). The chunks of the stripe table have their own checksum
  *  - group_shift: log2 of the amount of stripes per bit of the dirty bitmap
 **/
struct __attribute__((packed)) td_par_hdr
{
	uint8_t format;
	uint8_t parity;
	uint8_t width;
	uint8_t state;
	uint32_t generation;
	uint32_t crc;
	uint32_t max_stripes;
	uint32_t table_crc;
	uint8_t group_shift;
}; //end struct td_par_hdr
/**
  * CRC32 (same as crc32_le of the kernel: reflected, polynomial
  * 0xEDB88320, no inversion of seed or result).
 **/
static inline uint32_t td_crc32(uint32_t crc, const void *buf, size_t len)
{
	#ifdef __KERNEL__
	return crc32_le(crc, buf, len);
	#else
	const uint8_t *p = (const uint8_t*)buf;
	unsigned int i;
	while(len--)
	{
		crc ^= *p++;
		for(i = 0; i < 8; ++i)crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320u : 0);
	}
	return crc;
	#endif
}
/** Size of the chunks of the stripe table and of the bitmap I/O (they are written and checked in one piece) **/
#define TD_PAR_CHUNK 4096u
/**
  * Layout of the header area at the beginning of every disk:
  *   [header + padding up to index_off][sector indices]
  *   [stripe table: chunks of 4 KiB, 4096 aligned][dirty bitmap, 4096 aligned]
  * The stripe table holds max_stripes * width members (5 bytes each). It
  * is split into chunks: every chunk starts with a CRC32 of the other
  * bytes and holds the members of td_par_spc(width) stripes. So a chunk
  * can be written on its own and a damaged chunk only loses its stripes.
  * The table is sized from the amount of logical sectors: stripes of
  * the full width plus 25% for stripes with fewer data blocks. If the table
  * is full no new stripes are built, the data stays pending (unprotected).
 **/
struct td_par_layout
{
	uint64_t table_off;
	uint64_t table_bytes;
	uint32_t table_chunks;
	uint32_t spc;
	uint64_t bitmap_off;
	/** Bytes of the bitmap which are used, and the size of the region (multiple of TD_PAR_CHUNK) **/
	uint64_t bitmap_bytes;
	uint64_t bitmap_alloc;
	uint64_t total_bytes;
	uint32_t max_stripes;
	uint8_t group_shift;
}; //end struct td_par_layout
/** Amount of stripes in one chunk of the stripe table **/
static inline uint32_t td_par_spc(unsigned int width)
{
	return width ? (TD_PAR_CHUNK - 4) / (width * 5) : 0;
}
/** Size of the stripe table (entries) for the given amount of logical sectors **/
static inline uint32_t td_par_stripe_cap(uint64_t max_sectors, unsigned int width)
{
	uint64_t cap;
	if(!width)return 0;
	cap = max_sectors / width + max_sectors / ((uint64_t)width * 4) + 16;
	return cap > 0xFFFFFFF0ull ? 0xFFFFFFF0u : (uint32_t)cap;
}
static inline uint8_t td_par_group_shift(uint32_t stripes)
{
	uint8_t shift = 0;
	while(((uint64_t)stripes + ((1ull << shift) - 1)) >> shift > TD_PAR_MAX_GROUPS)shift++;
	return shift;
}
static inline void td_par_layout(struct td_par_layout *l, uint64_t index_off, uint64_t max_sectors, uint64_t index_size, unsigned int width)
{
	uint64_t groups;
	memset(l, 0, sizeof(*l));
	l->total_bytes = index_off + max_sectors * index_size;
	if(!width)return;
	l->max_stripes = td_par_stripe_cap(max_sectors, width);
	l->group_shift = td_par_group_shift(l->max_stripes);
	l->spc = td_par_spc(width);
	l->table_chunks = (uint32_t)(((uint64_t)l->max_stripes + l->spc - 1) / l->spc);
	l->table_off = (l->total_bytes + TD_PAR_CHUNK - 1) / TD_PAR_CHUNK * TD_PAR_CHUNK;
	l->table_bytes = (uint64_t)l->table_chunks * TD_PAR_CHUNK;
	l->bitmap_off = l->table_off + l->table_bytes;
	groups = ((uint64_t)l->max_stripes + (1ull << l->group_shift) - 1) >> l->group_shift;
	l->bitmap_bytes = (groups + 7) / 8;
	l->bitmap_alloc = (l->bitmap_bytes + TD_PAR_CHUNK - 1) / TD_PAR_CHUNK * TD_PAR_CHUNK;
	l->total_bytes = l->bitmap_off + l->bitmap_alloc;
}
/** Blocks needed for the header area (like td_header_blocks, with parity regions) **/
static inline uint64_t td_par_header_blocks(uint64_t index_off, uint64_t max_sectors, uint64_t index_size, unsigned int width, uint64_t blocksize)
{
	struct td_par_layout l;
	td_par_layout(&l, index_off, max_sectors, index_size, width);
	return (l.total_bytes + blocksize - 1) / blocksize;
}
/** Amount of logical sectors which fit into the given amount of header blocks (inverse of td_par_header_blocks) **/
static inline uint64_t td_par_max_sectors_for_header(uint64_t header_blocks, uint64_t index_off, uint64_t index_size, unsigned int width, uint64_t blocksize)
{
	uint64_t bytes = header_blocks * blocksize;
	uint64_t lo = 0, hi;
	struct td_par_layout l;
	if(bytes < index_off)return 0;
	hi = (bytes - index_off) / index_size;
	while(lo < hi)
	{
		uint64_t mid = lo + (hi - lo + 1) / 2;
		td_par_layout(&l, index_off, mid, index_size, width);
		if(l.total_bytes <= bytes)lo = mid;
		else hi = mid - 1;
	}
	return lo;
}

/* ---------------------------------------------------------------------
 * Capacity
 * ------------------------------------------------------------------ */
/**
  * Returns the highest amount S of stripes of the width w, for which
  * every stripe has at most one block on each disk.
  * c[0..n-1] is the amount of usable blocks per disk.
  * Condition: sum over all disks of min(c_d, S) >= w * S. The left side
  * minus the right side is concave in S and 0 for S = 0, so the valid S
  * form a range [0, Smax] and the maximum can be found by binary search.
 **/
static inline uint64_t td_par_max_stripes(const uint64_t *c, unsigned int n, unsigned int w)
{
	uint64_t lo = 0, hi = 0, total = 0;
	unsigned int d;
	if(w == 0 || n < w)return 0;
	for(d = 0; d < n; ++d)total += c[d];
	hi = total / w;
	while(lo < hi)
	{
		uint64_t mid = lo + (hi - lo + 1) / 2;
		uint64_t sum = 0;
		for(d = 0; d < n; ++d)sum += c[d] < mid ? c[d] : mid;
		if(sum >= (uint64_t)w * mid)lo = mid;
		else hi = mid - 1;
	}
	return lo;
}
/** Sum over all disks of min(c_d, s): the blocks which S stripes can use at most (one per disk and stripe) **/
static inline uint64_t td_par_cap_sum(const uint64_t *c, unsigned int n, uint64_t s)
{
	uint64_t sum = 0;
	unsigned int d;
	for(d = 0; d < n; ++d)sum += c[d] < s ? c[d] : s;
	return sum;
}
/** Data blocks of S stripes with P parity blocks each and at most max_width blocks per stripe **/
static inline uint64_t td_par_cap_data(const uint64_t *c, unsigned int n, unsigned int parity, unsigned int max_width, uint64_t s)
{
	uint64_t blocks = td_par_cap_sum(c, n, s);
	if(blocks > (uint64_t)max_width * s)blocks = (uint64_t)max_width * s;
	return blocks - (uint64_t)parity * s;
}
/**
  * Returns the amount of blocks which can be used for data with the given
  * parity count P and a maximum stripe width max_width. The stripes may
  * have different widths (between P + 1 and max_width), e.g. 2 x 1 GB +
  * 100 MB: 100 MB of stripes over all three disks, 900 MB over two.
  * With S stripes every disk has at most min(c_d, S) blocks in them, so
  * the data capacity is min(sum(min(c_d, S)), max_width * S) - P * S as
  * long as every stripe gets P + 1 blocks: sum(min(c_d, S)) >= (P+1) * S.
  * This is reachable: the blocks of every disk are distributed round robin
  * over the stripes, no stripe gets two blocks of a disk because no disk
  * has more than S blocks. The capacity is concave in S, so its maximum is
  * found by binary search. The amount of stripes is stored in *stripes_out.
 **/
static inline uint64_t td_par_usable(const uint64_t *c, unsigned int n, unsigned int parity, unsigned int max_width, uint64_t *stripes_out)
{
	uint64_t lo = 0, hi;
	if(max_width > n)max_width = n;
	if(stripes_out)*stripes_out = 0;
	if(max_width <= parity)return 0;
	//The largest amount of stripes which can have P + 1 blocks each
	hi = td_par_max_stripes(c, n, parity + 1);
	//The largest S at which adding a stripe still increases the capacity
	while(lo < hi)
	{
		uint64_t mid = lo + (hi - lo) / 2;
		if(td_par_cap_data(c, n, parity, max_width, mid + 1) > td_par_cap_data(c, n, parity, max_width, mid))lo = mid + 1;
		else hi = mid;
	}
	if(stripes_out)*stripes_out = lo;
	return td_par_cap_data(c, n, parity, max_width, lo);
}

/* ---------------------------------------------------------------------
 * Dirty bitmap (write intent). One bit per group of stripes.
 * ------------------------------------------------------------------ */
struct td_par_bitmap
{
	uint8_t *bits;
	/** Amount of groups (bits) **/
	uint32_t groups;
	/** Stripes per group **/
	uint32_t group_size;
}; //end struct td_par_bitmap
/** Bytes needed for the given amount of stripes **/
static inline uint32_t td_par_bm_bytes(uint32_t stripes, uint32_t group_size)
{
	uint32_t groups = (stripes + group_size - 1) / group_size;
	return (groups + 7) / 8;
}
static inline void td_par_bm_init(struct td_par_bitmap *bm, uint8_t *bits, uint32_t stripes, uint32_t group_size)
{
	bm->bits = bits;
	bm->group_size = group_size;
	bm->groups = (stripes + group_size - 1) / group_size;
	memset(bits, 0, td_par_bm_bytes(stripes, group_size));
}
/** Returns true if the bit was newly set (it needs to be written to disk before the data) **/
static inline bool td_par_bm_set(struct td_par_bitmap *bm, uint32_t stripe)
{
	uint32_t g = stripe / bm->group_size;
	uint8_t mask = (uint8_t)(1u << (g & 7));
	bool was = bm->bits[g >> 3] & mask;
	bm->bits[g >> 3] |= mask;
	return !was;
}
static inline bool td_par_bm_test(const struct td_par_bitmap *bm, uint32_t stripe)
{
	uint32_t g = stripe / bm->group_size;
	return bm->bits[g >> 3] & (1u << (g & 7));
}
static inline void td_par_bm_clear_group(struct td_par_bitmap *bm, uint32_t group)
{
	bm->bits[group >> 3] &= (uint8_t)~(1u << (group & 7));
}
/** Returns the next dirty group >= from, or bm->groups if there is none **/
static inline uint32_t td_par_bm_next(const struct td_par_bitmap *bm, uint32_t from)
{
	while(from < bm->groups)
	{
		if(!(from & 7) && !bm->bits[from >> 3])
		{
			from += 8;
			continue;
		}
		if(bm->bits[from >> 3] & (1u << (from & 7)))return from;
		from++;
	}
	return bm->groups;
}
static inline uint32_t td_par_bm_count(const struct td_par_bitmap *bm)
{
	uint32_t g, n = 0;
	for(g = td_par_bm_next(bm, 0); g < bm->groups; g = td_par_bm_next(bm, g + 1))n++;
	return n;
}

/* ---------------------------------------------------------------------
 * Reference parity math: P = xor of the data, Q = sum of g^slot * data
 * in GF(2^8) with the polynomial 0x11d and g = 2 (like the Linux raid6).
 * Positions in td_par_recover: 0..k-1 = data, k = P, k+1 = Q.
 * ------------------------------------------------------------------ */
static inline uint8_t td_gf_mul(uint8_t a, uint8_t b)
{
	uint8_t r = 0;
	while(b)
	{
		if(b & 1)r ^= a;
		a = (uint8_t)((a << 1) ^ ((a & 0x80) ? 0x1d : 0));
		b >>= 1;
	}
	return r;
}
static inline uint8_t td_gf_pow2(unsigned int e)
{
	uint8_t r = 1;
	e %= 255;
	while(e--)r = td_gf_mul(r, 2);
	return r;
}
static inline uint8_t td_gf_inv(uint8_t a)
{
	uint8_t r = 1;
	unsigned int e;
	for(e = 0; e < 254; ++e)r = td_gf_mul(r, a);	//a^254
	return r;
}
/**
  * Calculates P (and Q if not NULL). data[i] == NULL is a zero block.
 **/
static inline void td_par_gen(uint8_t *const *data, unsigned int k, size_t len, uint8_t *p, uint8_t *q)
{
	size_t i;
	unsigned int s;
	memset(p, 0, len);
	if(q)memset(q, 0, len);
	for(s = 0; s < k; ++s)
	{
		uint8_t m = td_gf_pow2(s);
		if(!data[s])continue;
		for(i = 0; i < len; ++i)
		{
			p[i] ^= data[s][i];
			if(q)q[i] ^= td_gf_mul(data[s][i], m);
		}
	}
}
/**
  * Reconstructs up to 2 missing blocks (positions, see above) in place.
  * The buffers of the missing blocks are overwritten. data[i] must not be
  * NULL for a missing data block. Returns 0 on success, -1 if it is not
  * possible (more than P blocks missing, Q needed but not given).
  * q == NULL means P = 1.
 **/
static inline int td_par_recover(uint8_t **data, unsigned int k, size_t len, uint8_t *p, uint8_t *q, const unsigned int *missing, unsigned int nmissing)
{
	unsigned int md[2], nd = 0, i;
	bool lost_p = false, lost_q = false;
	size_t j;
	if(nmissing > (q ? 2u : 1u))return -1;
	for(i = 0; i < nmissing; ++i)
	{
		if(missing[i] < k)
		{
			if(nd >= 2)return -1;
			md[nd++] = missing[i];
		}
		else if(missing[i] == k)lost_p = true;
		else if(missing[i] == k + 1 && q)lost_q = true;
		else return -1;
	}
	if(nd == 0)
	{
		//only parity lost: recalculate. The data blocks are intact
		if(lost_p || lost_q)td_par_gen(data, k, len, p, q);
		return 0;
	}
	if(nd == 1 && !lost_p)
	{
		//x = P ^ (all other data)
		unsigned int x = md[0];
		memcpy(data[x], p, len);
		for(i = 0; i < k; ++i)
		{
			if(i == x || !data[i])continue;
			for(j = 0; j < len; ++j)data[x][j] ^= data[i][j];
		}
		if(lost_q)td_par_gen(data, k, len, p, q);
		return 0;
	}
	if(nd == 1 && lost_p && !lost_q && q)
	{
		//x from Q: x = (Q ^ Q') * g^-x where Q' is Q without x
		unsigned int x = md[0];
		uint8_t inv = td_gf_inv(td_gf_pow2(x));
		memset(data[x], 0, len);
		for(i = 0; i < k; ++i)
		{
			uint8_t m;
			if(i == x || !data[i])continue;
			m = td_gf_pow2(i);
			for(j = 0; j < len; ++j)data[x][j] ^= td_gf_mul(data[i][j], m);
		}
		for(j = 0; j < len; ++j)data[x][j] = td_gf_mul((uint8_t)(data[x][j] ^ q[j]), inv);
		//recalculate P
		td_par_gen(data, k, len, p, NULL);
		return 0;
	}
	if(nd == 2 && !lost_p && !lost_q && q)
	{
		unsigned int x = md[0], y = md[1];
		uint8_t gx, gy, den_inv;
		if(x == y)return -1;
		gx = td_gf_pow2(x);
		gy = td_gf_pow2(y);
		den_inv = td_gf_inv((uint8_t)(gx ^ gy));
		memset(data[x], 0, len);
		memset(data[y], 0, len);
		for(j = 0; j < len; ++j)
		{
			uint8_t pxy = p[j], qxy = q[j];
			for(i = 0; i < k; ++i)
			{
				if(i == x || i == y || !data[i])continue;
				pxy ^= data[i][j];
				qxy ^= td_gf_mul(data[i][j], td_gf_pow2(i));
			}
			//Dx ^ Dy = pxy, gx Dx ^ gy Dy = qxy
			data[x][j] = td_gf_mul((uint8_t)(qxy ^ td_gf_mul(gy, pxy)), den_inv);
			data[y][j] = (uint8_t)(pxy ^ data[x][j]);
		}
		return 0;
	}
	return -1;
}
/**
  * Scrub with P = 2: finds the one wrong block. Returns the position
  * (see above), -1 if everything is consistent, -2 if the error can not
  * be located (more than one block is wrong).
 **/
static inline int td_par_locate(uint8_t *const *data, unsigned int k, size_t len, const uint8_t *p, const uint8_t *q)
{
	size_t j, first = len;
	unsigned int x = 0;
	uint8_t ratio = 0;
	bool have = false;
	bool p_bad = false, q_bad = false;
	for(j = 0; j < len; ++j)
	{
		uint8_t sp = p[j], sq = q[j];
		unsigned int i;
		for(i = 0; i < k; ++i)
		{
			if(!data[i])continue;
			sp ^= data[i][j];
			sq ^= td_gf_mul(data[i][j], td_gf_pow2(i));
		}
		if(!sp && !sq)continue;
		if(first == len)first = j;
		if(!sp)
		{
			if(have)return -2;
			q_bad = true;
		}
		else if(!sq)
		{
			if(have)return -2;
			p_bad = true;
		}
		else
		{
			//data x is wrong: sq / sp = g^x
			uint8_t r = td_gf_mul(sq, td_gf_inv(sp));
			if(!have)ratio = r;
			else if(ratio != r)return -2;
			have = true;
		}
	}
	if(first == len)return -1;
	if(have)
	{
		if(p_bad || q_bad)return -2;
		for(x = 0; x < k; ++x)
			if(td_gf_pow2(x) == ratio)return (int)x;
		return -2;
	}
	if(p_bad && q_bad)return -2;
	return p_bad ? (int)k : (int)k + 1;
}

/* ---------------------------------------------------------------------
 * Stripes over logical sectors and the stripe allocator
 * ------------------------------------------------------------------ */
/**
  * State of a logical sector (td_par_ls.slot):
  *  0x00..0x7F data slot, 0x80+j parity slot j, TD_LS_* otherwise.
  * stripe is only valid for data and parity sectors.
 **/
#define TD_LS_FREE 0xF0
#define TD_LS_PENDING 0xF2
#define TD_LS_PARITY_BASE 0x80
/** Returned instead of a logical sector if there is none **/
#define TD_PAR_NO_SECTOR 0xFFFFFFFFFFFFFFFFull
struct __attribute__((packed)) td_par_ls
{
	uint32_t stripe;
	uint8_t slot;
}; //end struct td_par_ls
/**
  * A member of a stripe: logical sector + 1 in 40 bits (0 = empty slot)
 **/
struct __attribute__((packed)) td_par_member
{
	uint32_t lo;
	uint8_t hi;
}; //end struct td_par_member
static inline bool td_ls_is_data(uint8_t slot) { return slot < TD_LS_PARITY_BASE; }
static inline bool td_ls_is_parity(uint8_t slot) { return slot >= TD_LS_PARITY_BASE && slot < TD_LS_PARITY_BASE + TD_PAR_MAX_PARITY; }
static inline bool td_ls_is_member(uint8_t slot) { return td_ls_is_data(slot) || td_ls_is_parity(slot); }
/** Returns the logical sector of the member or TD_PAR_NO_SECTOR if the slot is empty **/
static inline uint64_t td_par_m_get(const struct td_par_member *m)
{
	uint64_t v = ((uint64_t)m->hi << 32) | m->lo;
	return v ? v - 1 : TD_PAR_NO_SECTOR;
}
/** Sets the logical sector of the member (TD_PAR_NO_SECTOR = empty) **/
static inline void td_par_m_set(struct td_par_member *m, uint64_t logical)
{
	uint64_t v = logical == TD_PAR_NO_SECTOR ? 0 : logical + 1;
	m->lo = (uint32_t)v;
	m->hi = (uint8_t)(v >> 32);
}
struct td_par_disk
{
	/** Pending sectors, free sectors of the parity reserve and free sectors of the cache reserve whose block is on this disk **/
	uint64_t pending;
	uint64_t free;
	uint64_t cfree;
	/** Search positions: no pending / free reserve sector of this disk before them **/
	uint64_t cur_pending;
	uint64_t cur_free;
	/** No empty visible sector of this disk before it (see td_par_find_empty) **/
	uint64_t cur_empty;
	/** No free sector of the cache reserve of this disk before it **/
	uint64_t cur_cache;
	/** Placement of parity: higher = more preferred. Set by the caller **/
	uint32_t weight;
	/** false for failed / missing disks, they take no new members **/
	bool usable;
}; //end struct td_par_disk
/**
  * The parity state. The logical sectors are split into:
  *  - [0, size_blocks): visible sectors. They are protected once they
  *    contain data (PENDING, then DATA)
  *  - [size_blocks, reserve_start): cache reserve. Its FREE sectors only
  *    become PARITY sectors if there is no free sector of the parity
  *    reserve (on the disks which are possible for a stripe), the cache gets
  *    smaller then
  *  - [reserve_start, nsectors): reserve for the parity. FREE sectors of
  *    this range become PARITY sectors
  * Where a sector is stored (disk) is taken from the sector index idx. The
  * rule "all members of a stripe are on different disks" refers to it, so
  * the placement of a member may only change if the rule still holds
  * (td_par_swap_ok). The content of a sector doesn't change when it is
  * moved, so the parity stays valid.
 **/
struct td_par_ctx
{
	unsigned int ndisks;
	unsigned int parity;	//P
	unsigned int width;	//K + P
	/** Sector index (where every logical sector is stored). Set by the caller **/
	const struct sector_index *idx;
	uint64_t nsectors;
	uint64_t size_blocks;
	uint64_t reserve_start;
	/** State of every logical sector (nsectors entries). Set by the caller **/
	struct td_par_ls *map;
	struct td_par_disk disk[TD_PAR_MAX_DISKS];
	/** width members per stripe. Set by the caller **/
	struct td_par_member *members;
	/** 1 = stripe is in use. Set by the caller, max_stripes entries **/
	uint8_t *used;
	uint32_t max_stripes;
	uint32_t used_stripes;
	uint32_t cur_stripe;
	/** Where td_par_find_merge continues to search for stripes with data on a disk (index = disk - 1) **/
	uint64_t merge_hint[TD_PAR_MAX_DISKS];
	/** Scratch memory of td_par_alloc_stripe (too large for the stack of the kernel) **/
	uint64_t pscore[TD_PAR_MAX_DISKS];
	uint64_t fscore[TD_PAR_MAX_DISKS];
	bool pcand[TD_PAR_MAX_DISKS];
	bool fcand[TD_PAR_MAX_DISKS];
}; //end struct td_par_ctx
static inline unsigned int td_par_k(const struct td_par_ctx *c) { return c->width - c->parity; }
static inline struct td_par_member *td_par_member_at(const struct td_par_ctx *c, uint32_t stripe, unsigned int i)
{
	return &c->members[(size_t)stripe * c->width + i];
}
/** The disk of the logical sector (0 if it is not mapped or the disk is invalid) **/
static inline unsigned int td_par_ldisk(const struct td_par_ctx *c, uint64_t logical)
{
	unsigned int d;
	if(logical >= c->nsectors)return 0;
	d = c->idx[logical].disk;
	return d <= c->ndisks ? d : 0;
}
/** The logical sector of member i of the stripe (TD_PAR_NO_SECTOR if empty) **/
static inline uint64_t td_par_member_logical(const struct td_par_ctx *c, uint32_t stripe, unsigned int i)
{
	return td_par_m_get(td_par_member_at(c, stripe, i));
}
/** The disk of member i of the stripe (0 if empty) **/
static inline unsigned int td_par_member_disk(const struct td_par_ctx *c, uint32_t stripe, unsigned int i)
{
	uint64_t l = td_par_member_logical(c, stripe, i);
	return l == TD_PAR_NO_SECTOR ? 0 : td_par_ldisk(c, l);
}
static inline bool td_par_is_reserve(const struct td_par_ctx *c, uint64_t logical)
{
	return logical >= c->reserve_start && logical < c->nsectors;
}
static inline bool td_par_is_cache(const struct td_par_ctx *c, uint64_t logical)
{
	return logical >= c->size_blocks && logical < c->reserve_start;
}
/** A free hidden sector (cache or parity reserve) of the disk is counted as free / not free anymore **/
static inline void td_par_count_free(struct td_par_ctx *c, uint64_t logical, unsigned int disk, int delta)
{
	struct td_par_disk *dk;
	if(!disk)return;
	dk = &c->disk[disk - 1];
	if(td_par_is_reserve(c, logical))
	{
		dk->free = (uint64_t)((int64_t)dk->free + delta);
		if(delta > 0 && logical < dk->cur_free)dk->cur_free = logical;
	}
	else if(td_par_is_cache(c, logical))
	{
		dk->cfree = (uint64_t)((int64_t)dk->cfree + delta);
		if(delta > 0 && logical < dk->cur_cache)dk->cur_cache = logical;
	}
}
/** Returns the state of the logical sector (TD_LS_FREE beyond the end) **/
static inline uint8_t td_par_state(const struct td_par_ctx *c, uint64_t logical)
{
	return logical < c->nsectors ? c->map[logical].slot : TD_LS_FREE;
}
/**
  * Initializes the context. Before: ndisks, parity, width, idx, nsectors,
  * size_blocks, reserve_start, map, members, used and max_stripes are set.
  * All sectors are FREE afterwards.
 **/
static inline void td_par_init(struct td_par_ctx *c)
{
	uint64_t l;
	unsigned int d;
	for(d = 0; d < c->ndisks; ++d)
	{
		struct td_par_disk *dk = &c->disk[d];
		dk->pending = 0;
		dk->free = 0;
		dk->cfree = 0;
		dk->cur_pending = 0;
		dk->cur_free = c->reserve_start;
		dk->cur_empty = 0;
		dk->cur_cache = c->size_blocks;
		dk->usable = true;
		if(!dk->weight)dk->weight = 1;
		c->merge_hint[d] = 0;
	}
	if(c->reserve_start > c->nsectors)c->reserve_start = c->nsectors;
	if(c->size_blocks > c->reserve_start)c->size_blocks = c->reserve_start;
	for(l = 0; l < c->nsectors; ++l)
	{
		unsigned int d2;
		c->map[l].stripe = 0;
		c->map[l].slot = TD_LS_FREE;
		d2 = td_par_ldisk(c, l);
		if(d2 && l >= c->size_blocks)
		{
			if(l >= c->reserve_start)c->disk[d2 - 1].free++;
			else c->disk[d2 - 1].cfree++;
		}
	}
	memset(c->used, 0, c->max_stripes);
	memset(c->members, 0, sizeof(struct td_par_member) * c->width * (size_t)c->max_stripes);
	c->used_stripes = 0;
	c->cur_stripe = 0;
}
/** FREE -> PENDING (a visible sector gets data). Returns false if the sector was not FREE or is not visible **/
static inline bool td_par_mark_pending(struct td_par_ctx *c, uint64_t logical)
{
	unsigned int d;
	if(logical >= c->size_blocks || c->map[logical].slot != TD_LS_FREE)return false;
	c->map[logical].slot = TD_LS_PENDING;
	d = td_par_ldisk(c, logical);
	if(d)
	{
		struct td_par_disk *dk = &c->disk[d - 1];
		dk->pending++;
		if(logical < dk->cur_pending)dk->cur_pending = logical;
	}
	return true;
}
/** The sector (a member or pending) is FREE afterwards **/
static inline void td_par_set_free(struct td_par_ctx *c, uint64_t logical)
{
	unsigned int d = td_par_ldisk(c, logical);
	if(c->map[logical].slot == TD_LS_PENDING && d)c->disk[d - 1].pending--;
	c->map[logical].slot = TD_LS_FREE;
	c->map[logical].stripe = 0;
	td_par_count_free(c, logical, d, 1);
	if(d && logical < c->size_blocks && logical < c->disk[d - 1].cur_empty)c->disk[d - 1].cur_empty = logical;
}
/** A FREE hidden sector (parity reserve or cache) becomes a parity sector **/
static inline void td_par_take_free(struct td_par_ctx *c, uint64_t logical, uint32_t stripe, uint8_t slot)
{
	unsigned int d = td_par_ldisk(c, logical);
	if(c->map[logical].slot == TD_LS_FREE)td_par_count_free(c, logical, d, -1);
	c->map[logical].slot = slot;
	c->map[logical].stripe = stripe;
}
/** A PENDING sector becomes a data sector **/
static inline void td_par_take_pending(struct td_par_ctx *c, uint64_t logical, uint32_t stripe, uint8_t slot)
{
	unsigned int d = td_par_ldisk(c, logical);
	if(d && c->map[logical].slot == TD_LS_PENDING)c->disk[d - 1].pending--;
	c->map[logical].slot = slot;
	c->map[logical].stripe = stripe;
}
/** Releases the stripe: data sectors become PENDING again (if keep_data) or FREE, parity sectors FREE **/
static inline void td_par_release(struct td_par_ctx *c, uint32_t s, bool keep_data)
{
	unsigned int i, k = td_par_k(c);
	for(i = 0; i < c->width; ++i)
	{
		struct td_par_member *m = td_par_member_at(c, s, i);
		uint64_t l = td_par_m_get(m);
		if(l == TD_PAR_NO_SECTOR)continue;
		if(l < c->nsectors && c->map[l].stripe == s && td_ls_is_member(c->map[l].slot))
		{
			unsigned int d = td_par_ldisk(c, l);
			c->map[l].slot = TD_LS_FREE;
			c->map[l].stripe = 0;
			if(i < k && keep_data)td_par_mark_pending(c, l);
			else td_par_count_free(c, l, d, 1);
		}
		td_par_m_set(m, TD_PAR_NO_SECTOR);
	}
	if(c->used[s])
	{
		c->used[s] = 0;
		c->used_stripes--;
	}
	if(s < c->cur_stripe)c->cur_stripe = s;
}
/**
  * The sector doesn't contain data anymore (discard). A PENDING or DATA
  * sector becomes FREE. If it was DATA, the number of the stripe is
  * returned (its parity needs to be recalculated). If the last data block
  * of the stripe was removed the stripe is released and TD_PAR_NO_STRIPE
  * is returned.
 **/
static inline uint32_t td_par_discard(struct td_par_ctx *c, uint64_t logical)
{
	uint8_t slot;
	uint32_t s;
	unsigned int i, k = td_par_k(c);
	if(logical >= c->size_blocks)return TD_PAR_NO_STRIPE;
	slot = c->map[logical].slot;
	if(slot == TD_LS_PENDING)
	{
		td_par_set_free(c, logical);
		return TD_PAR_NO_STRIPE;
	}
	if(!td_ls_is_data(slot))return TD_PAR_NO_STRIPE;
	s = c->map[logical].stripe;
	td_par_set_free(c, logical);
	td_par_m_set(td_par_member_at(c, s, slot), TD_PAR_NO_SECTOR);
	for(i = 0; i < k; ++i)
		if(td_par_member_logical(c, s, i) != TD_PAR_NO_SECTOR)return s;
	td_par_release(c, s, false);
	return TD_PAR_NO_STRIPE;
}
/**
  * The block of a logical sector was moved from old_disk to new_disk (the
  * sector index was changed). Keeps the counters of the disks up to date.
  * Must be called after every change of the disk of a sector index entry.
 **/
static inline void td_par_disk_changed(struct td_par_ctx *c, uint64_t logical, unsigned int old_disk, unsigned int new_disk)
{
	uint8_t slot;
	if(logical >= c->nsectors || old_disk == new_disk)return;
	if(old_disk > c->ndisks)old_disk = 0;
	if(new_disk > c->ndisks)new_disk = 0;
	slot = c->map[logical].slot;
	if(slot == TD_LS_PENDING)
	{
		if(old_disk)c->disk[old_disk - 1].pending--;
		if(new_disk)
		{
			c->disk[new_disk - 1].pending++;
			if(logical < c->disk[new_disk - 1].cur_pending)c->disk[new_disk - 1].cur_pending = logical;
		}
	}
	else if(slot == TD_LS_FREE && logical >= c->size_blocks)
	{
		td_par_count_free(c, logical, old_disk, -1);
		td_par_count_free(c, logical, new_disk, 1);
	}
	else if(slot == TD_LS_FREE && new_disk)
	{
		if(logical < c->disk[new_disk - 1].cur_empty)c->disk[new_disk - 1].cur_empty = logical;
	}
}
/** Returns true if a stripe uses the disk (data or parity) **/
static inline bool td_par_uses_disk(const struct td_par_ctx *c, uint32_t s, unsigned int disk, bool data_only)
{
	unsigned int i, n = data_only ? td_par_k(c) : c->width;
	for(i = 0; i < n; ++i)
		if(td_par_member_disk(c, s, i) == disk)return true;
	return false;
}
/**
  * Checks whether the blocks of the logical sectors a and b can be
  * exchanged (what the optimizer does): afterwards all members of a
  * stripe must still be on different disks. Two members of the same
  * stripe can always be exchanged.
 **/
static inline bool td_par_swap_ok(const struct td_par_ctx *c, uint64_t a, uint64_t b)
{
	unsigned int da = td_par_ldisk(c, a), db = td_par_ldisk(c, b);
	uint8_t sa = td_par_state(c, a), sb = td_par_state(c, b);
	if(da == db)return true;
	if(td_ls_is_member(sa) && td_ls_is_member(sb) && c->map[a].stripe == c->map[b].stripe)return true;
	if(td_ls_is_member(sa) && td_par_uses_disk(c, c->map[a].stripe, db, false))return false;
	if(td_ls_is_member(sb) && td_par_uses_disk(c, c->map[b].stripe, da, false))return false;
	return true;
}
/**
  * Finds a sector in the given state on the given disk in [lo, hi),
  * starting at *cursor (no such sector before it). Returns
  * TD_PAR_NO_SECTOR if there is none.
 **/
static inline uint64_t td_par_find(const struct td_par_ctx *c, unsigned int disk, uint8_t state, uint64_t *cursor, uint64_t lo, uint64_t hi)
{
	uint64_t l = *cursor < lo ? lo : *cursor;
	for(; l < hi; ++l)
		if(c->map[l].slot == state && td_par_ldisk(c, l) == disk)break;
	*cursor = l;
	return l < hi ? l : TD_PAR_NO_SECTOR;
}
/**
  * Selects the n disks with the highest score from the candidates.
  * Returns the amount selected. Ties: lower disk index.
 **/
static inline unsigned int td_par_select(const uint64_t *score, const bool *cand, unsigned int ndisks, unsigned int n, unsigned int *out)
{
	unsigned int cnt = 0, i;
	bool taken[TD_PAR_MAX_DISKS] = {false};
	while(cnt < n)
	{
		int best = -1;
		for(i = 0; i < ndisks; ++i)
		{
			if(!cand[i] || taken[i])continue;
			if(best < 0 || score[i] > score[best])best = (int)i;
		}
		if(best < 0)break;
		taken[best] = true;
		out[cnt++] = (unsigned int)best;
	}
	return cnt;
}
/**
  * Chooses the disks of a new stripe: up to K disks with pending sectors
  * (the ones with the most) and P other disks for the parity, preferring
  * disks with many free sectors (weighted by td_par_disk.weight). With
  * use_cache the free sectors of the cache reserve count as well. If there
  * are not enough disks for the parity the stripe gets fewer data sectors.
  * Returns false if no stripe is possible.
 **/
static inline bool td_par_alloc_select(struct td_par_ctx *c, bool use_cache, unsigned int *dsel, unsigned int *nd_out, unsigned int *psel)
{
	uint64_t *pscore = c->pscore;
	uint64_t *fscore = c->fscore;
	bool *pcand = c->pcand;
	bool *fcand = c->fcand;
	unsigned int d, i, m, k = td_par_k(c), nd = 0, np = 0, npend = 0;
	for(d = 0; d < c->ndisks; ++d)
	{
		const struct td_par_disk *dk = &c->disk[d];
		pscore[d] = dk->pending;
		pcand[d] = dk->usable && dk->pending > 0;
		if(pcand[d])npend++;
	}
	if(!npend)return false;
	m = npend < k ? npend : k;
	for(; m >= 1; --m)
	{
		nd = td_par_select(pscore, pcand, c->ndisks, m, dsel);
		for(d = 0; d < c->ndisks; ++d)
		{
			const struct td_par_disk *dk = &c->disk[d];
			uint64_t f = dk->free + (use_cache ? dk->cfree : 0);
			fscore[d] = f * dk->weight;
			fcand[d] = dk->usable && f > 0;
		}
		for(i = 0; i < nd; ++i)fcand[dsel[i]] = false;
		np = td_par_select(fscore, fcand, c->ndisks, c->parity, psel);
		if(np == c->parity)break;
		if(m == 1)
		{
			//the best disk for the data may block the parity: try every disk
			unsigned int x;
			for(x = 0; x < c->ndisks; ++x)
			{
				if(!pcand[x])continue;
				for(d = 0; d < c->ndisks; ++d)fcand[d] = c->disk[d].usable && c->disk[d].free + (use_cache ? c->disk[d].cfree : 0) > 0;
				fcand[x] = false;
				np = td_par_select(fscore, fcand, c->ndisks, c->parity, psel);
				if(np == c->parity)
				{
					dsel[0] = x;
					nd = 1;
					break;
				}
			}
			if(np == c->parity)break;
		}
	}
	*nd_out = nd;
	return m >= 1 && np == c->parity;
}
/**
  * Builds one new stripe from pending sectors and free sectors of the
  * parity reserve (if that is not possible also of the cache reserve, see
  * td_par_alloc_select). Returns the number of the new stripe (it is
  * dirty: the parity needs to be calculated) or TD_PAR_NO_STRIPE if no
  * stripe is possible.
 **/
static inline uint32_t td_par_alloc_stripe(struct td_par_ctx *c)
{
	unsigned int dsel[TD_PAR_MAX_WIDTH], psel[TD_PAR_MAX_PARITY];
	unsigned int i, k = td_par_k(c), nd = 0;
	uint32_t s;
	if(c->used_stripes >= c->max_stripes)return TD_PAR_NO_STRIPE;
	if(!td_par_alloc_select(c, false, dsel, &nd, psel) && !td_par_alloc_select(c, true, dsel, &nd, psel))return TD_PAR_NO_STRIPE;
	//Find a free stripe number
	s = c->cur_stripe;
	while(s < c->max_stripes && c->used[s])s++;
	c->cur_stripe = s;
	if(s >= c->max_stripes)return TD_PAR_NO_STRIPE;
	c->used[s] = 1;
	c->used_stripes++;
	for(i = 0; i < c->width; ++i)td_par_m_set(td_par_member_at(c, s, i), TD_PAR_NO_SECTOR);
	for(i = 0; i < nd; ++i)
	{
		struct td_par_disk *dk = &c->disk[dsel[i]];
		uint64_t l = td_par_find(c, dsel[i] + 1, TD_LS_PENDING, &dk->cur_pending, 0, c->size_blocks);
		td_par_m_set(td_par_member_at(c, s, i), l);
		td_par_take_pending(c, l, s, (uint8_t)i);
	}
	for(i = 0; i < c->parity; ++i)
	{
		struct td_par_disk *dk = &c->disk[psel[i]];
		uint64_t l = TD_PAR_NO_SECTOR;
		if(dk->free)l = td_par_find(c, psel[i] + 1, TD_LS_FREE, &dk->cur_free, c->reserve_start, c->nsectors);
		if(l == TD_PAR_NO_SECTOR)l = td_par_find(c, psel[i] + 1, TD_LS_FREE, &dk->cur_cache, c->size_blocks, c->reserve_start);
		td_par_m_set(td_par_member_at(c, s, k + i), l);
		td_par_take_free(c, l, s, (uint8_t)(TD_LS_PARITY_BASE + i));
	}
	return s;
}
/* ---------------------------------------------------------------------
 * Placement: admission of new data, spreading new data over the disks and
 * moving free reserve sectors to the disks where they are needed
 * ------------------------------------------------------------------ */
static inline uint64_t td_par_pending_total(const struct td_par_ctx *c)
{
	unsigned int d;
	uint64_t n = 0;
	for(d = 0; d < c->ndisks; ++d)n += c->disk[d].pending;
	return n;
}
/** Free sectors which can become parity sectors: the parity reserve and the cache reserve **/
static inline uint64_t td_par_free_total(const struct td_par_ctx *c)
{
	unsigned int d;
	uint64_t n = 0;
	for(d = 0; d < c->ndisks; ++d)
		if(c->disk[d].usable)n += c->disk[d].free + c->disk[d].cfree;
	return n;
}
/**
  * Admission of n_new sectors which get data for the first time: every
  * pending sector needs at most P parity sectors (a stripe with one data
  * sector), so there must be enough free reserve sectors for all pending
  * sectors in the worst case. If not, the caller has to build stripes first
  * (which frees the reservation of up to K pending sectors for P parity
  * sectors) or refuse the write (-ENOSPC).
 **/
static inline bool td_par_admit(const struct td_par_ctx *c, uint64_t n_new)
{
	return (td_par_pending_total(c) + n_new) * c->parity <= td_par_free_total(c);
}
/** A visible sector which never got data (its block can be exchanged without copying) **/
static inline bool td_par_is_empty(const struct td_par_ctx *c, uint64_t logical)
{
	return logical < c->size_blocks && c->map[logical].slot == TD_LS_FREE && !SECTOR_USED(c->idx[logical].access) && td_par_ldisk(c, logical);
}
/** Finds an empty visible sector on the disk, TD_PAR_NO_SECTOR if there is none **/
static inline uint64_t td_par_find_empty(struct td_par_ctx *c, unsigned int disk)
{
	struct td_par_disk *dk = &c->disk[disk - 1];
	uint64_t l;
	for(l = dk->cur_empty; l < c->size_blocks; ++l)
		if(td_par_ldisk(c, l) == disk && td_par_is_empty(c, l))break;
	dk->cur_empty = l;
	return l < c->size_blocks ? l : TD_PAR_NO_SECTOR;
}
/**
  * Finds a sector without data on the disk: an empty visible sector, a
  * sector of the cache reserve or a free sector of the parity reserve (in
  * this order). Its block can be exchanged with the block of another
  * sector without data by changing the index only.
 **/
static inline uint64_t td_par_find_free_any(struct td_par_ctx *c, unsigned int disk)
{
	struct td_par_disk *dk = &c->disk[disk - 1];
	uint64_t l = td_par_find_empty(c, disk);
	if(l != TD_PAR_NO_SECTOR)return l;
	l = td_par_find(c, disk, TD_LS_FREE, &dk->cur_cache, c->size_blocks, c->reserve_start);
	if(l != TD_PAR_NO_SECTOR)return l;
	return td_par_find(c, disk, TD_LS_FREE, &dk->cur_free, c->reserve_start, c->nsectors);
}
/**
  * Spreading new data: the visible sector "logical" gets data for the first
  * time. If its disk has at least "slack" more pending sectors than another
  * usable disk, a sector without data (td_par_find_free_any) of the disk
  * with the fewest pending sectors is returned: the caller exchanges the
  * blocks of both (no data has to be copied), so the new data is on that
  * disk. This way the pending sectors
  * are on many disks and the stripes get K data sectors. Returns
  * TD_PAR_NO_SECTOR if nothing is to do.
 **/
static inline uint64_t td_par_spread_pick(struct td_par_ctx *c, uint64_t logical, uint64_t slack)
{
	unsigned int d = td_par_ldisk(c, logical), tries;
	bool tried[TD_PAR_MAX_DISKS] = {false};
	if(!d || logical >= c->size_blocks)return TD_PAR_NO_SECTOR;
	for(tries = 0; tries < c->ndisks; ++tries)
	{
		unsigned int e, best = 0;
		uint64_t l;
		for(e = 1; e <= c->ndisks; ++e)
		{
			if(e == d || tried[e - 1] || !c->disk[e - 1].usable)continue;
			if(c->disk[e - 1].pending + slack > c->disk[d - 1].pending)continue;
			if(!best || c->disk[e - 1].pending < c->disk[best - 1].pending)best = e;
		}
		if(!best)return TD_PAR_NO_SECTOR;
		tried[best - 1] = true;
		l = td_par_find_free_any(c, best);
		if(l != TD_PAR_NO_SECTOR)return l;
	}
	return TD_PAR_NO_SECTOR;
}
/**
  * Rebalancing of the parity reserve: if no stripe can be built because
  * the pending sectors are on disks where the free sectors (parity reserve
  * or cache) are, a free sector r is moved to a disk which has none: the caller
  * exchanges the blocks of r and x (x is a sector without data on that
  * disk or, if there is none, a pending sector whose data is copied).
  * Returns false if no such move helps (or is possible).
 **/
static inline bool td_par_rebalance_pick(struct td_par_ctx *c, uint64_t *x_out, uint64_t *r_out)
{
	unsigned int d, dp = 0, dr = 0, others = 0, y;
	uint64_t x = TD_PAR_NO_SECTOR, l;
	struct td_par_disk *dk;
	if(c->used_stripes >= c->max_stripes)return false;
	//The disk with the most pending sectors
	for(d = 1; d <= c->ndisks; ++d)
		if(c->disk[d - 1].usable && c->disk[d - 1].pending && (!dp || c->disk[d - 1].pending > c->disk[dp - 1].pending))dp = d;
	if(!dp)return false;
	for(d = 1; d <= c->ndisks; ++d)
		if(d != dp && c->disk[d - 1].usable && c->disk[d - 1].free + c->disk[d - 1].cfree)others++;
	if(others >= c->parity)return false;	//a stripe is possible, nothing to do
	//A disk gives a free sector (parity reserve or cache): dp itself (its free sectors
	//can't be used for its pending sectors) or a disk which still has free sectors
	//afterwards. Otherwise the amount of disks with free sectors doesn't grow
	if(c->disk[dp - 1].free + c->disk[dp - 1].cfree)dr = dp;
	else
		for(d = 1; d <= c->ndisks; ++d)
		{
			uint64_t f = c->disk[d - 1].free + c->disk[d - 1].cfree;
			if(c->disk[d - 1].usable && f >= 2 && (!dr || f > c->disk[dr - 1].free + c->disk[dr - 1].cfree))dr = d;
		}
	if(!dr)return false;
	//A disk other than dp which has no free reserve: a sector without data first, a pending sector otherwise
	for(y = 1; y <= c->ndisks && x == TD_PAR_NO_SECTOR; ++y)
	{
		if(y == dp || y == dr || !c->disk[y - 1].usable || c->disk[y - 1].free + c->disk[y - 1].cfree)continue;
		x = td_par_find_free_any(c, y);
	}
	for(y = 1; y <= c->ndisks && x == TD_PAR_NO_SECTOR; ++y)
	{
		uint64_t cur = 0;
		if(y == dp || y == dr || !c->disk[y - 1].usable || c->disk[y - 1].free + c->disk[y - 1].cfree)continue;
		x = td_par_find(c, y, TD_LS_PENDING, &cur, 0, c->size_blocks);
	}
	if(x == TD_PAR_NO_SECTOR)return false;
	dk = &c->disk[dr - 1];
	l = td_par_find(c, dr, TD_LS_FREE, &dk->cur_free, c->reserve_start, c->nsectors);
	if(l == TD_PAR_NO_SECTOR)l = td_par_find(c, dr, TD_LS_FREE, &dk->cur_cache, c->size_blocks, c->reserve_start);
	if(l == TD_PAR_NO_SECTOR)return false;
	*x_out = x;
	*r_out = l;
	return true;
}
/** Amount of data blocks of the stripe **/
static inline unsigned int td_par_ndata(const struct td_par_ctx *c, uint32_t s)
{
	unsigned int i, n = 0, k = td_par_k(c);
	for(i = 0; i < k; ++i)
		if(td_par_member_logical(c, s, i) != TD_PAR_NO_SECTOR)n++;
	return n;
}
/**
  * Checks whether the data blocks of stripe b can be added to stripe a: a
  * and b are different stripes in use, together they have at most K data
  * blocks, no disk has data of both and no data block of b is on a disk of
  * the parity of a.
 **/
static inline bool td_par_can_merge(const struct td_par_ctx *c, uint32_t a, uint32_t b)
{
	unsigned int i, k = td_par_k(c);
	if(a == b || a >= c->max_stripes || b >= c->max_stripes || !c->used[a] || !c->used[b])return false;
	if(td_par_ndata(c, a) + td_par_ndata(c, b) > k)return false;
	for(i = 0; i < k; ++i)
	{
		unsigned int d = td_par_member_disk(c, b, i);
		if(d && td_par_uses_disk(c, a, d, false))return false;
	}
	return true;
}
/**
  * Merges stripe b into stripe a (td_par_can_merge must be true): the data
  * sectors of b get the empty data slots of a, the parity sectors of b are
  * FREE afterwards and b is released. The parity of a needs to be
  * calculated again. Both stripes must be dirty (persistent) before the
  * merge: a crash before the new stripe table is written then calculates
  * the parity of the old stripes again.
 **/
static inline void td_par_merge(struct td_par_ctx *c, uint32_t a, uint32_t b)
{
	unsigned int i, j = 0, k = td_par_k(c);
	for(i = 0; i < k; ++i)
	{
		struct td_par_member *mb = td_par_member_at(c, b, i);
		uint64_t l = td_par_m_get(mb);
		if(l == TD_PAR_NO_SECTOR)continue;
		while(td_par_member_logical(c, a, j) != TD_PAR_NO_SECTOR)j++;
		td_par_m_set(td_par_member_at(c, a, j), l);
		c->map[l].slot = (uint8_t)j;
		c->map[l].stripe = a;
		td_par_m_set(mb, TD_PAR_NO_SECTOR);
	}
	td_par_release(c, b, false);
}
/**
  * The data sectors of a and b fit into one stripe: different stripes in
  * use with together at most K data sectors. They may be on the same disks,
  * see td_par_merge_prepare.
 **/
static inline bool td_par_can_merge_relaxed(const struct td_par_ctx *c, uint32_t a, uint32_t b)
{
	if(a == b || a >= c->max_stripes || b >= c->max_stripes || !c->used[a] || !c->used[b])return false;
	return td_par_ndata(c, a) + td_par_ndata(c, b) <= td_par_k(c);
}
/**
  * Prepares the merge of two stripes. Returns
  *  0 if *b can be merged into *a now (td_par_merge). a and b may have been
  *    exchanged for this (the parity of b is kept then)
  *  1 if a member has to be moved first: *move is the sector and *to a disk
  *    which neither stripe uses. It is a data sector of *b on a disk which *a
  *    uses, or a parity sector of *a on a disk with data of *b. The caller
  *    exchanges the blocks of *move and a sector of *to which is no member
  *    (td_par_find_nonmember) and calls this function again
  * -1 if the stripes can't be merged
 **/
static inline int td_par_merge_prepare(const struct td_par_ctx *c, uint32_t *a, uint32_t *b, uint64_t *move, unsigned int *to)
{
	unsigned int i, z, k = td_par_k(c);
	if(td_par_can_merge(c, *a, *b))return 0;
	if(td_par_can_merge(c, *b, *a))
	{
		uint32_t t = *a;
		*a = *b;
		*b = t;
		return 0;
	}
	if(!td_par_can_merge_relaxed(c, *a, *b))return -1;
	for(i = 0; i < c->width; ++i)
	{
		uint32_t s = i < k ? *b : *a;
		unsigned int d = td_par_member_disk(c, s, i);
		//data of b on a disk of a, parity of a on a disk with data of b
		if(!d || (i < k ? !td_par_uses_disk(c, *a, d, false) : !td_par_uses_disk(c, *b, d, true)))continue;
		for(z = 1; z <= c->ndisks; ++z)
		{
			if(!c->disk[z - 1].usable || td_par_uses_disk(c, *a, z, false) || td_par_uses_disk(c, *b, z, false))continue;
			*move = td_par_member_logical(c, s, i);
			*to = z;
			return 1;
		}
		return -1;
	}
	return -1;
}
/**
  * Finds a sector on the disk which is no member of a stripe and whose
  * block can be exchanged with a member: a sector without data
  * (td_par_find_free_any) or a pending sector. Returns TD_PAR_NO_SECTOR if there is none.
 **/
static inline uint64_t td_par_find_nonmember(struct td_par_ctx *c, unsigned int disk)
{
	uint64_t l, cur = 0;
	l = td_par_find_free_any(c, disk);
	if(l != TD_PAR_NO_SECTOR)return l;
	return td_par_find(c, disk, TD_LS_PENDING, &cur, 0, c->size_blocks);
}
/**
  * Looks for two stripes which can be merged (td_par_can_merge_relaxed, see
  * td_par_merge_prepare): a is a stripe with fewer than K data sectors in
  * [*cursor, *cursor + budget), b one of the next "window" stripes with
  * fewer than K data sectors (at most 8 * window stripes are looked at),
  * starting at c->merge_hint[0] (the search
  * continues there the next time, so partners which are far away are found
  * as well). Pairs which can be merged without moving a member are
  * preferred. Returns true if a pair was found. *cursor is the position to
  * continue (it wraps around, *wrapped is set then).
 **/
static inline bool td_par_find_merge(struct td_par_ctx *c, uint32_t *cursor, uint32_t budget, uint32_t window, uint32_t *a_out, uint32_t *b_out, bool *wrapped)
{
	uint32_t a = *cursor, steps;
	unsigned int k = td_par_k(c);
	*wrapped = false;
	if(!c->max_stripes)return false;
	for(steps = 0; steps < budget; ++steps, ++a)
	{
		uint64_t b;
		uint32_t n, seen = 0;
		uint32_t relaxed = TD_PAR_NO_STRIPE;
		if(a >= c->max_stripes)
		{
			a = 0;
			*wrapped = true;
			break;
		}
		if(!c->used[a] || td_par_ndata(c, a) >= k)continue;
		b = c->merge_hint[0];
		for(n = 0; n < c->max_stripes && n < 8 * window && seen < window; ++n, ++b)
		{
			if(b >= c->max_stripes)b = 0;
			if(b == a || !c->used[b] || td_par_ndata(c, (uint32_t)b) >= k)continue;
			seen++;
			if(td_par_can_merge(c, a, (uint32_t)b) || td_par_can_merge(c, (uint32_t)b, a))
			{
				relaxed = (uint32_t)b;
				break;
			}
			if(relaxed == TD_PAR_NO_STRIPE && td_par_can_merge_relaxed(c, a, (uint32_t)b))relaxed = (uint32_t)b;
		}
		c->merge_hint[0] = b;
		if(relaxed != TD_PAR_NO_STRIPE)
		{
			*a_out = a;
			*b_out = relaxed;
			*cursor = a + 1;
			return true;
		}
	}
	*cursor = a;
	return false;
}
/** dst ^= src. Both must be aligned to 8 bytes and len must be a multiple of 8 **/
static inline void td_par_xor(uint8_t *dst, const uint8_t *src, size_t len)
{
	uint64_t *d = (uint64_t*)dst;
	const uint64_t *s = (const uint64_t*)src;
	size_t i;
	for(i = 0; i < len / 8; ++i)d[i] ^= s[i];
}
/**
  * Writes the chunk of the stripe table into buf (TD_PAR_CHUNK bytes): a
  * CRC32 of the following bytes and the members of the stripes
  * [chunk * spc, (chunk + 1) * spc). Stripes beyond max_stripes are empty.
 **/
static inline void td_par_chunk_pack(const struct td_par_member *members, uint32_t max_stripes, unsigned int width, uint32_t chunk, uint8_t *buf)
{
	uint32_t spc = td_par_spc(width);
	uint64_t first = (uint64_t)chunk * spc;
	uint64_t n = first >= max_stripes ? 0 : (max_stripes - first < spc ? max_stripes - first : spc);
	uint32_t crc;
	memset(buf, 0, TD_PAR_CHUNK);
	if(n)memcpy(buf + 4, &members[first * width], (size_t)(n * width * sizeof(struct td_par_member)));
	crc = td_crc32(0, buf + 4, TD_PAR_CHUNK - 4);
	memcpy(buf, &crc, 4);
}
/**
  * Reads a chunk of the stripe table from buf into members. Returns 0 or
  * -1 if the checksum of the chunk is wrong. The stripes of the chunk are
  * empty then (their data is not protected).
 **/
static inline int td_par_chunk_unpack(struct td_par_member *members, uint32_t max_stripes, unsigned int width, uint32_t chunk, const uint8_t *buf)
{
	uint32_t spc = td_par_spc(width);
	uint64_t first = (uint64_t)chunk * spc;
	uint64_t n = first >= max_stripes ? 0 : (max_stripes - first < spc ? max_stripes - first : spc);
	uint32_t crc;
	memcpy(&crc, buf, 4);
	if(td_crc32(0, buf + 4, TD_PAR_CHUNK - 4) != crc)
	{
		if(n)memset(&members[first * width], 0, (size_t)(n * width * sizeof(struct td_par_member)));
		return -1;
	}
	if(n)memcpy(&members[first * width], buf + 4, (size_t)(n * width * sizeof(struct td_par_member)));
	return 0;
}
/**
  * Takes over a stripe table which was loaded into c->members (from the
  * disks). Before: td_par_init was called, the visible sectors which
  * contain data are PENDING (td_par_mark_pending), c->members is filled,
  * c->used is not. The table is checked:
  *  - data members must be visible sectors which are PENDING (they contain
  *    data and are not part of another stripe)
  *  - parity members must be FREE hidden sectors (parity or cache reserve)
  *  - all members must be on different disks
  * Invalid members are removed. A stripe which lost a member is dirty: its
  * number is set in dirty (if not NULL), its parity is recalculated.
  * Stripes without data or with missing parity are released, their data
  * sectors are PENDING again. Returns the amount of stripes which had to
  * be changed.
 **/
static inline unsigned int td_par_attach(struct td_par_ctx *c, struct td_par_bitmap *dirty)
{
	uint32_t s;
	unsigned int i, j, k = td_par_k(c), changed = 0;
	for(s = 0; s < c->max_stripes; ++s)
	{
		unsigned int ndata = 0, npar = 0;
		bool empty = true, broken = false;
		for(i = 0; i < c->width; ++i)
		{
			struct td_par_member *m = td_par_member_at(c, s, i);
			uint64_t l = td_par_m_get(m);
			unsigned int d;
			bool ok;
			if(l == TD_PAR_NO_SECTOR)continue;
			empty = false;
			d = td_par_ldisk(c, l);
			ok = d != 0;
			if(ok && i < k)ok = l < c->size_blocks && c->map[l].slot == TD_LS_PENDING;
			if(ok && i >= k)ok = l >= c->size_blocks && c->map[l].slot == TD_LS_FREE;
			for(j = 0; ok && j < i; ++j)
				if(td_par_member_disk(c, s, j) == d)ok = false;
			if(!ok)
			{
				td_par_m_set(m, TD_PAR_NO_SECTOR);
				broken = true;
				continue;
			}
			if(i < k)
			{
				td_par_take_pending(c, l, s, (uint8_t)i);
				ndata++;
			}
			else
			{
				td_par_take_free(c, l, s, (uint8_t)(TD_LS_PARITY_BASE + (i - k)));
				npar++;
			}
		}
		if(empty)continue;
		c->used[s] = 1;
		c->used_stripes++;
		if(!ndata || npar != c->parity)
		{
			//The stripe can not be used: release it, the data is pending again
			td_par_release(c, s, true);
			changed++;
			continue;
		}
		if(broken)
		{
			changed++;
			if(dirty)td_par_bm_set(dirty, s);
		}
	}
	return changed;
}
/**
  * Checks all invariants of the sector states and the stripe table (for
  * the unit tests, it needs a lot of stack).
  * Returns 0 or a positive code of the first violated invariant:
  *  1 member out of range / not mapped
  *  2 two members of a stripe on the same disk
  *  3 member is not marked in the state map (state, stripe or slot differs)
  *  4 stripe without data or with a wrong amount of parity sectors, data
  *    member not visible, parity member not hidden
  *  5 state map entry DATA/PARITY not referenced by its stripe, or a
  *    pending sector which is not visible
  *  6 counters free / pending are wrong
  *  7 used_stripes is wrong, or unused stripe has members
 **/
static inline int td_par_check(const struct td_par_ctx *c)
{
	uint32_t s, used = 0;
	uint64_t l;
	unsigned int d, i, k = td_par_k(c);
	uint64_t pend[TD_PAR_MAX_DISKS], fr[TD_PAR_MAX_DISKS], cf[TD_PAR_MAX_DISKS];
	for(s = 0; s < c->max_stripes; ++s)
	{
		unsigned int ndata = 0, npar = 0;
		if(!c->used[s])
		{
			for(i = 0; i < c->width; ++i)
				if(td_par_member_logical(c, s, i) != TD_PAR_NO_SECTOR)return 7;
			continue;
		}
		used++;
		for(i = 0; i < c->width; ++i)
		{
			uint64_t m = td_par_member_logical(c, s, i);
			unsigned int j, dm;
			if(m == TD_PAR_NO_SECTOR)
			{
				if(i >= k)return 4;	//parity slots are never empty
				continue;
			}
			dm = td_par_ldisk(c, m);
			if(m >= c->nsectors || !dm)return 1;
			for(j = 0; j < i; ++j)
				if(td_par_member_disk(c, s, j) == dm)return 2;
			if(c->map[m].stripe != s)return 3;
			if(i < k)
			{
				if(c->map[m].slot != i)return 3;
				if(m >= c->size_blocks)return 4;
				ndata++;
			}
			else
			{
				if(c->map[m].slot != TD_LS_PARITY_BASE + (i - k))return 3;
				if(m < c->size_blocks)return 4;
				npar++;
			}
		}
		if(!ndata || npar != c->parity)return 4;
	}
	if(used != c->used_stripes)return 7;
	for(d = 0; d < c->ndisks; ++d)pend[d] = fr[d] = cf[d] = 0;
	for(l = 0; l < c->nsectors; ++l)
	{
		uint8_t slot = c->map[l].slot;
		unsigned int dl = td_par_ldisk(c, l);
		if(slot == TD_LS_PENDING)
		{
			if(l >= c->size_blocks)return 5;
			if(dl)pend[dl - 1]++;
		}
		else if(slot == TD_LS_FREE)
		{
			if(dl && td_par_is_reserve(c, l))fr[dl - 1]++;
			if(dl && td_par_is_cache(c, l))cf[dl - 1]++;
		}
		else if(td_ls_is_member(slot))
		{
			unsigned int idx = td_ls_is_data(slot) ? slot : k + (slot - TD_LS_PARITY_BASE);
			if(c->map[l].stripe >= c->max_stripes || !c->used[c->map[l].stripe] || idx >= c->width)return 5;
			if(td_par_member_logical(c, c->map[l].stripe, idx) != l)return 5;
		}
		else return 5;
	}
	for(d = 0; d < c->ndisks; ++d)
		if(pend[d] != c->disk[d].pending || fr[d] != c->disk[d].free || cf[d] != c->disk[d].cfree)return 6;
	return 0;
}
#endif //TDISK_PARITY_H
