/**
  *
  * tDisk Driver
  * Sector placement optimizer.
  *
  * Goal: logical sectors with a higher key are stored on faster devices.
  * The key of a sector is its access count, cache sectors (logical sector
  * >= size_blocks, they reserve free space on fast devices) have the
  * highest key.
  *
  * Instead of keeping all sectors in a sorted list (which costs 40 bytes
  * per sector) the optimizer works in rounds:
  *  1. scan: one pass over the sector index (can be split into chunks)
  *     which collects candidates per device (see struct td_opt_device).
  *  2. plan: pairs (A, B) are built where A is stored on a slower device
  *     than B but has a higher key.
  *  3. the caller swaps the pairs one by one, after checking with
  *     td_opt_swap_valid that the pair is still worth swapping (the
  *     index may have changed in the meantime).
  * Each swap strictly improves the placement, so the rounds end when
  * the placement is optimal (no pair is found anymore).
  *
  * Hysteresis: a pair is only swapped if the key of A is more than
  * st->hysteresis higher than the key of B. Access counts which differ
  * only slightly are noise (e.g. after random I/O on the whole tDisk);
  * sorting them exactly would move a lot of data without any gain.
  * Termination: every swap of A (rank ra) with B (rank rb < ra) reduces
  * the sum of key * rank over all sectors by (key_a - key_b) * (ra - rb)
  * > 0, so there can only be finitely many swaps.
  *
  * The order of the swaps is given by the priority (td_opt_prio): accessed
  * sectors are moved first (hottest first), cache sectors afterwards.
  * Otherwise refilling the cache reserve (which can take long after a lot
  * of data was written) would delay moving the hot data.
  *
  * This header has no kernel dependencies so it can be unit tested
  * in userspace (see tests/unit).
  *
 **/

#ifndef TDISK_OPTIMIZER_H
#define TDISK_OPTIMIZER_H

#include "tdisk_sector.h"

#ifdef __KERNEL__
#include <linux/string.h>
#else
#include <stdbool.h>
#include <string.h>
#endif

/** Amount of candidates which are collected per list, device and round **/
#define TD_OPT_CANDIDATES 32

/** Key of cache sectors **/
#define TD_OPT_KEY_CACHE 255

/** Default hysteresis (see above). 4 means 4 accesses in the linear range of
  * the access counter, about factor 1.4 in the logarithmic range **/
#define TD_OPT_HYSTERESIS_DEFAULT 4

/** Maximum amount of devices (disk index is 1-based, u8) **/
#define TD_OPT_MAX_DISKS 256

struct td_opt_candidate
{
	uint64_t logical;
	uint8_t key;
	uint8_t prio;
}; //end struct td_opt_candidate

/**
  * A list of the TD_OPT_CANDIDATES best candidates according to a score:
  * the highest priority, the highest key or the lowest key.
 **/
enum td_opt_order
{
	td_opt_highest_prio,
	td_opt_highest_key,
	td_opt_lowest_key
}; //end enum td_opt_order

struct td_opt_list
{
	struct td_opt_candidate c[TD_OPT_CANDIDATES];
	unsigned int count;

	/** Index of the entry with the worst score (replaced first) **/
	unsigned int worst;

	/** Used while planning: candidates which were already processed **/
	bool done[TD_OPT_CANDIDATES];
}; //end struct td_opt_list

/**
  * The candidates of one device (rank):
  *  - hot: candidates for a faster device with the highest priority
  *  - hot_key: candidates for a faster device with the highest key. They
  *    guarantee that an inversion is always found, even if the hot list
  *    is full of candidates with a high priority but without partner.
  *  - cold: candidates for a slower device with the lowest key
 **/
struct td_opt_device
{
	struct td_opt_list hot;
	struct td_opt_list hot_key;
	struct td_opt_list cold;
}; //end struct td_opt_device

struct td_opt_swap
{
	uint64_t a;	//The hotter sector on the slower device
	uint64_t b;	//The colder sector on the faster device
	uint8_t disk_a;
	uint8_t disk_b;
}; //end struct td_opt_swap

