/**
  *
  * tDisk Driver
  * Pure helpers for sector bookkeeping. This header has no dependencies
  * on kernel internals so it can be compiled and unit tested in userspace
  * (see tests/unit).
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
  * The access count of a sector is stored in a 16 bit value:
  * bit 0 tells whether the sector is used (contains data), the
  * remaining 15 bits are the access count.
 **/

/**
  * Checks whether the sector is used given the access count
 **/
#define SECTOR_USED(sector) ((sector) & 1)

/**
  * Increments the access count (and marks the sector as used)
 **/
#define INC_ACCESS_COUNT(sector) (sector) = (typeof(sector))(((((sector)>>1)+1)<<1) | 1)

/**
  * Gets the access count of the sector
 **/
#define ACCESS_COUNT(sector) ((sector)>>1)

/**
  * Resets the access count of the sector. The used flag is kept!
 **/
#define RESET_ACCESS_COUNT(sector) sector = (sector) & 1

/**
  * Sets the given sector to be unused
 **/
#define SET_UNUSED_SECTOR(sector) sector = (sector) & ~1

/**
  * Sets the access count of the given sector. The used flag is kept.
 **/
#define SET_ACCESS_COUNT(sector, count) sector = (typeof(sector))(((sector) & 1) | ((count)<<1))

/**
  * Returns how many blocks of the given size are needed to store the
  * header (index_offset_byte) and the sector indices for max_sectors
  * logical sectors.
 **/
static inline uint64_t td_header_blocks(uint64_t index_offset_byte, uint64_t max_sectors, uint64_t index_size, uint64_t blocksize)
{
	uint64_t bytes = index_offset_byte + max_sectors * index_size;
	return bytes / blocksize + ((bytes % blocksize == 0) ? 0 : 1);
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
