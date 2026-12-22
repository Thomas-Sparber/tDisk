/**
  *
  * tDisk Driver
  * Sector index format and pure helpers for the sector bookkeeping.
  * This header has no dependencies on kernel internals so it can be
  * compiled and unit tested in userspace (see tests/unit).
  *
 **/

#ifndef TDISK_SECTOR_H
#define TDISK_SECTOR_H

#ifdef __KERNEL__
#include <linux/math64.h>
#include <linux/types.h>
/* 64 bit division which also works on 32 bit kernels (e.g. ARM) */
#define TD_DIV64(a, b) div64_u64((a), (b))
#else
#include <stdint.h>
#define TD_DIV64(a, b) ((a) / (b))
#endif

/**
  * A sector index represents the physical location of a logical sector.
  * The array of all sector indices is kept in RAM and is also stored on
  * every internal device (on-disk format, see TD_ON_DISK_FORMAT).
  *
  * 6 bytes per logical sector:
  *  - sector: physical block on the internal device. 32 bit are enough
  *    for 2^32 blocks per device (16 TiB with the minimum blocksize of
  *    4 KiB, 64 TiB with 16 KiB blocks). Larger devices are rejected.
  *  - access: bit 0 = sector is used (contains data), bits 1-7 = access
  *    count on a logarithmic scale (see td_access_inc)
  *  - disk: internal device (1-based, 0 = logical sector not mapped)
 **/
struct __attribute__((packed)) sector_index
{
	uint32_t sector;
	uint8_t access;
	uint8_t disk;
}; //end struct sector_index

/** Version of the on-disk format of the header and the sector indices **/
#define TD_ON_DISK_FORMAT 2

/** Largest physical block number which can be stored in a sector index **/
#define TD_MAX_PHYSICAL_BLOCKS ((uint64_t)0xFFFFFFFFu)

/**
  * Checks whether the sector is used given the access byte
 **/
#define SECTOR_USED(access) ((access) & 1)

/**
  * Gets the (logarithmic) access count of the sector
 **/
#define ACCESS_COUNT(access) ((access) >> 1)

/**
  * Resets the access count of the sector. The used flag is kept!
 **/
#define RESET_ACCESS_COUNT(access) access = (uint8_t)((access) & 1)

/**
  * Sets the given sector to be unused
 **/
#define SET_UNUSED_SECTOR(access) access = (uint8_t)((access) & ~1)

/**
  * Sets the access count of the given sector. The used flag is kept.
 **/
#define SET_ACCESS_COUNT(access, count) access = (uint8_t)(((access) & 1) | ((count) << 1))

/** Maximum (logarithmic) access count **/
#define TD_ACCESS_MAX 127u

/** Up to this count the access count is incremented on every access **/
#define TD_ACCESS_LINEAR 16u

/** Above TD_ACCESS_LINEAR, the increment probability halves every TD_ACCESS_STEP counts **/
#define TD_ACCESS_STEP 8u

/**
  * Returns whether incrementing the given access byte needs a random number
 **/
static inline int td_access_inc_needs_random(uint8_t access)
{
	return ACCESS_COUNT(access) >= TD_ACCESS_LINEAR && ACCESS_COUNT(access) < TD_ACCESS_MAX;
}

/**
  * Increments the access count and marks the sector as used.
  * The count is a probabilistic logarithmic counter (Morris counter):
  * up to TD_ACCESS_LINEAR every access is counted, above that the
  * probability of an increment is halved every TD_ACCESS_STEP counts.
  * This way 7 bits cover roughly 250.000 accesses while keeping the
  * order between hot and cold sectors. rnd must be a random number
  * (only used if td_access_inc_needs_random returns true).
  * The count saturates at TD_ACCESS_MAX.
 **/
static inline uint8_t td_access_inc(uint8_t access, uint32_t rnd)
{
	unsigned int count = ACCESS_COUNT(access);

	if(count < TD_ACCESS_LINEAR)
		count++;
	else if(count < TD_ACCESS_MAX)
	{
		unsigned int shift = (count - TD_ACCESS_LINEAR) / TD_ACCESS_STEP + 1;
		if((rnd & ((1u << shift) - 1)) == 0)
			count++;
	}

	return (uint8_t)((count << 1) | 1);
}

/**
  * Returns the approximate number of accesses the given
  * (logarithmic) count represents
 **/
static inline uint32_t td_access_estimate(unsigned int count)
{
	uint32_t estimate;
	unsigned int c;

	if(count <= TD_ACCESS_LINEAR)return count;

	estimate = TD_ACCESS_LINEAR;
	for(c = TD_ACCESS_LINEAR; c < count; ++c)
		estimate += 1u << ((c - TD_ACCESS_LINEAR) / TD_ACCESS_STEP + 1);

	return estimate;
}

/**
  * Halves the number of accesses the given access byte represents.
  * This is used to age the access counts when one of them reached
  * TD_ACCESS_MAX. The used flag is kept.
 **/
static inline uint8_t td_access_decay(uint8_t access)
{
	unsigned int count = ACCESS_COUNT(access);

	if(count < TD_ACCESS_LINEAR)count /= 2;
	else count -= TD_ACCESS_STEP;

	return (uint8_t)((count << 1) | (access & 1));
}

/**
  * Returns how many blocks of the given size are needed to store the
  * header (index_offset_byte) and the sector indices for max_sectors
  * logical sectors.
 **/
static inline uint64_t td_header_blocks(uint64_t index_offset_byte, uint64_t max_sectors, uint64_t index_size, uint64_t blocksize)
{
	uint64_t bytes = index_offset_byte + max_sectors * index_size;
	uint64_t blocks = TD_DIV64(bytes, blocksize);
	return blocks + ((blocks * blocksize == bytes) ? 0 : 1);
}

/**
  * Returns how many sector indices fit into the given amount of
  * header blocks.
 **/
static inline uint64_t td_max_sectors_for_header(uint64_t header_blocks, uint64_t index_offset_byte, uint64_t index_size, uint64_t blocksize)
{
	return TD_DIV64(header_blocks * blocksize - index_offset_byte, index_size);
}

#endif //TDISK_SECTOR_H