struct td_opt_state
{
	/** Amount of devices of the current round **/
	unsigned int devices;

	/** Minimum key difference for a swap. Set by the caller **/
	unsigned int hysteresis;

	/** Performance of each disk (lower = faster). Indexed by disk index - 1. Set by the caller before td_opt_begin **/
	uint64_t perf[TD_OPT_MAX_DISKS];

	/** rank of each disk (0 = fastest). Indexed by disk index **/
	uint8_t rank[TD_OPT_MAX_DISKS];

	/** Candidates, one entry per rank. Must hold "devices" entries **/
	struct td_opt_device *dev;

	/**
	  * Optional: the blocks of the logical sectors a and b are only exchanged
	  * if swap_ok returns true (e.g. the members of a parity stripe must
	  * stay on different disks). Set by the caller
	 **/
	bool (*swap_ok)(const void *ctx, uint64_t a, uint64_t b);
	/**
	  * Optional: sectors for which cold returns true are treated like
	  * sectors which were never accessed (e.g. parity sectors, they belong
	  * on the slow devices). Set by the caller
	 **/
	bool (*cold)(const void *ctx, uint64_t logical);
	/** Context of swap_ok and cold **/
	const void *swap_ctx;
	/**
	  * Optional: logical sectors >= cache_end (and >= size_blocks) are no
	  * cache sectors but free space which is reserved (e.g. for the parity).
	  * They are treated like sectors which were never accessed. 0 = all
	  * sectors >= size_blocks are cache sectors. Set by the caller
	 **/
	uint64_t cache_end;
	/** Next logical sector to scan, scanning is true while a scan is ongoing **/
	uint64_t cursor;
	bool scanning;

	/** The planned swaps of the current round **/
	struct td_opt_swap plan[TD_OPT_CANDIDATES];
	unsigned int plan_count;
	unsigned int plan_next;
}; //end struct td_opt_state

/**
  * Returns the key of the given sector
 **/
static inline uint8_t td_opt_key(const struct sector_index *s, uint64_t logical, uint64_t size_blocks)
{
	if(logical >= size_blocks)return TD_OPT_KEY_CACHE;
	return (uint8_t)ACCESS_COUNT(s->access);
}

/**
  * Returns the priority of the given sector when it is a candidate for a
  * faster device: accessed sectors by access count, then cache sectors,
  * then sectors which were not accessed.
 **/
static inline uint8_t td_opt_prio(const struct sector_index *s, uint64_t logical, uint64_t size_blocks)
{
	unsigned int count;

	if(logical >= size_blocks)return 1;
	count = ACCESS_COUNT(s->access);
	return (uint8_t)(count ? count + 1 : 0);
}

/** Key of a sector, taking the reserved sectors into account (see cache_end) **/
static inline uint8_t td_opt_key_st(const struct td_opt_state *st, const struct sector_index *s, uint64_t logical, uint64_t size_blocks)
{
	if(st->cache_end && logical >= size_blocks && logical >= st->cache_end)return 0;
	if(st->cold && st->cold(st->swap_ctx, logical))return 0;
	return td_opt_key(s, logical, size_blocks);
}
/** Priority of a sector, taking the reserved sectors into account (see cache_end) **/
static inline uint8_t td_opt_prio_st(const struct td_opt_state *st, const struct sector_index *s, uint64_t logical, uint64_t size_blocks)
{
	if(st->cache_end && logical >= size_blocks && logical >= st->cache_end)return 0;
	if(st->cold && st->cold(st->swap_ctx, logical))return 0;
	return td_opt_prio(s, logical, size_blocks);
}
/**
  * Starts a new round. st->perf[i] must contain the performance value of
  * disk i+1 (lower = faster). dev must have room for "devices" entries.
 **/
