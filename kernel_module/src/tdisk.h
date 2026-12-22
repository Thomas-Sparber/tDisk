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
#include "worker_timeout.h"
#include "tdisk_debug.h"
#include "tdisk_optimizer.h"

#include "kernel_headers.h"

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
	char placeholder[21];	//For future releases (total 128 Byte)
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
