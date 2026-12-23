/**
  *
  * tDisk Driver
  * @author Thomas Sparber (2015-2016)
  *
 **/

#ifndef TDISK_H
#define TDISK_H

#include <tdisk/config.h>
#include <tdisk/interface.h>
#include "kernel_headers.h"
#include "worker_timeout.h"
#include "tdisk_debug.h"
#include "tdisk_optimizer.h"
#include "tdisk_parity.h"

/**
  * Describes the header (first bytes) of a physical
  * disk. This makes it possible to identify it as a
  * member of a tDisk
 **/
struct __attribute__((packed)) tdisk_header
{
	char driver_name[30];	//tdisk
	__u32 major_version;
	__u32 minor_version;
	struct device_performance performance;
	__u32 blocksize;
	__u64 size_blocks;
	__u64 current_max_sectors;
	tdisk_index disk_index;	//disk index in the tdisk
	struct td_par_hdr par;	//Parity, generation and checksum (format 3, total 128 Byte)
}; //end struct tdisk_header

/**
  * A td_internal_device represents an underlying
  * physical device of a tDisk.
 **/
struct td_internal_device
{
	enum internal_device_type type;
	char name[TDISK_MAX_INTERNAL_DEVICE_NAME];
	char path[TDISK_MAX_INTERNAL_DEVICE_NAME];
	struct file *file;
	gfp_t old_gfp_mask;

	//The page cache of the device is bypassed (see file_can_direct_io and
	//the module parameter direct_io)
	bool direct_io;

	struct device_performance performance;

	sector_t size_blocks;
	//TD_PAR_DEV_* state of the device
	__u8 par_state;
	//The index of the device is older than the one of the tDisk and needs to be rewritten
	bool stale;

	/**
	  * The sector which is used for sector move operations. To guarantee no data loss
	 **/
	sector_t move_help_sector;

	/**
	  * Counting bytes written to and read frm the internal device
	 **/
	__u64 bytes_read;
	__u64 bytes_written;
}; //end struct td_internal_device

/**
  * This struct represents a tDisk. It contains
  * the internal devices, the sorted sectors and
  * various other driver and kernel specific fields.
 **/
struct tdisk {
	int				number;
	atomic_t		refcount;
	int				flags;
	unsigned int	blocksize;
	sector_t		max_sectors;
	sector_t		size_blocks;

	//Counts the number of bytes optimized
	__u64 bytes_optimized;

	//The amount in percentage of the total storage of cache buffer
	unsigned int	percent_cache;
	sector_t		cache_sectors;

	//The internal devices
	tdisk_index						internal_devices_count;
	struct td_internal_device		internal_devices[TDISK_MAX_PHYSICAL_DISKS];

	spinlock_t				tdisk_lock;
	struct mutex			ctl_mutex;

	bool					modifying;

	struct worker_timeout_data	worker_timeout;
	struct task_struct		*worker_task;

	struct blk_mq_tag_set	tag_set;
	struct request_queue	*queue;
	struct gendisk			*kernel_disk;
	struct block_device		*block_device;

	unsigned int index_offset_byte;
	unsigned int header_size;		//Size in sectors of the index where the header and sectors are stored. Located at the beginning of the disk
	struct sector_index *indices;	//The indices need to be stored in memory
	//Parity (see tdisk_parity.h). par_parity = P (0 = no parity),
	//par_width = maximum stripe width. They are set as long as no device
	//is added or are read from the header of the first device
	unsigned int par_parity;
	unsigned int par_width;
	bool par_from_header;
	//Counts the assemblies of the tDisk (see struct td_par_hdr)
	u32 generation;
	//Capacity: amount of blocks which can be used for data with parity
	u64 par_usable;
	//Logical sectors >= par_cache_end are reserved for the parity, not for the cache (0 = no parity)
	sector_t par_cache_end;
	//Stripe table and dirty bitmap as loaded from the disk. Used (and freed) when par is built
	struct td_par_member *par_loaded;
	//Parity state in memory. Only exists if parity is used and all devices are present
	struct td_par_ctx *par;
	struct td_par_bitmap par_dirty;
	u8 *par_dirty_bits;
	//Dirty bits of the devices as loaded from the disks (OR of all copies)
	u8 *par_loaded_bits;
	//Chunks of the stripe table which need to be written (bits) and how many
	u8 *par_table_dirty;
	u32 par_table_dirty_count;
	//Groups whose parity was calculated, their dirty bit is cleared at the next checkpoint
	u8 *par_done;
	u32 par_done_count;
	//Amount of dirty groups
	u32 par_dirty_groups;
	//Dirty bits which were not written to the devices yet: range of bytes of the bitmap
	bool par_bits_uncommitted;
	u32 par_bits_lo;
	u32 par_bits_hi;
	//The background work continues at this group
	u32 par_cursor;
	//Since when blocks wait for their parity (jiffies, 0 = nothing waits)
	unsigned long par_work_since;
	//Amount of pending blocks which could not be put into stripes
	u64 par_pending_stuck;
	//The parity stopped because of an error
	bool par_failed;
	u8 *par_buf_a;
	u8 *par_buf_b;
	u64 par_stripes_computed;
	//Merging of stripes with few data blocks: position, a merge was found in the
	//current pass, nothing to merge (until the stripes change)
	u32 par_merge_cursor;
	bool par_merge_found;
	bool par_merge_idle;
	//State in which the parity work did not help the admission of new data (see td_par_admission)
	u64 par_full_sig;

	//Sector optimizer (see tdisk_optimizer.h). opt_dirty is set whenever
	//the access counts changed, so a new optimizer round is needed
	struct td_opt_state *opt;
	struct td_opt_device *opt_dev;
	unsigned int opt_dev_count;
	bool opt_dirty;

	//Where the initial optimization continues searching for free sectors
	sector_t initial_opt_hint;

	//Set when the tDisk is being removed. No new opens are allowed then
	bool deleting;

	//Amount of asynchronous requests which are currently in flight
	atomic_t async_inflight;

	struct debug_struct debug;	//Used to save debugging info

#if LINUX_VERSION_CODE > KERNEL_VERSION(5,4,290)
	struct mutex			open_mutex;
#endif //LINUX_VERSION_CODE > KERNEL_VERSION(5,4,290)
};

/**
  * A td_command is used by the worker thread to
  * process a request.
 **/
struct td_command {
	struct kthread_work td_work;
	struct request *rq;
	struct list_head list;
};

/**
  * Adds a tDisk with the given minronumber and
  * blocksize to the system.
 **/
int tdisk_add(struct tdisk **td, struct tdisk_add_parameters *params);

/**
  * Finds the tDisk with the given minornumber
 **/
int tdisk_lookup(struct tdisk **td, int i);

/**
  * Removes the given tDisk from the system
 **/
int tdisk_remove(struct tdisk *td);

#endif //TDISK_H