static inline void td_opt_begin(struct td_opt_state *st, struct td_opt_device *dev, unsigned int devices)
{
	unsigned int i;
	unsigned int j;
	const uint64_t *perf = st->perf;

	memset(st->rank, 0, sizeof(st->rank));
	for(i = 0; i < devices; ++i)
	{
		unsigned int rank = 0;
		for(j = 0; j < devices; ++j)
		{
			//Ties are broken by the disk index
			if(perf[j] < perf[i] || (perf[j] == perf[i] && j < i))
				rank++;
		}
		st->rank[i+1] = (uint8_t)rank;
	}

	st->devices = devices;
	st->dev = dev;
	memset(dev, 0, sizeof(struct td_opt_device) * devices);
	st->cursor = 0;
	st->scanning = true;
	st->plan_count = 0;
	st->plan_next = 0;
}

/**
  * Returns the score of a candidate. A higher score is better.
 **/
static inline int td_opt_score(const struct td_opt_candidate *c, enum td_opt_order order)
{
	switch(order)
	{
	case td_opt_highest_prio: return c->prio;
	case td_opt_highest_key: return c->key;
	case td_opt_lowest_key: return -(int)c->key;
	default: return 0;
	}
}

/**
  * Inserts a candidate into the list if it is better than the worst one
 **/
static inline void td_opt_list_insert(struct td_opt_list *l, enum td_opt_order order, uint64_t logical, uint8_t key, uint8_t prio)
{
	struct td_opt_candidate cand;
	unsigned int i;
	int score;

	cand.logical = logical;
	cand.key = key;
	cand.prio = prio;
	score = td_opt_score(&cand, order);

	if(l->count < TD_OPT_CANDIDATES)
	{
		l->c[l->count] = cand;
		if(l->count == 0 || score < td_opt_score(&l->c[l->worst], order))l->worst = l->count;
		l->count++;
		return;
	}

	if(score <= td_opt_score(&l->c[l->worst], order))return;

	l->c[l->worst] = cand;
	for(i = 0; i < TD_OPT_CANDIDATES; ++i)
		if(td_opt_score(&l->c[i], order) < td_opt_score(&l->c[l->worst], order))l->worst = i;
}

/**
  * Scans up to "budget" sector indices. Returns true when the scan
  * of the round is complete.
 **/
static inline bool td_opt_scan(struct td_opt_state *st, const struct sector_index *indices, uint64_t max_sectors, uint64_t size_blocks, uint64_t budget)
{
	uint64_t end = st->cursor + budget;
	uint64_t s;

	if(end > max_sectors || end < st->cursor)end = max_sectors;

	for(s = st->cursor; s < end; ++s)
	{
		const struct sector_index *e = &indices[s];
		struct td_opt_device *d;
		unsigned int rank;
		uint8_t key;
		uint8_t prio;

		if(e->disk == 0 || e->disk > st->devices)continue;

		rank = st->rank[e->disk];
		d = &st->dev[rank];
		key = td_opt_key_st(st, e, s, size_blocks);
		prio = td_opt_prio_st(st, e, s, size_blocks);

		//Candidates for faster devices are only interesting on devices which are
		//not the fastest. Sectors which were not accessed (prio 0) are never moved up.
		if(rank > 0 && prio > 0)
		{
			td_opt_list_insert(&d->hot, td_opt_highest_prio, s, key, prio);
			td_opt_list_insert(&d->hot_key, td_opt_highest_key, s, key, prio);
		}

		//Candidates for slower devices are only interesting on devices which are not the slowest
		if(rank + 1 < st->devices)td_opt_list_insert(&d->cold, td_opt_lowest_key, s, key, prio);
	}

	st->cursor = end;
	if(end >= max_sectors)st->scanning = false;
	return !st->scanning;
}

/**
  * Checks whether the logical sector is already part of the plan
 **/
static inline bool td_opt_planned(const struct td_opt_state *st, uint64_t logical)
{
	unsigned int i;
	for(i = 0; i < st->plan_count; ++i)
		if(st->plan[i].a == logical || st->plan[i].b == logical)return true;
	return false;
}

/**
  * Finds the next unprocessed candidate for a faster device: the one with
  * the highest priority of both hot lists of all devices (except the
  * fastest). On equal priority the candidate on the slowest device is
  * taken first. Returns NULL if there are no candidates left.
 **/
static inline struct td_opt_candidate* td_opt_next_hot(struct td_opt_state *st, unsigned int *rank_out)
{
	struct td_opt_candidate *best = NULL;
	struct td_opt_list *best_list = NULL;
	unsigned int best_idx = 0;
	unsigned int r;
	unsigned int i;

	for(r = 1; r < st->devices; ++r)
	{
		struct td_opt_list *lists[2] = { &st->dev[r].hot, &st->dev[r].hot_key };
		unsigned int li;

		for(li = 0; li < 2; ++li)
		{
			struct td_opt_list *l = lists[li];
			for(i = 0; i < l->count; ++i)
			{
				if(l->done[i])continue;
				if(!best || l->c[i].prio >= best->prio)
				{
					best = &l->c[i];
					best_list = l;
					best_idx = i;
					*rank_out = r;
				}
			}
		}
	}

	if(best)best_list->done[best_idx] = true;
	return best;
}

/**
  * Builds the swap plan from the collected candidates.
  * Returns the amount of planned swaps.
 **/
static inline unsigned int td_opt_plan(struct td_opt_state *st, const struct sector_index *indices)
{
	unsigned int d;

	st->plan_count = 0;
	st->plan_next = 0;
	for(d = 0; d < st->devices; ++d)
	{
		memset(st->dev[d].hot.done, 0, sizeof(st->dev[d].hot.done));
		memset(st->dev[d].hot_key.done, 0, sizeof(st->dev[d].hot_key.done));
	}

	while(st->plan_count < TD_OPT_CANDIDATES)
	{
		unsigned int r;
		unsigned int i;
		unsigned int a_rank = 0;
		int b_rank = -1;
		int b_idx = -1;
		struct td_opt_candidate *a = td_opt_next_hot(st, &a_rank);

		if(!a)break;
		if(td_opt_planned(st, a->logical))continue;

		//The coldest candidate on a faster device which is colder than a
		//by more than the hysteresis.
		//On equal keys the faster device is preferred.
		for(r = 0; r < a_rank; ++r)
		{
			struct td_opt_list *l = &st->dev[r].cold;
			for(i = 0; i < l->count; ++i)
			{
				struct td_opt_candidate *c = &l->c[i];
				if((unsigned int)c->key + st->hysteresis >= a->key || td_opt_planned(st, c->logical))continue;
				if(st->swap_ok && !st->swap_ok(st->swap_ctx, a->logical, c->logical))continue;
				if(b_idx < 0 || c->key < st->dev[b_rank].cold.c[b_idx].key)
				{
					b_rank = (int)r;
					b_idx = (int)i;
				}
			}
		}
		if(b_idx < 0)continue;

		st->plan[st->plan_count].a = a->logical;
		st->plan[st->plan_count].b = st->dev[b_rank].cold.c[b_idx].logical;
		st->plan[st->plan_count].disk_a = indices[a->logical].disk;
		st->plan[st->plan_count].disk_b = indices[st->plan[st->plan_count].b].disk;
		st->plan_count++;
	}

	return st->plan_count;
}

/**
  * Checks whether the planned swap is still valid: both sectors are still
  * on the planned devices, a is on a slower device than b and the key of
  * a is more than the hysteresis higher than the key of b.
 **/
static inline bool td_opt_swap_valid(const struct td_opt_state *st, const struct td_opt_swap *sw, const struct sector_index *indices, uint64_t max_sectors, uint64_t size_blocks)
{
	const struct sector_index *a;
	const struct sector_index *b;

	if(sw->a >= max_sectors || sw->b >= max_sectors)return false;
	a = &indices[sw->a];
	b = &indices[sw->b];

	if(a->disk != sw->disk_a || b->disk != sw->disk_b)return false;
	if(a->disk == 0 || b->disk == 0 || a->disk > st->devices || b->disk > st->devices)return false;
	if(st->rank[a->disk] <= st->rank[b->disk])return false;
	if(st->swap_ok && !st->swap_ok(st->swap_ctx, sw->a, sw->b))return false;

	return td_opt_key_st(st, a, sw->a, size_blocks) > (unsigned int)td_opt_key_st(st, b, sw->b, size_blocks) + st->hysteresis;
}

#endif //TDISK_OPTIMIZER_H
