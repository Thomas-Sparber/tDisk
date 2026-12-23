/**
  *
  * tDisk Driver
  * @author Thomas Sparber (2015-2016)
  *
 **/

#include <tdisk/config.h>
#include "helpers.h"
#include "tdisk.h"
#include "tdisk_control.h"
#include "tdisk_device_operations.h"
#include "tdisk_performance.h"
#include "tdisk_sector.h"

#define TD_COMPARE 1410

#define DEFAULT_WORKER_TIMEOUT (HZ)
#define DEFAULT_SECONDARY_WORK_DELAY 2

/**
  * Actual internal device calculated using memory offset
 **/
#define DEVICE_INDEX(desired, all_devices) ((tdisk_index)((desired)-(all_devices)+1))

#ifndef MIN_NICE
#define MIN_NICE 20
#endif //MIN_NICE

static int td_start_worker_thread(struct tdisk *td);
static void td_stop_worker_thread(struct tdisk *td);
static enum worker_status td_queue_work(void *private_data, struct kthread_work *work);
static int td_set_max_sectors(struct tdisk *td, sector_t max_sectors);
static void td_par_sector_moved(struct tdisk *td, sector_t logical, tdisk_index old_disk, tdisk_index new_disk);
static bool td_sector_is_empty(const struct tdisk *td, sector_t logical);
#ifdef MOVE_SECTORS
static void td_par_set_weights(struct tdisk *td);
static bool td_par_swap_ok_cb(const void *ctx, uint64_t a, uint64_t b);
static bool td_par_cold_cb(const void *ctx, uint64_t logical);
#endif //MOVE_SECTORS

static int TD_MAJOR = 0;
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thomas Sparber <thomas@sparber.eu>");
MODULE_DESCRIPTION(DRIVER_NAME " Driver");
MODULE_ALIAS_BLOCKDEV_MAJOR(TD_MAJOR);

DEFINE_IDR(td_index_idr);

/**
  * The features the module was built with (see config.h). Can be read from
  * /sys/module/tdisk/parameters/features, e.g. by the tests.
 **/
static char td_features[] = ""
#ifdef USE_NETLINK
	"netlink "
#endif
#ifdef USE_PLUGINS
	"plugins "
#endif
#ifdef USE_FILES
	"files "
#endif
#ifdef MOVE_SECTORS
	"move_sectors "
#endif
#ifdef AUTO_RESET_ACCESS_COUNT
	"auto_reset_access_count "
#endif
#ifdef MEASURE_PERFORMANCE
	"measure_performance "
#endif
#ifdef MEASURE_PING_PERFORMANCE
	"measure_ping_performance "
#endif
#ifdef USE_INITIAL_OPTIMIZATION
	"initial_optimization "
#endif
#ifdef ASYNC_OPERATIONS
	"async_operations "
#endif
#ifdef USE_PARITY
	"parity "
#endif
	;
module_param_string(features, td_features, sizeof(td_features), 0444);
MODULE_PARM_DESC(features, "Features this module was built with (read only)");

#ifdef USE_FILES
/**
  * Whether block devices are accessed with direct I/O, i.e. without the
  * page cache of the block device. Data is then cached only once (by the
  * page cache of the tDisk itself), the measured performance is the one of
  * the device and writes are on the device when the request is finished
  * (otherwise they would be cached twice, which also means more data in
  * volatile memory on a power loss). Files always use buffered I/O.
  * It is off by default: the worker thread handles every segment of a
  * request synchronously, one after the other. With direct I/O every
  * segment waits for the device, without the page cache of the device
  * merging and reading ahead. This is about 10 times slower (see
  * tests/benchmark.sh).
  * Is used for devices which are added afterwards. Asynchronous operations
  * (ASYNC_OPERATIONS) always use direct I/O for block devices.
 **/
static bool td_direct_io = false;
module_param_named(direct_io, td_direct_io, bool, 0644);
MODULE_PARM_DESC(direct_io, "Access block devices without their page cache (default off)");
#endif //USE_FILES

#ifdef MOVE_SECTORS
/**
  * Minimum difference of the access counts for the optimizer to swap two
  * sectors (see tdisk_optimizer.h). Can be changed at runtime in
  * /sys/module/tdisk/parameters/hysteresis, it is used from the next
  * optimizer round on.
 **/
static unsigned int td_hysteresis = TD_OPT_HYSTERESIS_DEFAULT;
module_param_named(hysteresis, td_hysteresis, uint, 0644);
MODULE_PARM_DESC(hysteresis, "Minimum access count difference for moving sectors (default " TO_XSTRING(TD_OPT_HYSTERESIS_DEFAULT) ")");
#endif //MOVE_SECTORS

/**
  * Returns a random number (used for the logarithmic access counter)
 **/
static inline u32 td_random_u32(void)
{
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,1,0)
	return get_random_u32();
#else
	return prandom_u32();
#endif
}

/**
  * Helpers to classify block layer requests. Since kernel 4.8 the
  * operation is an enum value in the request and not a flag, so it
  * must be compared using req_op() instead of masking cmd_flags.
  * Flushes triggered by the driver itself (td_flush) use REQ_OP_DRV_OUT
  * because that is a passthrough request which always reaches queue_rq.
 **/
#define rq_is_flush(rq)		(req_op(rq) == REQ_OP_FLUSH || req_op(rq) == REQ_OP_DRV_OUT)
#define rq_is_discard(rq)	(req_op(rq) == REQ_OP_DISCARD)
#define rq_is_write(rq)		(req_op(rq) == REQ_OP_WRITE)

/*
 * Flushes the entire td device
 */
static int td_flush(struct tdisk *td)
{
	int err = 0;
	struct request *rq;

	rq = blk_mq_alloc_request(td->queue, REQ_OP_DRV_OUT, 0);
	if(IS_ERR(rq))
	{
		err = (int)PTR_ERR(rq);
		goto out;
	}

	blk_execute_rq(rq, false);
	blk_mq_free_request(rq);

 out:
	return err;
}

/**
  * Flushes the underlying devices of the tDisk
 **/
static int td_flush_devices(struct tdisk *td)
{
	unsigned int i;
	int ret = 0;

	for(i = 0; i < td->internal_devices_count; ++i)
	{
		int internal_ret;

		//Devices which are not added yet are skipped
		if(!device_is_ready(&td->internal_devices[i]))continue;

		internal_ret = flush_device(&td->internal_devices[i]);

		if(unlikely(internal_ret && internal_ret != -EINVAL))
			ret = -EIO;
	}

	return ret;
}

/**
  * Writes all the sector indices to the device.
 **/
static int td_write_all_indices(struct tdisk *td, struct td_internal_device *device)
{
	int ret;
	loff_t skip = td->index_offset_byte;
	u64 length = (u64)td->max_sectors * sizeof(struct sector_index);

	//Exactly the in-memory index is written. The header area can be
	//slightly larger (rounded up to the blocksize) but that part is unused.
	if(unlikely(length > UINT_MAX))return -EFBIG;

	ret = write_data(device, td->indices, skip, (unsigned int)length);

	if(ret)printk(KERN_ERR "tDisk: Error writing all disk indices: %d. Offset: %llu, length: %llu\n", ret, skip, length);

	return ret;
}

#ifdef AUTO_RESET_ACCESS_COUNT

/**
  * Halves the access count of all sectors (aging). This is done when the
  * access count of a sector reached its maximum. The indices are not
  * written to the devices here: only the access counts change and they
  * are written with the next index update.
 **/
static void td_decay_access_counts(struct tdisk *td)
{
	sector_t sector;

	for(sector = 0; sector < td->max_sectors; ++sector)
		td->indices[sector].access = td_access_decay(td->indices[sector].access);
}

#else
#pragma message "Reset auto access count is disabled"
#endif //AUTO_RESET_ACCESS_COUNT

/**
  * Writes the given sector index to the given internal device
 **/
static int td_write_index_to_disk(struct tdisk *td, sector_t logical_sector, tdisk_index disk)
{
	struct sector_index *actual;
	loff_t position = td->index_offset_byte + (loff_t)logical_sector * (loff_t)sizeof(struct sector_index);
	unsigned int length = sizeof(struct sector_index);

	if(position + length > td->header_size * td->blocksize)return 1;
	actual = &td->indices[logical_sector];

	return write_data(&td->internal_devices[disk-1], actual, position, length);
}

/**
  * Performs the given index operation. This can be:
  *  - READ: reads the physical sector index for the given logical sector
  *  - WRITE: stores the given physical sector index for the given logical
  *    sector. The data are also stored to each physical disk
  *  - TD_COMPARE: Compares the given physical sector index with the actual one.
  *    This is useful to compare individual disks for consistency.
  * The flag do_disk_operation can be used to define whether the data
  * should be written or not. Usually it is a good idea to write the data
  * immediately to disk to prevent data loss, but in case there are multiple
  * index operations to write it is better to write them all at once.
  * The flag update_access_count can be used to define whether the access
  * count of the specific sector should be updated. This is useful e.g. when
  * sectors are moved - this shouldn't influence the access count variable.
  * If the operation is READ, then the access_count of the sector is retured
  * as it was before the operation. e.g. if the sector was unused, the sector
  * is set to be used but the original value (unused) is retuned.
 **/
static int td_perform_index_operation(struct tdisk *td, int direction, sector_t logical_sector, struct sector_index *physical_sector, bool do_disk_operation, bool update_access_count)
{
	int ret = 0;
	struct sector_index *actual;
	loff_t position = td->index_offset_byte + (loff_t)logical_sector * (loff_t)sizeof(struct sector_index);
	unsigned int length = sizeof(struct sector_index);

	if(logical_sector >= td->max_sectors)return 1;
	if(position + length > td->header_size * td->blocksize)return 1;
	actual = &td->indices[logical_sector];

	//MY_BUG_ON(direction == WRITE && physical_sector->disk == 0, PRINT_INT(physical_sector->disk), PRINT_ULL(logical_sector));
	MY_BUG_ON(direction == READ && actual->disk == 0, PRINT_INT(actual->disk), PRINT_ULL(logical_sector));

	//index operation
	if(direction == READ)
		(*physical_sector) = (*actual);
	else if(direction == TD_COMPARE)
	{
		if(physical_sector->disk != actual->disk || physical_sector->sector != actual->sector)
			ret = -1;
	}
	else if(direction == WRITE)
	{
		tdisk_index disk;

		//Memory operation
		actual->disk = physical_sector->disk;
		actual->sector = physical_sector->sector;

		//Disk operations
		if(do_disk_operation)
		{
			for(disk = 1; disk <= td->internal_devices_count; ++disk)
			{
				//Devices which are not added yet get all indices when they are added
				if(device_is_ready(&td->internal_devices[disk-1]))
					td_write_index_to_disk(td, logical_sector, disk);
			}
		}
	}

	//Increment access count
	if(update_access_count)
	{
		u32 rnd = td_access_inc_needs_random(actual->access) ? td_random_u32() : 0;
		actual->access = td_access_inc(actual->access, rnd);

#ifdef AUTO_RESET_ACCESS_COUNT
		if(ACCESS_COUNT(actual->access) == TD_ACCESS_MAX)
		{
			printk(KERN_DEBUG "tDisk: Halving all access counts\n");
			td_decay_access_counts(td);
		}
#else
//Without automatic reset the access counts saturate at TD_ACCESS_MAX
#endif //AUTO_RESET_ACCESS_COUNT
	}

	return ret;
}

/**
  * This is the heuristic function that calculates the
  * speed of a device
 **/
inline static unsigned long long td_get_device_performance(const struct td_internal_device *d)
{
	return (d->performance.avg_read_time_cycles + d->performance.avg_write_time_cycles) >> 1;
}

/**
  * Swaps the physical positions of two logical sectors where at least one
  * of them is empty (a hidden sector which is no parity sector, see
  * td_sector_is_empty), so only the data of the other one is copied.
  * The index is updated in steps which are all consistent: the cache
  * sector is unmapped first, so no physical block is ever referenced by
  * two logical sectors (a crash in between only loses one cache sector).
  * Returns true on error.
 **/
static bool td_move_to_empty_sector(struct tdisk *td, sector_t logical_a, struct sector_index *a, sector_t logical_b, struct sector_index *b, bool do_disk_operation)
{
	struct sector_index data_old;
	struct sector_index empty_old;
	struct sector_index *data = a;
	struct sector_index *empty = b;
	sector_t logical_data = logical_a;
	sector_t logical_empty = logical_b;
	int ret = 0;

	if(td_sector_is_empty(td, logical_a))
	{
		swap(data, empty);
		swap(logical_data, logical_empty);
	}

	data_old = *data;
	empty_old = *empty;

	//Copy the data (unless both are cache sectors)
	if(!td_sector_is_empty(td, logical_data))
	{
		u8 *buffer = vmalloc(td->blocksize);
		if(!buffer)return true;

		ret = read_data(&td->internal_devices[data_old.disk-1], buffer, (loff_t)data_old.sector * td->blocksize, td->blocksize);
		td->internal_devices[data_old.disk-1].bytes_read -= td->blocksize;
		if(ret == 0)
		{
			ret = write_data(&td->internal_devices[empty_old.disk-1], buffer, (loff_t)empty_old.sector * td->blocksize, td->blocksize);
			td->internal_devices[empty_old.disk-1].bytes_written -= td->blocksize;
		}
		vfree(buffer);

		if(ret)
		{
			printk(KERN_WARNING "tDisk: Error moving sector %llu: %d\n", logical_data, ret);
			return true;
		}

		td->bytes_optimized += td->blocksize;
	}

	//1. unmap the cache sector
	empty->disk = 0;
	td_perform_index_operation(td, WRITE, logical_empty, empty, do_disk_operation, false);

	//2. the data sector now uses the block of the cache sector
	data->disk = empty_old.disk;
	data->sector = empty_old.sector;
	td_perform_index_operation(td, WRITE, logical_data, data, do_disk_operation, false);

	//3. the cache sector uses the old block of the data sector
	empty->disk = data_old.disk;
	empty->sector = data_old.sector;
	td_perform_index_operation(td, WRITE, logical_empty, empty, do_disk_operation, false);

	return false;
}

/**
  * This function physically swaps the two given sectors.
  * This means it reads the data of both sectors, stores
  * sector a in sector b and vice versa and updates the
  * indices. Returns true on error.
 **/
static bool td_swap_sectors_raw(struct tdisk *td, sector_t logical_a, struct sector_index *a, sector_t logical_b, struct sector_index *b, bool do_disk_operation)
{
	int ret;
	loff_t pos_a;
	loff_t pos_b;
	loff_t pos_help_a;
	loff_t pos_help_b;
	tdisk_index disk_a;
	tdisk_index disk_b;
	sector_t sector_b;
	sector_t sector_a;
	u8 access_a;
	u8 access_b;
	u8 *buffer_a;
	u8 *buffer_b;

	//Swap sectors in case disk b is better. This speeds up the swapping process
	if(td_get_device_performance(&td->internal_devices[a->disk-1]) > td_get_device_performance(&td->internal_devices[b->disk-1]))
	{
		swap(a, b);
		swap(logical_a, logical_b);
	}

	disk_a = a->disk;
	disk_b = b->disk;
	sector_b = b->sector;
	sector_a = a->sector;
	access_a = a->access;
	access_b = b->access;
	pos_a = (loff_t)a->sector * td->blocksize;
	pos_b = (loff_t)b->sector * td->blocksize;
	pos_help_a = (loff_t)td->internal_devices[disk_a-1].move_help_sector * td->blocksize;
	pos_help_b = (loff_t)td->internal_devices[disk_b-1].move_help_sector * td->blocksize;

	//Cache sectors don't contain data, so only one block needs to be copied
	if(td_sector_is_empty(td, logical_a) || td_sector_is_empty(td, logical_b))
		return td_move_to_empty_sector(td, logical_a, a, logical_b, b, do_disk_operation);

	buffer_a = vmalloc(td->blocksize);
	if(!buffer_a)return true;

	buffer_b = vmalloc(td->blocksize);
	if(!buffer_b)
	{
		vfree(buffer_a);
		return true;
	}

	//Count optimized bytes
	td->bytes_optimized += td->blocksize;

	//Reading blocks from both disks
	ret = read_data(&td->internal_devices[disk_a-1], buffer_a, pos_a, td->blocksize);		//a read op1
	td->internal_devices[disk_a-1].bytes_read -= td->blocksize;
	if(ret != 0)
	{
		printk(KERN_WARNING "tDisk: Swap error: reading %llu, disk: %u, ret: %d\n", logical_a, disk_a, ret);
		goto out;
	}

	ret = read_data(&td->internal_devices[disk_b-1], buffer_b, pos_b, td->blocksize);		//b read op1
	td->internal_devices[disk_b-1].bytes_read -= td->blocksize;
	if(ret != 0)
	{
		printk(KERN_WARNING "tDisk: Swap error: reading %llu, disk: %u, ret: %d\n", logical_b, disk_b, ret);
		goto out;
	}

	ret = write_data(&td->internal_devices[disk_a-1], buffer_a, pos_help_a, td->blocksize);
	td->internal_devices[disk_a-1].bytes_written -= td->blocksize;
	if(ret != 0)
	{
		printk(KERN_WARNING "tDisk: Swap-help error: writing %llu, disk: %u, ret: %d\n", logical_a, disk_a, ret);
		goto out;
	}

	a->disk = disk_a;
	a->access = access_a;
	a->sector = (u32)td->internal_devices[disk_a-1].move_help_sector;
	td_perform_index_operation(td, WRITE, logical_a, a, do_disk_operation, false);

	ret = write_data(&td->internal_devices[disk_a-1], buffer_b, pos_a, td->blocksize);
	td->internal_devices[disk_a-1].bytes_written -= td->blocksize;
	if(ret != 0)
	{
		printk(KERN_WARNING "tDisk: Swap error: writing %llu, disk: %u, ret: %d\n", logical_a, disk_a, ret);
		goto out;
	}

	b->disk = disk_a;
	b->access = access_b;
	b->sector = (u32)sector_a;
	td_perform_index_operation(td, WRITE, logical_b, b, do_disk_operation, false);

	ret = write_data(&td->internal_devices[disk_b-1], buffer_a, pos_b, td->blocksize);
	td->internal_devices[disk_b-1].bytes_written -= td->blocksize;
	if(ret != 0)
	{
		printk(KERN_WARNING "tDisk: Swap error: writing %llu, disk: %u, ret: %d\n", logical_b, disk_b, ret);
		goto out;
	}

	a->disk = disk_b;
	a->access = access_a;
	a->sector = (u32)sector_b;
	td_perform_index_operation(td, WRITE, logical_a, a, do_disk_operation, false);

 out:
	vfree(buffer_a);
	vfree(buffer_b);

	return (ret != 0);
}

/**
  * Swaps the physical positions of the two logical sectors (see
  * td_swap_sectors_raw). The index entries are changed in several steps,
  * the parity state follows the sectors to their final disks afterwards
  * (also after an error, then the sectors are where the index says).
  * Returns true on error.
 **/
static bool td_swap_sectors(struct tdisk *td, sector_t logical_a, struct sector_index *a, sector_t logical_b, struct sector_index *b, bool do_disk_operation)
{
	tdisk_index disk_a = td->indices[logical_a].disk;
	tdisk_index disk_b = td->indices[logical_b].disk;
	bool ret = td_swap_sectors_raw(td, logical_a, a, logical_b, b, do_disk_operation);

	td_par_sector_moved(td, logical_a, disk_a, td->indices[logical_a].disk);
	td_par_sector_moved(td, logical_b, disk_b, td->indices[logical_b].disk);

	return ret;
}

/**
  * This function checks if the given tDisk is ready.
  * A tDisk is ready when all internal devices are present
 **/
static bool td_is_ready(struct tdisk *td)
{
	tdisk_index disk;

	for(disk = 1; disk <= td->internal_devices_count; ++disk)
	{
		if(!device_is_ready(&td->internal_devices[disk-1]))
			return false;
	}

	return true;
}

#ifdef MOVE_SECTORS

/** Amount of sector indices which are scanned in one optimizer step **/
#define TD_OPT_SCAN_CHUNK (1u << 18)

/**
  * Discards the current optimizer round. Must be called when the devices
  * or the index changed (adding/removing a device). The next optimizer
  * step starts a new round.
 **/
static void td_opt_reset(struct tdisk *td)
{
	if(!td->opt)return;
	td->opt->scanning = false;
	td->opt->plan_count = 0;
	td->opt->plan_next = 0;
	td->opt_dirty = true;
}

/**
  * Does one step of the sector optimization (see tdisk_optimizer.h):
  * either scanning a chunk of the index or moving one pair of sectors.
  * It is called by the worker thread when there are no requests to
  * process. Returns secondary_work_to_do as long as there is something
  * to do.
 **/
static enum worker_status td_optimize_step(struct tdisk *td)
{
	struct td_opt_state *st = td->opt;
	tdisk_index disk;

	if(!st || !td_is_ready(td))return secondary_work_finished;

	//Sectors must not be moved while asynchronous requests are in flight
	if(atomic_read(&td->async_inflight) != 0)return secondary_work_to_do;

	//Execute the next planned swap
	while(st->plan_next < st->plan_count)
	{
		struct td_opt_swap *sw = &st->plan[st->plan_next++];

		//td_opt_swap_valid also checks that the members of a stripe stay on different disks.
		//Moving a sector doesn't change its content, so the parity stays valid
		if(!td_opt_swap_valid(st, sw, td->indices, td->max_sectors, td->size_blocks))continue;

		if(td_swap_sectors(td, sw->a, &td->indices[sw->a], sw->b, &td->indices[sw->b], true))
		{
			printk_ratelimited(KERN_WARNING "tDisk: Error moving sectors %llu and %llu\n", sw->a, sw->b);

			//Not retrying to prevent an endless loop on a broken device
			st->plan_count = 0;
			return secondary_work_finished;
		}

		//The placement changed, so another round is needed afterwards
		td->opt_dirty = true;
		return secondary_work_to_do;
	}

	if(!st->scanning)
	{
		bool all_equal = true;

		//Nothing changed since the last complete round
		if(!td->opt_dirty)return secondary_work_finished;
		td->opt_dirty = false;

		if(td->opt_dev_count < td->internal_devices_count)
		{
			vfree(td->opt_dev);
			td->opt_dev_count = 0;
			td->opt_dev = vmalloc(sizeof(struct td_opt_device) * td->internal_devices_count);
			if(!td->opt_dev)
			{
				printk_ratelimited(KERN_WARNING "tDisk: No memory for the sector optimizer\n");
				return secondary_work_finished;
			}
			td->opt_dev_count = td->internal_devices_count;
		}

		for(disk = 1; disk <= td->internal_devices_count; ++disk)
		{
			st->perf[disk-1] = td_get_device_performance(&td->internal_devices[disk-1]);
			if(st->perf[disk-1] != st->perf[0])all_equal = false;
		}

		//Without performance differences there is nothing to optimize
		if(all_equal)return secondary_work_finished;

		st->hysteresis = min_t(unsigned int, READ_ONCE(td_hysteresis), TD_OPT_KEY_CACHE);
		//With parity the free space beyond the cache reserve is kept for the parity, it is not moved to the fast devices
		st->cache_end = td->par ? td->par_cache_end : 0;
		td_par_set_weights(td);
		td_opt_begin(st, td->opt_dev, td->internal_devices_count);
	}

	if(td_opt_scan(st, td->indices, td->max_sectors, td->size_blocks, TD_OPT_SCAN_CHUNK))
	{
		if(td_opt_plan(st, td->indices) == 0)
		{
			printk_ratelimited(KERN_DEBUG "tDisk: Sector placement is optimal\n");
			return secondary_work_finished;
		}
	}

	return secondary_work_to_do;
}

#else
#pragma message "Moving sectors is disabled"
#endif //MOVE_SECTORS

#ifdef MEASURE_PING_PERFORMANCE

static void td_measure_device_performance(struct td_internal_device *device, loff_t size)
{
	u64 startTime;
	u64 endTime;
	unsigned long time = jiffies;
	char *buffer = vmalloc(1048576);
	u64 counter = 0;
	u64 elapsed;

	if(!buffer)
	{
		printk(KERN_ERR "tDisk: Unable to get memory to measure device performance\n");
		return;
	}

	startTime = ktime_get_ns();

	while(jiffies-time < HZ*5 && (loff_t)(counter*1048576) < size)
	{
		if(read_data(device, buffer, (loff_t)(counter*1048576), 1048576))break;
		counter++;
	}

	endTime = ktime_get_ns();
	update_performance(READ, startTime, endTime, counter*1048576, &device->performance);

	elapsed = div64_u64(endTime - startTime, 1000000);
	if(elapsed == 0)elapsed = 1;
	printk(KERN_DEBUG "tDisk: read %llu MiB in %llu ms --> %llu MiB/s\n", counter, elapsed, div64_u64(counter*1000, elapsed));

	vfree(buffer);
}

#else
#pragma message "Ping performance measurement is disabled"
#endif //MEASURE_PING_PERFORMANCE

/**
  * ------------------------------------------------------------------
  * Parity: header, stripe table, dirty bitmap, capacity and the
  * background work which calculates the parity (see tdisk_parity.h).
  *
  * The stripes are made of logical sectors, the parity sectors are hidden
  * logical sectors of the parity reserve. Moving a sector to another disk
  * (optimizer, initial optimization) doesn't change its content, so the
  * parity stays valid, as long as the members of a stripe stay on
  * different disks (td_par_swap_ok, used by the optimizer).
  *
  * Rules which keep the parity correct after a crash:
  *  - Before the content or the membership of a sector which is part of a
  *    stripe changes (write, discard, merge) the dirty bit of its stripe is
  *    set and written to P+1 devices (td_par_commit_bits).
  *  - The dirty bit of a stripe is only cleared (td_par_checkpoint) after the
  *    parity is written, the stripe table is written and all devices are
  *    flushed.
  *  - After a crash the dirty stripes are calculated again. A stripe table which
  *    doesn't fit the data is corrected when it is loaded (td_par_attach).
  * Everything which changes the parity state runs in the worker thread
  * (or while the tDisk is quiesced).
  * ------------------------------------------------------------------
 **/

/**
  * How long (in seconds) a block which waits for its parity may wait, before
  * the parity is also calculated while the tDisk is busy
 **/
static unsigned int td_parity_max_delay = 30;
module_param_named(parity_max_delay, td_parity_max_delay, uint, 0644);
MODULE_PARM_DESC(parity_max_delay, "Seconds until parity is also calculated under load (default 30)");

/**
  * Amount of stripes which are processed in one step of the background work
  * (eight times as much while the tDisk is idle)
 **/
static unsigned int td_parity_batch = 16;
module_param_named(parity_batch, td_parity_batch, uint, 0644);
MODULE_PARM_DESC(parity_batch, "Stripes per step of the parity work (default 16)");

/**
  * Placement of new parity blocks: 0 = on the disks with the most free
  * blocks, 1 = also prefer slow disks (the fast disks stay free for data)
 **/
static unsigned int td_parity_placement = 1;
module_param_named(parity_placement, td_parity_placement, uint, 0644);
MODULE_PARM_DESC(parity_placement, "0 = parity on the disks with the most free space, 1 = prefer slow disks (default)");

/**
  * Headroom in percent of the capacity with parity: the visible size of a
  * new tDisk with parity is smaller by this (see td_par_apply_capacity).
  * It is 0 by default: the stripes are built from the blocks where the data
  * is, if the parity reserve isn't enough for this the free sectors of the
  * cache reserve are used for the parity (the cache gets smaller when the
  * tDisk is almost full). Used when a tDisk is created (the size is stored
  * in the header).
 **/
static unsigned int td_parity_headroom = 0;
module_param_named(parity_headroom, td_parity_headroom, uint, 0644);
MODULE_PARM_DESC(parity_headroom, "Capacity reserved in percent (default 0, the cache is used if needed)");

/**
  * New data is spread over the disks (1, default): a sector which gets
  * data for the first time and doesn't go to the cache of the fastest
  * device (initial optimization) is stored on the disk with the fewest
  * blocks waiting for their parity, so the stripes get K data blocks.
 **/
static unsigned int td_parity_spread = 1;
module_param_named(parity_spread, td_parity_spread, uint, 0644);
MODULE_PARM_DESC(parity_spread, "Spread new data over the disks so the stripes get wide (default 1)");

/**
  * Returns the layout of the header area of the tDisk
 **/
static void td_par_get_layout(struct tdisk *td, struct td_par_layout *l)
{
	td_par_layout(l, td->index_offset_byte, td->max_sectors, sizeof(struct sector_index), td->par_width);
}

/**
  * Frees the given parity state
 **/
static void td_par_destroy(struct td_par_ctx *c, u8 *dirty_bits)
{
	vfree(dirty_bits);
	if(!c)return;

	vfree(c->map);
	vfree(c->members);
	vfree(c->used);
	vfree(c);
}

static void td_par_free(struct tdisk *td)
{
	struct td_par_ctx *c = td->par;
	u8 *bits = td->par_dirty_bits;

	td->par = NULL;
	td->par_dirty_bits = NULL;
	td_par_destroy(c, bits);

	vfree(td->par_table_dirty);
	vfree(td->par_done);
	vfree(td->par_buf_a);
	vfree(td->par_buf_b);
	td->par_table_dirty = NULL;
	td->par_done = NULL;
	td->par_buf_a = NULL;
	td->par_buf_b = NULL;
	td->par_table_dirty_count = 0;
	td->par_done_count = 0;
	td->par_dirty_groups = 0;
	td->par_bits_uncommitted = false;
	td->par_work_since = 0;
	td->par_pending_stuck = 0;
	td->par_full_sig = 0;
}

static void td_fill_par_header(struct tdisk *td, struct tdisk_header *header, const struct td_internal_device *device)
{
	struct td_par_layout l;

	td_par_get_layout(td, &l);
	memset(&header->par, 0, sizeof(header->par));
	header->par.parity = (u8)td->par_parity;
	header->par.width = (u8)td->par_width;
	header->par.state = device->par_state;
	header->par.generation = td->generation;
	header->par.max_stripes = l.max_stripes;
	header->par.group_shift = l.group_shift;
}

/**
  * Sets format and checksum of the header. All other values must be set.
 **/
static void td_par_seal_header(struct tdisk_header *header)
{
	header->par.format = TD_PAR_FORMAT;
	header->par.crc = 0;
	header->par.crc = td_crc32(0, header, sizeof(struct tdisk_header));
}

/**
  * Checks the parity part of the header of a device which was read and
  * takes over the configuration if it is the first device of the tDisk.
 **/
static int td_par_adopt_header(struct tdisk *td, const struct tdisk_header *header, bool first_device)
{
	const struct td_par_hdr *p = &header->par;

	if(first_device)
	{
		if(p->parity)
		{
#ifndef USE_PARITY
			printk(KERN_ERR "tDisk: The device uses parity but this module was built without parity support\n");
			return -EPROTONOSUPPORT;
#else
			if(p->parity > TD_PAR_MAX_PARITY || p->width <= p->parity || p->width > TD_PAR_MAX_WIDTH)
			{
				printk(KERN_ERR "tDisk: Invalid parity configuration in the header: P=%u width=%u\n", p->parity, p->width);
				return -EINVAL;
			}
#endif
		}

		td->par_parity = p->parity;
		td->par_width = p->parity ? p->width : 0;
		td->par_from_header = true;
		td->generation = p->generation;
		return 0;
	}

	if(p->parity != td->par_parity || (p->parity && p->width != td->par_width))
	{
		printk(KERN_ERR "tDisk: The parity configuration of the device (P=%u width=%u) doesn't match the tDisk (P=%u width=%u)\n", p->parity, p->width, td->par_parity, td->par_width);
		return -EINVAL;
	}

	return 0;
}

/** Amount of pairs of stripes which are merged at once **/
#define TD_PAR_MERGE_BATCH 64u

/** Amount of chunks which are read and written at once (1 MiB) **/
#define TD_PAR_CHUNK_BATCH 256u

/**
  * Reads the dirty bitmap of the given device (it is added to the one
  * which was already read: a stripe is dirty if one of the copies says so)
  * and, if table is set, the stripe table. They are stored in
  * td->par_loaded_bits and td->par_loaded. A chunk of the stripe table which
  * is not valid only loses its stripes: the data of them is then pending.
 **/
static void td_par_read_regions(struct tdisk *td, struct td_internal_device *device, bool table)
{
	struct td_par_layout l;
	u8 *buf;
	u32 chunk;
	u32 bad = 0;
	size_t i;

	if(!td->par_parity)return;

	td_par_get_layout(td, &l);
	if(!td->par_loaded_bits)td->par_loaded_bits = vzalloc(l.bitmap_alloc ? (size_t)l.bitmap_alloc : 1);
	if(!td->par_loaded_bits)
	{
		printk(KERN_ERR "tDisk: Not enough memory for the dirty bitmap\n");
		return;
	}

	if(l.bitmap_alloc <= UINT_MAX)
	{
		buf = vmalloc((size_t)l.bitmap_alloc);
		if(buf)
		{
			if(read_data(device, buf, (loff_t)l.bitmap_off, (unsigned int)l.bitmap_alloc) == 0)
			{
				for(i = 0; i < (size_t)l.bitmap_bytes; ++i)td->par_loaded_bits[i] |= buf[i];
			}
			else printk(KERN_WARNING "tDisk: Can't read the dirty bitmap of a device\n");
			vfree(buf);
		}
	}

	if(!table)return;

	vfree(td->par_loaded);
	td->par_loaded = vzalloc((size_t)l.max_stripes * td->par_width * sizeof(struct td_par_member));
	buf = vmalloc((size_t)TD_PAR_CHUNK_BATCH * TD_PAR_CHUNK);
	if(!td->par_loaded || !buf)
	{
		printk(KERN_ERR "tDisk: Not enough memory for the stripe table\n");
		vfree(td->par_loaded);
		td->par_loaded = NULL;
		vfree(buf);
		return;
	}

	for(chunk = 0; chunk < l.table_chunks; chunk += TD_PAR_CHUNK_BATCH)
	{
		u32 n = min_t(u32, TD_PAR_CHUNK_BATCH, l.table_chunks - chunk);
		u32 j;

		if(read_data(device, buf, (loff_t)(l.table_off + (u64)chunk * TD_PAR_CHUNK), n * TD_PAR_CHUNK))
		{
			bad += n;
			continue;
		}

		for(j = 0; j < n; ++j)
			if(td_par_chunk_unpack(td->par_loaded, l.max_stripes, td->par_width, chunk + j, buf + (size_t)j * TD_PAR_CHUNK))bad++;
	}
	vfree(buf);

	if(bad)printk(KERN_WARNING "tDisk: %u chunks of the stripe table are not valid. The data of their stripes is not protected until it is protected again\n", bad);
}

/**
  * Writes the whole stripe table and the dirty bitmap to the given device
 **/
static int td_par_write_regions(struct tdisk *td, struct td_internal_device *device)
{
	struct td_par_layout l;
	u8 *buf;
	u32 chunk;
	int ret = 0;

	if(!td->par)return 0;

	td_par_get_layout(td, &l);
	if(l.bitmap_alloc > UINT_MAX)return -EFBIG;

	buf = vmalloc((size_t)TD_PAR_CHUNK_BATCH * TD_PAR_CHUNK);
	if(!buf)return -ENOMEM;

	for(chunk = 0; chunk < l.table_chunks && !ret; chunk += TD_PAR_CHUNK_BATCH)
	{
		u32 n = min_t(u32, TD_PAR_CHUNK_BATCH, l.table_chunks - chunk);
		u32 j;

		for(j = 0; j < n; ++j)td_par_chunk_pack(td->par->members, l.max_stripes, td->par_width, chunk + j, buf + (size_t)j * TD_PAR_CHUNK);
		ret = write_data(device, buf, (loff_t)(l.table_off + (u64)chunk * TD_PAR_CHUNK), n * TD_PAR_CHUNK);
	}
	vfree(buf);

	if(!ret && l.bitmap_alloc)ret = write_data(device, td->par_dirty_bits, (loff_t)l.bitmap_off, (unsigned int)l.bitmap_alloc);
	if(ret)printk(KERN_ERR "tDisk: Error writing the stripe table: %d\n", ret);

	return ret;
}

/**
  * Everything which changed was written to all devices
 **/
static void td_par_regions_written(struct tdisk *td)
{
	struct td_par_layout l;

	if(!td->par)return;

	td_par_get_layout(td, &l);
	memset(td->par_table_dirty, 0, (l.table_chunks + 7) / 8 + 1);
	td->par_table_dirty_count = 0;
	td->par_bits_uncommitted = false;
}

/** Marks the chunk of the stripe table which contains the given stripe as changed **/
static void td_par_mark_table(struct tdisk *td, u32 stripe)
{
	u32 chunk = stripe / td_par_spc(td->par_width);

	if(!(td->par_table_dirty[chunk >> 3] & (1u << (chunk & 7))))
	{
		td->par_table_dirty[chunk >> 3] |= (u8)(1u << (chunk & 7));
		td->par_table_dirty_count++;
	}

	//The stripes changed, maybe they can be merged now
	td->par_merge_idle = false;
}

/** Remembers when the work started to wait **/
static void td_par_note_work(struct tdisk *td)
{
	if(!td->par_work_since)td->par_work_since = jiffies ? jiffies : 1;
}

/**
  * Chooses the "want" fastest devices which are ready. Returns how many were found
 **/
static unsigned int td_par_pick_devices(struct tdisk *td, unsigned int want, tdisk_index *out)
{
	bool taken[TDISK_MAX_PHYSICAL_DISKS] = {false};
	unsigned int n;

	for(n = 0; n < want; ++n)
	{
		tdisk_index best = 0;
		tdisk_index i;

		for(i = 1; i <= td->internal_devices_count; ++i)
		{
			if(taken[i-1] || !device_is_ready(&td->internal_devices[i-1]))continue;
			if(!best || td_get_device_performance(&td->internal_devices[i-1]) < td_get_device_performance(&td->internal_devices[best-1]))best = i;
		}

		if(!best)break;
		taken[best-1] = true;
		out[n] = best;
	}

	return n;
}

/**
  * Writes the pages [lo_page, hi_page] of the dirty bitmap to the P+1
  * fastest devices
 **/
static int td_par_write_bitmap_pages(struct tdisk *td, u32 lo_page, u32 hi_page, bool flush)
{
	struct td_par_layout l;
	tdisk_index dev[TD_PAR_MAX_PARITY + 1];
	unsigned int n;
	unsigned int i;
	int ret = 0;

	td_par_get_layout(td, &l);
	if(!l.bitmap_alloc)return 0;
	if(hi_page >= l.bitmap_alloc / TD_PAR_CHUNK)hi_page = (u32)(l.bitmap_alloc / TD_PAR_CHUNK) - 1;

	n = td_par_pick_devices(td, td->par_parity + 1, dev);
	if(n == 0)return -EIO;

	for(i = 0; i < n; ++i)
	{
		struct td_internal_device *device = &td->internal_devices[dev[i]-1];
		int r = write_data(device, td->par_dirty_bits + (size_t)lo_page * TD_PAR_CHUNK, (loff_t)(l.bitmap_off + (u64)lo_page * TD_PAR_CHUNK), (hi_page - lo_page + 1) * TD_PAR_CHUNK);

		if(!r && flush)
		{
			r = flush_device(device);
			if(r == -EINVAL)r = 0;
		}
		if(r)
		{
			printk_ratelimited(KERN_ERR "tDisk: Error writing the dirty bitmap: %d\n", r);
			ret = -EIO;
		}
	}

	return ret;
}

/**
  * Writes the new dirty bits to the devices. Must be called (and succeed)
  * before the blocks of the stripes are changed
 **/
static int td_par_commit_bits(struct tdisk *td)
{
	int ret;

	if(!td->par_bits_uncommitted)return 0;

	ret = td_par_write_bitmap_pages(td, td->par_bits_lo / TD_PAR_CHUNK, td->par_bits_hi / TD_PAR_CHUNK, true);
	if(!ret)td->par_bits_uncommitted = false;

	return ret;
}

/**
  * The stripe is going to change (or its parity is not valid): its dirty bit
  * is set (not written yet, see td_par_commit_bits)
 **/
static void td_par_mark_dirty(struct tdisk *td, u32 stripe)
{
	u32 group = stripe / td->par_dirty.group_size;
	u32 byte = group >> 3;

	if(td->par_done[byte] & (1u << (group & 7)))
	{
		td->par_done[byte] &= (u8)~(1u << (group & 7));
		td->par_done_count--;
	}

	if(td_par_bm_set(&td->par_dirty, stripe))
	{
		td->par_dirty_groups++;
		if(!td->par_bits_uncommitted)
		{
			td->par_bits_lo = byte;
			td->par_bits_hi = byte;
			td->par_bits_uncommitted = true;
		}
		else
		{
			if(byte < td->par_bits_lo)td->par_bits_lo = byte;
			if(byte > td->par_bits_hi)td->par_bits_hi = byte;
		}
	}

	td_par_note_work(td);
}

/**
  * Calculates the parity of a stripe (P=1: XOR of the data blocks) and
  * writes it
 **/
static int td_par_compute_stripe(struct tdisk *td, u32 stripe)
{
	struct td_par_ctx *c = td->par;
	unsigned int k = td_par_k(c);
	unsigned int i;
	const struct sector_index *pe;
	struct td_internal_device *device;
	u64 pl = td_par_member_logical(c, stripe, k);
	int ret;

	if(pl >= td->max_sectors)return -EINVAL;
	pe = &td->indices[pl];
	if(!pe->disk || pe->disk > td->internal_devices_count)return -EINVAL;

	memset(td->par_buf_a, 0, td->blocksize);
	for(i = 0; i < k; ++i)
	{
		u64 l = td_par_member_logical(c, stripe, i);
		const struct sector_index *e;

		if(l == TD_PAR_NO_SECTOR)continue;
		if(l >= td->max_sectors)return -EINVAL;
		e = &td->indices[l];
		if(!e->disk || e->disk > td->internal_devices_count)return -EINVAL;
		device = &td->internal_devices[e->disk-1];
		ret = read_data(device, td->par_buf_b, (loff_t)e->sector * td->blocksize, td->blocksize);
		device->bytes_read -= td->blocksize;
		if(ret)return ret;
		td_par_xor(td->par_buf_a, td->par_buf_b, td->blocksize);
	}

	device = &td->internal_devices[pe->disk-1];
	ret = write_data(device, td->par_buf_a, (loff_t)pe->sector * td->blocksize, td->blocksize);
	device->bytes_written -= td->blocksize;

	return ret;
}

/**
  * Returns true if there is something to do for the parity: stripes to be
  * built, to be calculated or data to be written
 **/
static bool td_par_has_work(struct tdisk *td)
{
	u64 pending;

	if(!td->par || td->par_failed || td->par_parity != 1)return false;
	if(td->par_dirty_groups || td->par_table_dirty_count || !td->par_merge_idle)return true;

	pending = td_par_pending_total(td->par);
	return pending && pending != td->par_pending_stuck;
}

/**
  * Makes the work of the parity persistent: the changed chunks of the stripe
  * table are written to all devices, the dirty bits, then all devices are
  * flushed. Only after that the dirty bits of the calculated stripes are
  * cleared.
 **/
static int td_par_checkpoint(struct tdisk *td)
{
	struct td_par_layout l;
	u8 *buf;
	u32 chunk;
	u32 group;
	u32 lo = 0;
	u32 hi = 0;
	bool cleared = false;
	tdisk_index i;
	int ret = 0;

	td_par_get_layout(td, &l);

	//The dirty bits of new or changed stripes must be on the devices before
	//their entries in the stripe table: otherwise a crash in between leaves a
	//stripe which is clean but has no valid parity
	ret = td_par_commit_bits(td);
	if(ret)
	{
		printk_ratelimited(KERN_ERR "tDisk: Error writing the dirty bitmap: %d\n", ret);
		return ret;
	}

	if(td->par_table_dirty_count)
	{
		buf = vmalloc(TD_PAR_CHUNK);
		if(!buf)return -ENOMEM;

		for(chunk = 0; chunk < l.table_chunks; ++chunk)
		{
			if(!(td->par_table_dirty[chunk >> 3] & (1u << (chunk & 7))))continue;

			td_par_chunk_pack(td->par->members, l.max_stripes, td->par_width, chunk, buf);
			for(i = 1; i <= td->internal_devices_count; ++i)
			{
				if(!device_is_ready(&td->internal_devices[i-1]))continue;
				if(write_data(&td->internal_devices[i-1], buf, (loff_t)(l.table_off + (u64)chunk * TD_PAR_CHUNK), TD_PAR_CHUNK))ret = -EIO;
			}
		}
		vfree(buf);
	}

	if(!ret)ret = td_flush_devices(td);
	if(ret)
	{
		printk_ratelimited(KERN_ERR "tDisk: Error writing the parity state: %d\n", ret);
		return ret;
	}

	memset(td->par_table_dirty, 0, (l.table_chunks + 7) / 8 + 1);
	td->par_table_dirty_count = 0;

	if(td->par_done_count)
	{
		for(group = 0; group < td->par_dirty.groups; ++group)
		{
			if(!(td->par_done[group >> 3] & (1u << (group & 7))))continue;

			td->par_done[group >> 3] &= (u8)~(1u << (group & 7));
			if(td->par_dirty.bits[group >> 3] & (1u << (group & 7)))
			{
				td_par_bm_clear_group(&td->par_dirty, group);
				td->par_dirty_groups--;
			}
			if(!cleared || (group >> 3) < lo)lo = group >> 3;
			if(!cleared || (group >> 3) > hi)hi = group >> 3;
			cleared = true;
		}
		td->par_done_count = 0;

		//A lost write of the cleared bits only means a stripe is calculated again
		if(cleared)td_par_write_bitmap_pages(td, lo / TD_PAR_CHUNK, hi / TD_PAR_CHUNK, false);
	}

	return 0;
}

/**
  * The background work of the parity: puts blocks with data into stripes,
  * calculates the parity of dirty stripes and makes the result persistent.
  * budget is the amount of stripes to process. Returns true if there is more
  * to do. Runs in the worker thread.
 **/
static bool td_par_work(struct tdisk *td, unsigned int budget)
{
	struct td_par_ctx *c = td->par;
	unsigned int count = 0;
	unsigned int alloc = 0;
	unsigned int alloc_budget;
	unsigned int rebalanced = 0;
	u32 group;
	u32 scanned = 0;

	if(!c || td->par_failed || td->par_parity != 1)return false;

	//The data of asynchronous requests which are in flight is not on the devices yet
	if(atomic_read(&td->async_inflight) != 0)return true;

	//1. The parity of the dirty stripes is calculated
	group = td->par_cursor;
	while(count < budget && td->par_dirty_groups > td->par_done_count && scanned <= td->par_dirty.groups)
	{
		u32 first;
		u32 stripe;
		u32 end;

		group = td_par_bm_next(&td->par_dirty, group);
		if(group >= td->par_dirty.groups)
		{
			group = 0;
			scanned++;
			continue;
		}
		if(td->par_done[group >> 3] & (1u << (group & 7)))
		{
			group++;
			continue;
		}

		first = group * td->par_dirty.group_size;
		end = min_t(u32, first + td->par_dirty.group_size, c->max_stripes);
		for(stripe = first; stripe < end; ++stripe)
		{
			int ret;

			if(!c->used[stripe])continue;

			ret = td_par_compute_stripe(td, stripe);
			if(ret)
			{
				printk(KERN_ERR "tDisk: Can't calculate the parity of stripe %u: %d. The parity is stopped\n", stripe, ret);
				td->par_failed = true;
				return false;
			}
			td->par_stripes_computed++;
			count++;
		}

		td->par_done[group >> 3] |= (u8)(1u << (group & 7));
		td->par_done_count++;
		group++;
	}
	td->par_cursor = group;

	//2. Blocks with data become part of stripes. They get some of the budget even if
	//the parity of many stripes is still to be calculated
	alloc_budget = max(budget - min(count, budget), budget / 4);
	while(alloc < alloc_budget)
	{
		u64 pending = td_par_pending_total(c);
		u32 stripe;

		if(!pending || pending == td->par_pending_stuck)break;

		stripe = td_par_alloc_stripe(c);
		if(stripe == TD_PAR_NO_STRIPE)
		{
			u64 x;
			u64 r;

			//The budget of this step is used up: continue with the next step
			if(rebalanced >= alloc_budget)break;

			//The free reserve is not on the right disks: a free reserve sector is moved
			//to a disk which has none (the data of a pending sector may be copied for this)
			if(td_par_rebalance_pick(c, &x, &r))
			{
				rebalanced++;
				if(td_swap_sectors(td, x, &td->indices[x], r, &td->indices[r], true))
				{
					printk_ratelimited(KERN_WARNING "tDisk: Error moving sectors %llu and %llu for the parity\n", x, r);
					td->par_pending_stuck = pending;
					break;
				}
				continue;
			}

			//Try again when something changed
			td->par_pending_stuck = pending;
			break;
		}

		td_par_mark_table(td, stripe);
		td_par_mark_dirty(td, stripe);
		alloc++;
	}


	//3. Stripes with fewer than K data blocks (e.g. data which arrived on one
	//disk only) are merged, so their parity blocks get free again
	if(!td->par_merge_idle)
	{
		u32 pairs[TD_PAR_MERGE_BATCH][2];
		unsigned int npairs = 0;
		unsigned int i;
		unsigned int j;
		unsigned int tries = 0;

		//Collect pairs which don't overlap
		while(npairs < TD_PAR_MERGE_BATCH && tries++ < 4 * TD_PAR_MERGE_BATCH)
		{
			u32 a;
			u32 b;
			u64 move;
			unsigned int to;
			unsigned int steps;
			int r;
			bool wrapped;
			bool overlap = false;

			if(!td_par_find_merge(c, &td->par_merge_cursor, 1024, 64, &a, &b, &wrapped))
			{
				if(wrapped)
				{
					//A whole pass without a merge: nothing to do until the stripes change
					if(!td->par_merge_found && !npairs)td->par_merge_idle = true;
					td->par_merge_found = false;
				}
				break;
			}

			for(j = 0; j < npairs; ++j)
				if(pairs[j][0] == a || pairs[j][1] == a || pairs[j][0] == b || pairs[j][1] == b)overlap = true;
			if(overlap)continue;

			//A member which is on a disk of the other stripe is moved first. Moving a
			//sector doesn't change its content, so the parity of both stripes stays valid
			r = td_par_merge_prepare(c, &a, &b, &move, &to);
			steps = 0;
			while(r == 1 && steps++ <= c->width)
			{
				u64 x = td_par_find_nonmember(c, to);

				if(x == TD_PAR_NO_SECTOR || !td_par_swap_ok(c, move, x))break;
				if(td_swap_sectors(td, move, &td->indices[move], x, &td->indices[x], true))
				{
					printk_ratelimited(KERN_WARNING "tDisk: Error moving sectors %llu and %llu for the parity\n", move, x);
					break;
				}
				r = td_par_merge_prepare(c, &a, &b, &move, &to);
			}
			if(r != 0)continue;

			pairs[npairs][0] = a;
			pairs[npairs][1] = b;
			npairs++;
		}

		if(npairs)
		{
			//The stripes are dirty (on the devices) before their membership changes
			for(i = 0; i < npairs; ++i)
			{
				td_par_mark_dirty(td, pairs[i][0]);
				td_par_mark_dirty(td, pairs[i][1]);
			}
			if(td_par_commit_bits(td))
			{
				td->par_failed = true;
				return false;
			}

			for(i = 0; i < npairs; ++i)
			{
				if(!td_par_can_merge(c, pairs[i][0], pairs[i][1]))continue;
				td_par_merge(c, pairs[i][0], pairs[i][1]);
				td_par_mark_table(td, pairs[i][0]);
				td_par_mark_table(td, pairs[i][1]);
			}
			td->par_merge_found = true;
			td->par_pending_stuck = 0;
		}
	}

	//4. Make the result persistent
	if(td->par_done_count || td->par_table_dirty_count || td->par_bits_uncommitted)
	{
		if(td_par_checkpoint(td))
		{
			td->par_failed = true;
			return false;
		}
	}

	if(td_par_has_work(td))return true;

	td->par_work_since = 0;
	return false;
}

/**
  * Returns true if parity work was waiting longer than parity_max_delay
 **/
static bool td_par_overdue(struct tdisk *td)
{
	unsigned long limit;

	if(!td->par || !td->par_work_since)return false;

	limit = td->par_work_since + (unsigned long)READ_ONCE(td_parity_max_delay) * HZ;
	return time_after(jiffies, limit);
}

/**
  * The parity state of a logical sector (TD_LS_FREE without parity)
 **/
static u8 td_par_lstate(const struct tdisk *td, sector_t logical)
{
	if(!td->par)return TD_LS_FREE;

	return td_par_state(td->par, logical);
}

/**
  * Returns true if the logical sector doesn't contain data which has to be
  * kept when it is moved: a hidden sector (cache or parity reserve) which is
  * not a parity sector
 **/
static bool td_sector_is_empty(const struct tdisk *td, sector_t logical)
{
	return logical >= td->size_blocks && !td_ls_is_parity(td_par_lstate(td, logical));
}

/**
  * The block of a logical sector moved to another disk (the index entry was
  * changed): the counters of the parity follow it
 **/
static void td_par_sector_moved(struct tdisk *td, sector_t logical, tdisk_index old_disk, tdisk_index new_disk)
{
	if(td->par)td_par_disk_changed(td->par, logical, old_disk, new_disk);
}

#ifdef MOVE_SECTORS
/**
  * Used by the optimizer: the blocks of two sectors may only be exchanged if
  * the members of every stripe stay on different disks
 **/
static bool td_par_swap_ok_cb(const void *ctx, uint64_t a, uint64_t b)
{
	const struct tdisk *td = ctx;

	return !td->par || td_par_swap_ok(td->par, a, b);
}

/**
  * Used by the optimizer: parity sectors are cold (they belong on the slow
  * disks), also if they are in the cache reserve
 **/
static bool td_par_cold_cb(const void *ctx, uint64_t logical)
{
	const struct tdisk *td = ctx;

	return td->par && td_ls_is_parity(td_par_state(td->par, logical));
}
#endif //MOVE_SECTORS

/** Changes whenever something happens which can help the admission of new data **/
static u64 td_par_full_signature(const struct td_par_ctx *c)
{
	return (td_par_free_total(c) << 40) ^ (td_par_pending_total(c) << 20) ^ c->used_stripes;
}

/**
  * Admission of n_new sectors which get data for the first time (see
  * td_par_admit): if there is not enough free parity reserve, the parity
  * work is done right now (stripes are built, merged and the reserve is
  * moved). If that doesn't help the write is refused with -ENOSPC, so data
  * which can't be protected is never accepted. The work is only tried
  * again if something changed since it didn't help the last time.
 **/
static int td_par_admission(struct tdisk *td, u64 n_new)
{
	struct td_par_ctx *c = td->par;
	unsigned int tries = 0;

	if(td_par_admit(c, n_new))return 0;

	if(td_par_full_signature(c) != td->par_full_sig)
	{
		//The parity work reads the blocks of the stripes: asynchronous writes must be finished
		while(atomic_read(&td->async_inflight) != 0)msleep(1);

		while(!td_par_admit(c, n_new) && tries++ < 256)
			if(!td_par_work(td, 8 * max(1u, READ_ONCE(td_parity_batch))))break;

		if(td_par_admit(c, n_new))return 0;
		td->par_full_sig = td_par_full_signature(c);
	}

	printk_ratelimited(KERN_WARNING "tDisk: No space for the parity of new data (%llu blocks wait for their parity, %llu free parity blocks). Write refused\n", td_par_pending_total(c), td_par_free_total(c));
	return -ENOSPC;
}

/**
  * Returns true if the disk is one of the fastest devices and there are
  * slower ones (then it holds the cache which gets new data first)
 **/
static bool td_on_fastest_device(struct tdisk *td, tdisk_index disk)
{
	unsigned long long perf;
	unsigned long long min = ULLONG_MAX;
	unsigned long long max = 0;
	tdisk_index i;

	if(!disk || disk > td->internal_devices_count)return false;
	perf = td_get_device_performance(&td->internal_devices[disk-1]);

	for(i = 1; i <= td->internal_devices_count; ++i)
	{
		unsigned long long p = td_get_device_performance(&td->internal_devices[i-1]);

		if(p < min)min = p;
		if(p > max)max = p;
	}

	return perf == min && max > min;
}

/**
  * The blocks of two logical sectors which don't contain data are exchanged
  * (only the index changes, like the initial optimization does)
 **/
static void td_swap_empty_sectors(struct tdisk *td, sector_t a, sector_t b)
{
	tdisk_index disk_a = td->indices[a].disk;
	tdisk_index disk_b = td->indices[b].disk;

	swap(td->indices[a].disk, td->indices[b].disk);
	swap(td->indices[a].sector, td->indices[b].sector);
	td_par_sector_moved(td, a, disk_a, disk_b);
	td_par_sector_moved(td, b, disk_b, disk_a);

	td_write_index_to_disk(td, a, disk_a);
	td_write_index_to_disk(td, b, disk_a);
	td_write_index_to_disk(td, a, disk_b);
	td_write_index_to_disk(td, b, disk_b);
}

/**
  * A request is about to write (or discard) logical sectors: sectors which
  * get data for the first time are admitted (td_par_admission) and PENDING
  * afterwards (where they are stored is decided by td_map_position), the stripes of sectors which are
  * members get dirty. The dirty bits are on the devices before anything is
  * written.
 **/
static int td_par_prepare_request(struct tdisk *td, struct request *rq)
{
	u64 first;
	u64 last;
	u64 bytes = blk_rq_bytes(rq);
	u64 n_new = 0;
	bool discard = rq_is_discard(rq);
	sector_t sector;
	int ret;

	if(!td->par || !(rq_is_write(rq) || discard) || !bytes)return 0;

	first = div64_u64((u64)blk_rq_pos(rq) << 9, td->blocksize);
	last = div64_u64(((u64)blk_rq_pos(rq) << 9) + bytes - 1, td->blocksize);

	if(!discard)
	{
		for(sector = first; sector <= last && sector < td->size_blocks; ++sector)
			if(td_par_state(td->par, sector) == TD_LS_FREE)n_new++;

		if(n_new)
		{
			ret = td_par_admission(td, n_new);
			if(ret)return ret;
		}
	}

	for(sector = first; sector <= last && sector < td->size_blocks; ++sector)
	{
		u8 slot = td_par_state(td->par, sector);

		if(td_ls_is_data(slot))td_par_mark_dirty(td, td->par->map[sector].stripe);
		else if(slot == TD_LS_FREE && !discard && td_par_mark_pending(td->par, sector))td_par_note_work(td);
	}

	return td_par_commit_bits(td);
}

/**
  * Sets the preference of the disks for new parity blocks (see parity_placement):
  * the weight of a disk is 1 + the amount of faster disks
 **/
static void td_par_set_weights(struct tdisk *td)
{
	unsigned int d;
	unsigned int e;

	if(!td->par)return;

	for(d = 0; d < td->par->ndisks; ++d)
	{
		u32 weight = 1;

		if(READ_ONCE(td_parity_placement))
		{
			unsigned long long perf = td_get_device_performance(&td->internal_devices[d]);

			for(e = 0; e < td->par->ndisks; ++e)
				if(td_get_device_performance(&td->internal_devices[e]) < perf)weight++;
		}
		td->par->disk[d].weight = weight;
	}
}

/**
  * Creates the parity state in memory from the sector indices (visible
  * sectors which contain data are PENDING) and the stripe table which was
  * loaded from the disk (td->par_loaded) or which existed before. The tDisk
  * must be quiesced.
 **/
static int td_par_build(struct tdisk *td)
{
	struct td_par_layout l;
	struct td_par_ctx *c;
	struct td_par_ctx *old = td->par;
	u8 *old_bits = td->par_dirty_bits;
	struct td_par_bitmap old_bm = td->par_dirty;
	unsigned int changed;
	sector_t sector;

	td->par = NULL;
	td->par_dirty_bits = NULL;
	vfree(td->par_table_dirty);
	vfree(td->par_done);
	vfree(td->par_buf_a);
	vfree(td->par_buf_b);
	td->par_table_dirty = NULL;
	td->par_done = NULL;
	td->par_buf_a = NULL;
	td->par_buf_b = NULL;

	if(!td->par_parity || !td_is_ready(td))
	{
		td_par_destroy(old, old_bits);
		return 0;
	}

	td_par_get_layout(td, &l);

	c = vzalloc(sizeof(struct td_par_ctx));
	if(!c)goto out_nomem;

	c->ndisks = td->internal_devices_count;
	c->parity = td->par_parity;
	c->width = td->par_width;
	c->idx = td->indices;
	c->nsectors = td->max_sectors;
	c->size_blocks = td->size_blocks;
	c->reserve_start = td->par_cache_end > td->size_blocks ? td->par_cache_end : td->size_blocks;
	c->max_stripes = l.max_stripes;
	c->map = vzalloc((size_t)td->max_sectors * sizeof(struct td_par_ls));
	c->members = vzalloc((size_t)l.max_stripes * c->width * sizeof(struct td_par_member));
	c->used = vzalloc(l.max_stripes);
	td->par_dirty_bits = vzalloc(l.bitmap_alloc ? (size_t)l.bitmap_alloc : 1);
	td->par_done = vzalloc(l.bitmap_alloc ? (size_t)l.bitmap_alloc : 1);
	td->par_table_dirty = vzalloc((l.table_chunks + 7) / 8 + 1);
	td->par_buf_a = vmalloc(td->blocksize);
	td->par_buf_b = vmalloc(td->blocksize);
	td->par = c;
	if(!c->map || !c->members || !c->used || !td->par_dirty_bits || !td->par_done || !td->par_table_dirty || !td->par_buf_a || !td->par_buf_b)goto out_nomem;

	td_par_init(c);
	td_par_set_weights(td);

	//Visible sectors which contain data are not part of a stripe yet
	for(sector = 0; sector < td->size_blocks; ++sector)
		if(td->indices[sector].disk && SECTOR_USED(td->indices[sector].access))td_par_mark_pending(c, sector);

	td_par_bm_init(&td->par_dirty, td->par_dirty_bits, l.max_stripes, 1u << l.group_shift);

	if(td->par_loaded)
	{
		//Table of the disk
		memcpy(c->members, td->par_loaded, (size_t)l.max_stripes * c->width * sizeof(struct td_par_member));
		vfree(td->par_loaded);
		td->par_loaded = NULL;
	}
	else if(old)
	{
		//The tDisk grew: the table stays the same, the groups of the bitmap can differ
		uint32_t s;
		uint32_t n = old->max_stripes < c->max_stripes ? old->max_stripes : c->max_stripes;

		memcpy(c->members, old->members, (size_t)n * c->width * sizeof(struct td_par_member));
		for(s = 0; s < n; ++s)
			if(td_par_bm_test(&old_bm, s))td_par_bm_set(&td->par_dirty, s);
	}

	if(td->par_loaded_bits)
	{
		//Dirty bits of the devices
		size_t i;

		for(i = 0; i < (size_t)l.bitmap_bytes; ++i)td->par_dirty_bits[i] |= td->par_loaded_bits[i];
		vfree(td->par_loaded_bits);
		td->par_loaded_bits = NULL;
	}
	td_par_destroy(old, old_bits);

	changed = td_par_attach(c, &td->par_dirty);
	if(changed)printk(KERN_WARNING "tDisk: %u stripes of the stripe table were not valid. Their parity needs to be calculated again\n", changed);

	//Everything is written again at the next checkpoint
	memset(td->par_table_dirty, 0xFF, (l.table_chunks + 7) / 8 + 1);
	td->par_table_dirty_count = l.table_chunks;
	td->par_dirty_groups = td_par_bm_count(&td->par_dirty);
	td->par_done_count = 0;
	td->par_cursor = 0;
	td->par_pending_stuck = 0;
	td->par_work_since = 0;
	td->par_bits_uncommitted = false;
	td->par_merge_cursor = 0;
	td->par_merge_found = false;
	td->par_merge_idle = false;
	if(td_par_has_work(td))td_par_note_work(td);

	return 0;

 out_nomem:
	printk(KERN_ERR "tDisk: Not enough memory for the parity state. The data is NOT protected!\n");
	td_par_free(td);
	td_par_destroy(old, old_bits);
	return -ENOMEM;
}

/**
  * Limits the size of the tDisk to the capacity which is left for data
  * if every stripe needs P blocks on different disks for the parity.
  * The cache reserve (percent_cache of every device) is kept free on top
  * of the parity. The sectors which are cut off become cache sectors.
  * Without limit only the capacity is calculated (par_usable), the
  * size stays as it is (the size of a known tDisk comes from its header).
 **/
static void td_par_apply_capacity(struct tdisk *td, bool limit)
{
	u64 *blocks;
	unsigned int d;
	u64 stripes = 0;
	u64 usable;
	u64 target = 0;
	u64 cache = 0;
	u64 total_entries;

	if(!td->par_parity)return;

	blocks = kmalloc_array(TDISK_MAX_PHYSICAL_DISKS, sizeof(u64), GFP_KERNEL);
	if(!blocks)
	{
		printk(KERN_ERR "tDisk: Not enough memory to calculate the parity capacity\n");
		return;
	}

	for(d = 0; d < td->internal_devices_count; ++d)
	{
		u64 size = td->internal_devices[d].size_blocks;

		blocks[d] = size - div64_u64(size * td->percent_cache, 100);
		target += blocks[d];
		cache += size - blocks[d];
	}

	usable = td_par_usable(blocks, td->internal_devices_count, td->par_parity, td->par_width, &stripes);
	kfree(blocks);
	//The headroom (see parity_headroom)
	usable -= div64_u64(usable * min(READ_ONCE(td_parity_headroom), 50u), 100);
	td->par_usable = usable;

	if(!limit)
	{
		td->par_cache_end = td->size_blocks + cache;
		return;
	}

	//The visible size is what is left of all devices (without the cache reserve)
	//if the parity is reserved. The other sectors are cache sectors.
	if(usable < target)target = usable;
	total_entries = td->size_blocks + td->cache_sectors;
	if(target > total_entries)target = total_entries;
	td->size_blocks = target;
	td->cache_sectors = total_entries - target;
	td->par_cache_end = td->size_blocks + cache;

	printk(KERN_INFO "tDisk: parity P=%u, stripes of at most %u blocks (about %llu stripes): %llu blocks usable for data\n", td->par_parity, td->par_width, stripes, td->size_blocks);
}

/**
  * Returns true if the index of one of the devices is older than the
  * one of the tDisk
 **/
static bool td_any_stale(struct tdisk *td)
{
	tdisk_index i;

	for(i = 1; i <= td->internal_devices_count; ++i)
		if(td->internal_devices[i-1].stale)return true;

	return false;
}

/**
  * Checks if the given disk header is compatible with the current driver.
  * It returns one of the following values:
  *  - 0 if the header is compatible (current driver version is higher or equal)
  *  - 1 if the given header was from an entirely new disk. This means it needs to be initialized
  *  - -1 if the the header was from a driver with a greater minor version than the
  *    current driver. It may be compatible...
  *  - -2 if the the header was from a driver with a greater major version than the
  *    current driver. It may be compatible but probably not...
  *  - -3 if the on-disk format is not supported
  *  - -4 if the checksum of the header is wrong
 **/
static int td_is_compatible_header(struct tdisk *td, struct tdisk_header *header)
{
	if(strcmp(header->driver_name, DRIVER_NAME " \x44\x61\x6E\x6B\x65 \x56\x61\x74\x65\x72\x6C\x65") != 0)return 1;

	//Format 2 has no checksum (par.format is 0)
	if(header->par.format != 0)
	{
		struct tdisk_header copy = *header;

		if(header->par.format != TD_PAR_FORMAT)return -3;
		copy.par.crc = 0;
		if(td_crc32(0, &copy, sizeof(copy)) != header->par.crc)return -4;
	}

	if(header->major_version == DRIVER_MAJOR_VERSION)
	{
		if(header->minor_version > DRIVER_MINOR_VERSION)return -1;
	}
	else if(header->major_version > DRIVER_MAJOR_VERSION)return -2;

	return 0;
}

/**
  * Reads the td header from the given device
  * and measures the disk performance if perf != NULL
 **/
static int td_read_header(struct tdisk *td, struct td_internal_device *device, struct tdisk_header *header, bool first_device, int *index_operation_to_do, bool format)
{
	int error;

	error = read_data(device, header, 0, sizeof(struct tdisk_header));
	if(error)return error;

	//printk(KERN_DEBUG "tDisk: Header: driver: %s, minor: %u, major: %u\n", header->driver_name, header->major_version, header->minor_version);
	error = td_is_compatible_header(td, header);
	//Formatting the device is what the user wants, so its old header doesn't matter
	if((error == -3 || error == -4) && format)error = 1;
	if(error == -3)
	{
		printk(KERN_ERR "tDisk: The device has an unsupported on-disk format (%u)\n", header->par.format);
		return -EPROTONOSUPPORT;
	}
	if(error == -4)
	{
		printk(KERN_ERR "tDisk: The checksum of the device header is wrong. The device is damaged, add it with format to use it as a new device\n");
		return -EILSEQ;
	}
	switch(error)
	{
	case 1:
		//Entirely new disk.
		header->disk_index = (tdisk_index)(td->internal_devices_count + 1);	//+1 because 0 means unused
		(*index_operation_to_do) = WRITE;
		break;
	case 0:
		//OK, compatible header.
		//Either same or lower (compatible) driver version
		//Disk was already part of a tDisk.
		//So doing nothing to preserve indices etc.
	case -1:
		//Oops, the disk was part of a tdisk
		//But using a driver with a higher minor number
		//Assuming that user space knows if it's compatible...
		//Doing nothing
	case -2:
		//Oops, the disk was part of a tdisk
		//But using a driver with a higher major number
		//Assuming that user space knows if it's compatible...
		//Doing nothing

		if(first_device)
			(*index_operation_to_do) = READ;
		else
			(*index_operation_to_do) = TD_COMPARE;

#ifdef MEASURE_PERFORMANCE
		device->performance = header->performance;
#else
//#pragma message "Performance measurement is disabled"
#endif //MEASURE_PERFORMANCE
		break;
	default:
		//Bug
		printk(KERN_ERR "tDisk: Bug in td_is_compatible_header function\n");
		BUG_ON(td_is_compatible_header(td, header));
		(*index_operation_to_do) = 123456;
		break;
	}

	if((*index_operation_to_do) != WRITE && format == true)
	{
		printk(KERN_INFO "tDisk: device was part of a tDisk but formatting as you requested\n");
		(*index_operation_to_do) = WRITE;
		header->disk_index = (tdisk_index)(td->internal_devices_count + 1);
	}

	return 0;
}

/**
  * Writes the td header to the given device
  * and measures the disk performance if perf != NULL
 **/
static int td_write_header(struct td_internal_device *device, struct tdisk_header *header)
{
	int ret;

	memset(header->driver_name, 0, sizeof(header->driver_name));
	strcpy(header->driver_name, DRIVER_NAME " \x44\x61\x6E\x6B\x65 \x56\x61\x74\x65\x72\x6C\x65");
	header->driver_name[sizeof(header->driver_name)-1] = 0;
	header->major_version = DRIVER_MAJOR_VERSION;
	header->minor_version = DRIVER_MINOR_VERSION;
	td_par_seal_header(header);

	ret = write_data(device, header, 0, sizeof(struct tdisk_header));

	if(ret)printk(KERN_ERR "tDisk: Error writing header: %d\n", ret);

	return ret;
}

/**
  * Writes the header and all sector indices to all devices which are ready
 **/
static void td_write_all_headers(struct tdisk *td)
{
	tdisk_index i;

	for(i = 1; i <= td->internal_devices_count; ++i)
	{
		struct td_internal_device *device = &td->internal_devices[i-1];
		struct tdisk_header header;

		if(!device_is_ready(device))continue;

		memset(&header, 0, sizeof(header));
		header.disk_index = i;
		header.performance = device->performance;
		header.blocksize = td->blocksize;
		header.size_blocks = td->size_blocks;
		header.current_max_sectors = td->max_sectors;
		td_fill_par_header(td, &header, device);

		td_write_header(device, &header);
		td_write_all_indices(td, device);
		td_par_write_regions(td, device);
		flush_device(device);
		device->stale = false;
	}

	//The stripe table and the dirty bitmap are on all devices now
	td_par_regions_written(td);
}

/**
  * Writes only the headers (e.g. with a new generation) to all devices
  * which are ready. The indices and the stripe table stay as they are.
 **/
static void td_write_headers(struct tdisk *td)
{
	tdisk_index i;

	for(i = 1; i <= td->internal_devices_count; ++i)
	{
		struct td_internal_device *device = &td->internal_devices[i-1];
		struct tdisk_header header;

		if(!device_is_ready(device))continue;

		memset(&header, 0, sizeof(header));
		header.disk_index = i;
		header.performance = device->performance;
		header.blocksize = td->blocksize;
		header.size_blocks = td->size_blocks;
		header.current_max_sectors = td->max_sectors;
		td_fill_par_header(td, &header, device);

		td_write_header(device, &header);
		flush_device(device);
	}
}

/**
  * Reads all the sector indices from the device and
  * stores them in data.
 **/
static int td_read_all_indices(struct tdisk *td, struct td_internal_device *device, u8 *data)
{
	int ret;
	loff_t skip = td->index_offset_byte;
	u64 length = (u64)td->max_sectors * sizeof(struct sector_index);

	if(unlikely(length > UINT_MAX))return -EFBIG;

	ret = read_data(device, data, skip, (unsigned int)length);

	if(ret)printk(KERN_ERR "tDisk: Error reading all disk indices: %d\n", ret);
	else printk(KERN_DEBUG "tDisk: Success reading all disk indices\n");

	return ret;
}

#ifdef USE_INITIAL_OPTIMIZATION
/**
  * This function finds a sector which is unused and
  * has the better performance than the given one.
 **/
static sector_t td_find_sector_for_better_performance(struct tdisk *td, sector_t sector)
{
	tdisk_index i;
	tdisk_index j;
	tdisk_index disk = td->indices[sector].disk;
	unsigned long long original_device_performance = td_get_device_performance(&td->internal_devices[disk-1]);
	tdisk_index better_devices[TDISK_MAX_PHYSICAL_DISKS];
	sector_t current_sector;
	sector_t checked;

	memset(better_devices, 0, sizeof(tdisk_index)*TDISK_MAX_PHYSICAL_DISKS);

	//Assigning devices with better performance to better_devices
	//in an ordered mode
	for(i = 1; i <= td->internal_devices_count; ++i)
	{
		unsigned long long current_device_performance;

		if(i == disk)continue;
		current_device_performance = td_get_device_performance(&td->internal_devices[i-1]);

		//The current device is slower than the original
		//device. It doesn't make sense to use it
		if(current_device_performance > original_device_performance)
			continue;

		for(j = td->internal_devices_count; j > 0; --j)
		{
			if(better_devices[j-1] != 0)
			{
				if(td_get_device_performance(&td->internal_devices[better_devices[j-1] - 1]) > current_device_performance)
					swap(better_devices[j-1], better_devices[j]);
				else break;
			}
		}

		better_devices[j] = i;
	}

	//No faster device found
	if(better_devices[0] == 0)return sector;

	//Try to find a free sector from a better device. The search starts where
	//the last search ended: free sectors before that position were already
	//used, so this way filling the tDisk doesn't scan the whole index for
	//every block.
	if(td->initial_opt_hint >= td->max_sectors)td->initial_opt_hint = 0;
	current_sector = td->initial_opt_hint;
	for(checked = 0; checked < td->max_sectors; ++checked, ++current_sector)
	{
		if(current_sector >= td->max_sectors)current_sector = 0;

		//Unmapped logical sector
		if(td->indices[current_sector].disk == 0)continue;

		//A potential better sector must be resided on a different disk,
		//not an unused disk (== 0) but an unused sector
		if(td->indices[current_sector].disk == disk ||
			SECTOR_USED(td->indices[current_sector].access))continue;

		//Blocks of the parity are not free
		if(td_par_lstate(td, current_sector) != TD_LS_FREE)continue;

		for(j = 0; j < td->internal_devices_count && better_devices[j] != 0; ++j)
		{
			//Original sector is better than current sector
			if(td->indices[sector].disk == better_devices[j])break;

			//Current sector is better. Swapping
			if(td->indices[current_sector].disk == better_devices[j])
			{
				//Better sector found
				sector = current_sector;
				td->initial_opt_hint = current_sector + 1;

				//Sector from best device found.
				//Exiting loop
				if(j == 0)checked = td->max_sectors;

				//If we didn't find a free sector from the best disk yet
				//we keep on searching... In some cases it really
				//makes a huge difference using the fastest disk
				break;
			}
		}
	}

	return sector;
}
#else
#pragma message "Initial optimization is disabled"
#endif //USE_INITIAL_OPTIMIZATION

/**
  * This function does the actual device operations. It extracts
  * the logical sector and the data from the request. Then it
  * searches for the corresponding disk and physical sector and
  * does the actual device operation. Disk performances are also
  * recorded.
 **/
#ifdef USE_INITIAL_OPTIMIZATION
/**
  * The given logical sector is accessed for the first time. If there is
  * an unused sector on a faster device, the two sectors are swapped (only
  * the indices, there is no data yet).
 **/
static void td_initial_optimization(struct tdisk *td, sector_t sector, struct sector_index *physical_sector)
{
	sector_t better_sector = td_find_sector_for_better_performance(td, sector);

	if(sector == better_sector)return;

	swap(td->indices[better_sector].disk, td->indices[sector].disk);
	swap(td->indices[better_sector].sector, td->indices[sector].sector);
	td_par_sector_moved(td, sector, td->indices[better_sector].disk, td->indices[sector].disk);
	td_par_sector_moved(td, better_sector, td->indices[sector].disk, td->indices[better_sector].disk);

	td_write_index_to_disk(td, sector, td->indices[sector].disk);
	td_write_index_to_disk(td, better_sector, td->indices[sector].disk);
	td_write_index_to_disk(td, sector, td->indices[better_sector].disk);
	td_write_index_to_disk(td, better_sector, td->indices[better_sector].disk);

	//Re-reading swapped index but without affecting access count
	td_perform_index_operation(td, READ, sector, physical_sector, false, false);
}
#endif //USE_INITIAL_OPTIMIZATION

/**
  * Looks up the internal device and the physical position of the given
  * byte position of the tDisk. On success the device is returned and
  * pos is set to the physical byte position on the device.
 **/
static struct td_internal_device* td_map_position(struct tdisk *td, loff_t pos_byte, loff_t *pos, unsigned int *offset_in_block)
{
	struct sector_index physical_sector;
	struct td_internal_device *device;
	uint64_t sector_div = (uint64_t)pos_byte;
	unsigned int offset = td_div64_32(&sector_div, td->blocksize);
	sector_t sector = (sector_t)sector_div;

	*offset_in_block = offset;

	if(unlikely(sector >= td->size_blocks))
	{
		printk_ratelimited(KERN_ERR "tDisk: requested sector %llu beyond disk size %llu\n", sector, td->size_blocks);
		return NULL;
	}

	//Fetch physical index
	if(td_perform_index_operation(td, READ, sector, &physical_sector, true, true) != 0)
	{
		printk_ratelimited(KERN_ERR "tDisk: Error reading logical sector index: %llu\n", sector);
		return NULL;
	}

#ifdef USE_INITIAL_OPTIMIZATION
	if(!SECTOR_USED(physical_sector.access))
	{
		//If the sector is not yet used we can try to find a
		//faster disk to gain some performance
		td_initial_optimization(td, sector, &physical_sector);
	}
#else
#pragma message "Initial optimization is disabled"
#endif //USE_INITIAL_OPTIMIZATION

	//Parity: new data which is not in the cache of the fastest device is spread
	//over the disks, so the stripes get as many data sectors as possible
	if(td->par && READ_ONCE(td_parity_spread) && !SECTOR_USED(physical_sector.access) &&
		td_par_state(td->par, sector) == TD_LS_PENDING && !td_on_fastest_device(td, physical_sector.disk))
	{
		u64 x = td_par_spread_pick(td->par, sector, 1);

		if(x != TD_PAR_NO_SECTOR)
		{
			td_swap_empty_sectors(td, sector, x);
			physical_sector.disk = td->indices[sector].disk;
			physical_sector.sector = td->indices[sector].sector;
		}
	}

	if(physical_sector.disk == 0 || physical_sector.disk > td->internal_devices_count)
	{
		printk_ratelimited(KERN_ERR "tDisk: found invalid disk index for reading logical sector %llu: %u\n", sector, physical_sector.disk);
		return NULL;
	}

	device = &td->internal_devices[physical_sector.disk - 1];	//-1 because 0 means unused
	if(!device_is_ready(device))
	{
		printk_ratelimited(KERN_DEBUG "tDisk: Device %u is not ready. Probably not yet loaded...\n", physical_sector.disk);
		return NULL;
	}

	//Calculate actual position in the physical disk
	*pos = (loff_t)physical_sector.sector*td->blocksize + offset;
	return device;
}

#ifndef ASYNC_OPERATIONS
/**
  * This function does the actual device operations. It extracts
  * the logical sector and the data from the request. Then it
  * searches for the corresponding disk and physical sector and
  * does the actual device operation.
 **/
static int td_do_disk_operation(struct tdisk *td, struct request *rq)
{
	struct bio_vec segment;
	struct req_iterator iter;
	loff_t pos_byte = (loff_t)blk_rq_pos(rq) << 9;

	//Handle flush operations
	if(rq_is_flush(rq))
		return td_flush_devices(td);

	//The stripes of the blocks which change are dirty before they are written
	{
		int prepare = td_par_prepare_request(td, rq);

		if(prepare)return prepare;
	}

	//Normal file operations
	rq_for_each_segment(segment, rq, iter)
	{
		unsigned int done = 0;

		//A segment can span two logical sectors of the tDisk (e.g. a 4 KiB
		//page which is written at an offset which is not 4 KiB aligned).
		//Those logical sectors can be stored at completely different
		//positions, so the segment is split at the sector boundary.
		while(done < segment.bv_len)
		{
			struct td_internal_device *device;
			struct bio_vec bvec;
			loff_t actual_pos_byte;
			unsigned int offset;
			ssize_t len;
			int ret;

			device = td_map_position(td, pos_byte, &actual_pos_byte, &offset);
			if(!device)return -EIO;

			bvec.bv_page = segment.bv_page;
			bvec.bv_offset = segment.bv_offset + done;
			bvec.bv_len = min(segment.bv_len - done, td->blocksize - offset);

			if(rq_is_discard(rq))
			{
				//Handle discard operations
				ret = device_alloc(device, actual_pos_byte, bvec.bv_len);
				if(ret)return ret;
			}
			else if(rq_is_write(rq))
			{
				//Do write operation
				len = write_bio_vec(device, &bvec, &actual_pos_byte);

				if(unlikely((size_t)len != bvec.bv_len))
				{
					printk(KERN_ERR "tDisk: Write error at byte offset %llu, length %li/%u.\n", pos_byte, len, bvec.bv_len);
					return (len >= 0) ? -EIO : (int)len;
				}
			}
			else
			{
				//Do read operation
				len = read_bio_vec(device, &bvec, &actual_pos_byte);
				if(len < 0)return (int)len;

				//Short read (end of file): the rest is zero
				if((size_t)len != bvec.bv_len)
					zero_user(bvec.bv_page, bvec.bv_offset + (unsigned int)len, bvec.bv_len - (unsigned int)len);

				flush_dcache_page(bvec.bv_page);
			}

			pos_byte += bvec.bv_len;
			done += bvec.bv_len;
		}

		cond_resched();
	}

	return 0;
}
#endif //ASYNC_OPERATIONS

#ifdef ASYNC_OPERATIONS

/**
  * Called when all asynchronous operations of a request are finished.
  * This can happen in interrupt context.
 **/
static void async_request_callback(void *private_data, long ret)
{
	struct request *rq = private_data;
	struct tdisk *td = rq->q->queuedata;

	if(ret < 0)printk_ratelimited(KERN_ERR "tDisk: Async disk error: %ld\n", ret);

	atomic_dec(&td->async_inflight);
	blk_mq_end_request(rq, (ret == -ENOSPC) ? BLK_STS_NOSPC : ((ret < 0) ? BLK_STS_IOERR : BLK_STS_OK));
}

/**
  * Asynchronous version of td_do_disk_operation. The index lookup
  * (and the initial optimization) is done synchronously, the data is
  * read/written asynchronously. The request is finished in
  * async_request_callback when all segments are done.
 **/
static void td_do_disk_operation_async(struct tdisk *td, struct request *rq)
{
	struct bio_vec segment;
	struct req_iterator iter;
	loff_t pos_byte = (loff_t)blk_rq_pos(rq) << 9;
	struct multi_aio_data *multi_data;

	//The parity: admission, dirty bits. It may wait until the requests in flight are finished
	int prepare = rq_is_flush(rq) ? 0 : td_par_prepare_request(td, rq);

	//The optimizer must not move sectors while requests are in flight
	atomic_inc(&td->async_inflight);

	if(prepare)
	{
		async_request_callback(rq, prepare);
		return;
	}

	//Flush operations are done synchronously
	if(rq_is_flush(rq))
	{
		async_request_callback(rq, td_flush_devices(td));
		return;
	}

	multi_data = kmalloc(sizeof(struct multi_aio_data), GFP_NOIO);
	if(!multi_data)
	{
		async_request_callback(rq, -ENOMEM);
		return;
	}

	atomic_set(&multi_data->ret, 0);
	atomic_set(&multi_data->remaining, 1);	//Reference of this function
	multi_data->length = (long)blk_rq_bytes(rq);
	multi_data->private_data = rq;
	multi_data->callback = async_request_callback;

	rq_for_each_segment(segment, rq, iter)
	{
		unsigned int done = 0;

		//Segments are split at sector boundaries (see td_do_disk_operation)
		while(done < segment.bv_len)
		{
			struct td_internal_device *device;
			struct bio_vec bvec;
			loff_t actual_pos_byte;
			unsigned int offset;

			device = td_map_position(td, pos_byte, &actual_pos_byte, &offset);
			if(!device)
			{
				atomic_inc(&multi_data->ret);
				goto out;
			}

			bvec.bv_page = segment.bv_page;
			bvec.bv_offset = segment.bv_offset + done;
			bvec.bv_len = min(segment.bv_len - done, td->blocksize - offset);

			atomic_inc(&multi_data->remaining);
			if(rq_is_discard(rq))
				file_multi_aio_complete(multi_data, device_alloc(device, actual_pos_byte, bvec.bv_len));
			else if(rq_is_write(rq))
				write_bio_vec_async(device, &bvec, actual_pos_byte, multi_data, &file_multi_aio_complete);
			else
				read_bio_vec_async(device, &bvec, actual_pos_byte, multi_data, &file_multi_aio_complete);

			pos_byte += bvec.bv_len;
			done += bvec.bv_len;
		}
	}

 out:
	//Dropping the reference of this function
	file_multi_aio_complete(multi_data, 0);
}

#endif //ASYNC_OPERATIONS

/**
  * Read the partition table of the tDisk
 **/
static void td_reread_partitions(struct tdisk *td, struct block_device *bdev)
{
#if LINUX_VERSION_CODE <= KERNEL_VERSION(4,1,14)
        ioctl_by_bdev(bdev, BLKRRPART, 0);
#elif LINUX_VERSION_CODE <= KERNEL_VERSION(5,4,290)
	if(!atomic_read(&td->refcount))
		__blkdev_reread_part(bdev);
	else
		blkdev_reread_part(bdev);
#elif LINUX_VERSION_CODE <= KERNEL_VERSION(5,13,19)
        mutex_lock(&td->open_mutex);
        bdev_disk_changed(bdev, false);
        mutex_unlock(&td->open_mutex);
#else
	mutex_lock(&td->kernel_disk->open_mutex);
	bdev_disk_changed(td->kernel_disk, false);
	mutex_unlock(&td->kernel_disk->open_mutex);
#endif
}

/**
  * Returns how much MORE sectors would be needed
  * to store the sector indices if the tDisk would
  * be resized to the given size
 **/
static int td_get_max_sectors_header_increase(struct tdisk *td, sector_t max_sectors)
{
	sector_t header_size_byte_help = td->index_offset_byte + max_sectors * sizeof(struct sector_index);
	size_t header_size_byte = (size_t)header_size_byte_help;
	size_t new_header_size;

	//Check if we can actually hold the index in memory...
	if(unlikely(header_size_byte_help != header_size_byte))
	{
		printk(KERN_WARNING "tDisk: can't hold index memory of %llu bytes\n", header_size_byte_help);
		return -1;
	}
	

	new_header_size = (size_t)td_par_header_blocks(td->index_offset_byte, max_sectors, sizeof(struct sector_index), td->par_width, td->blocksize);

	return (int)(new_header_size - td->header_size);
}

/**
  * This function resets the already resized sector
  * indices and sorted sectors if an error occurred
  * while adding a new internal device
 **/
static void td_reset_sectors(struct tdisk *td)
{
	vfree(td->indices);
	td->indices = NULL;
	td->max_sectors = 0;
	td->header_size = 0;
	td->size_blocks = 0;
	td->cache_sectors = 0;
	td->internal_devices_count = 0;
	td->generation = 0;
	td->par_usable = 0;
	td->par_cache_end = 0;
	vfree(td->par_loaded);
	td->par_loaded = NULL;
	vfree(td->par_loaded_bits);
	td->par_loaded_bits = NULL;
	td_par_free(td);
	if(td->par_from_header)
	{
		td->par_parity = 0;
		td->par_width = 0;
		td->par_from_header = false;
	}

	//Back to the state of a new, empty tDisk
	if(td_set_max_sectors(td, 0) < 0)
		printk(KERN_ERR "tDisk: Can't allocate the sector index\n");
}

/**
  * This function is used to resize the sector indices.
  * It also sets all the required parameters in the tDisk.
  * The function returns the amount of additional blocks
  * which are used to store the increased amount of sectors
  * (can be 0) or a negative value when an error happened.
 **/
static int td_set_max_sectors(struct tdisk *td, sector_t max_sectors)
{
	//Just casting and hoping that it was previously checked using td_get_max_sectors_header_increase
	size_t new_header_size = (size_t)td_par_header_blocks(td->index_offset_byte, max_sectors, sizeof(struct sector_index), td->par_width, td->blocksize);

	sector_t new_max_sectors = (sector_t)td_par_max_sectors_for_header(new_header_size, td->index_offset_byte, sizeof(struct sector_index), td->par_width, td->blocksize);

	struct sector_index *new_indices;
	int ret;

	if(td->header_size == new_header_size)return 0;

	//New max sectors must be greater or equal than before
	MY_BUG_ON(td->max_sectors > new_max_sectors, PRINT_ULL(td->max_sectors), PRINT_ULL(new_max_sectors));

	new_indices = vzalloc((size_t)(sizeof(struct sector_index) * new_max_sectors));
	if(!new_indices)return -ENOMEM;

	//Copy old indices
	if(td->indices)memcpy(new_indices, td->indices, (size_t)(td->max_sectors * sizeof(struct sector_index)));

	//This function is only called while the tDisk is quiesced (or not yet
	//running), so nobody else accesses the index while it is replaced
	ret = (int)(new_header_size - td->header_size);
	vfree(td->indices);
	td->indices = new_indices;
	td->max_sectors = new_max_sectors;
	td->header_size = (unsigned int)new_header_size;

	return ret;
}

#ifdef USE_FILES

/**
  * This function checks if the given file can be
  * added as internal device to the tDisk
 **/
static int td_add_check_file(struct tdisk *td, blk_mode_t mode, struct block_device *bdev, struct file *file)
{
	struct inode *inode;
	struct address_space *mapping;

	//Don't add current tDisk as backend file
	if(S_ISBLK(file->f_mapping->host->i_mode) && file_bdev(file)->bd_disk == td->kernel_disk)
	{
		printk(KERN_WARNING "tDisk: Can't add myself as a backend file\n");
		return -EINVAL;
	}

	mapping = file->f_mapping;
	inode = mapping->host;

	//Check file type
	if(!S_ISREG(inode->i_mode) && !S_ISBLK(inode->i_mode))
	{
		printk(KERN_WARNING "tDisk: Given file is not a regular file and not a blockdevice\n");
		return -EINVAL;
	}

	//Check rw permissions
	if(!(file->f_mode & FMODE_WRITE) || !(mode & BLK_OPEN_WRITE))
	{
		if(td->internal_devices_count && !(td->flags & TD_FLAGS_READ_ONLY))
		{
			printk(KERN_WARNING "Can't add a readonly file to a non read only device!\n");
			return -EPERM;
		}

		//flags |= TD_FLAGS_READ_ONLY;
	}

	return 0;
}

#else
#pragma message "Files are disabled"
#endif //USE_FILES

/**
  * Applies the internal_device_add_parameters to the actual new
  * internal device
 **/
static void set_device_parameters(struct td_internal_device *new_device, const struct internal_device_add_parameters *parameters)
{
	new_device->type = parameters->type;

	//The strings come from user space and are not necessarily terminated
	memcpy(new_device->name, parameters->name, TDISK_MAX_INTERNAL_DEVICE_NAME);
	new_device->name[TDISK_MAX_INTERNAL_DEVICE_NAME-1] = 0;
	memcpy(new_device->path, parameters->path, TDISK_MAX_INTERNAL_DEVICE_NAME);
	new_device->path[TDISK_MAX_INTERNAL_DEVICE_NAME-1] = 0;

#ifdef USE_FILES
	//Only files have a file descriptor
	if(parameters->type == internal_device_type_file)
		new_device->file = fget(parameters->fd);
#endif //USE_FILES
}

/**
  * This function finds the sector which can be used
  * to support move operations. The main purpose uf the
  * move help sector is to prevent data loss in case
  * the computer crashes in the middle of a move operation.
  * The move help sector is the sector which is not used
  * in the indices
 **/
static sector_t find_move_help_sector(struct tdisk *td, tdisk_index disk, sector_t max_sector)
{
	sector_t sector;
	unsigned long help;
	unsigned long *used;

	//One pass over the index marks all physical blocks of the disk which
	//are in use. The first unused one is the move help sector.
	used = vzalloc(BITS_TO_LONGS(max_sector) * sizeof(unsigned long));
	if(!used)
	{
		printk(KERN_WARNING "tDisk: No memory to find the move help sector for disk %u\n", disk);
		return td->header_size + max_sector;
	}

	for(sector = 0; sector < td->max_sectors; ++sector)
	{
		sector_t physical = td->indices[sector].sector;

		if(td->indices[sector].disk != disk || physical < td->header_size)continue;
		if(physical - td->header_size < max_sector)
			set_bit((long)(physical - td->header_size), used);
	}

	help = find_first_zero_bit(used, (unsigned long)max_sector);
	vfree(used);

	if(help >= max_sector)
	{
		printk(KERN_WARNING "tDisk: No move help sector found for disk %u! Using last: %llu\n", disk, td->header_size + max_sector);
		return td->header_size + max_sector;
	}

	return td->header_size + help;
}

/**
  * State which is needed to undo td_quiesce
 **/
struct td_quiesce_state
{
	unsigned int memflags;
};

/**
  * Stops all I/O of the tDisk and waits until the worker thread is idle.
  * Afterwards the index and the internal devices can be modified safely.
  * Must be undone using td_unquiesce.
 **/
static void td_quiesce(struct tdisk *td, struct td_quiesce_state *q)
{
	//Waits for all requests in flight and blocks new ones. While the
	//queue is frozen, memory allocations must not do I/O (which could
	//need this tDisk)
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,14,0)
	q->memflags = blk_mq_freeze_queue(td->queue);
#else
	blk_mq_freeze_queue(td->queue);
	q->memflags = memalloc_noio_save();
#endif

	spin_lock(&td->tdisk_lock);
	td->modifying = true;
	spin_unlock(&td->tdisk_lock);

	//Waits until the worker finished its current work (e.g. moving a
	//sector). Since the queue is frozen and modifying is set, it doesn't
	//start any new work.
	flush_kthread_worker_timeout(&td->worker_timeout);
}

/**
  * Resumes the I/O after td_quiesce
 **/
static void td_unquiesce(struct tdisk *td, struct td_quiesce_state *q)
{
#ifdef MOVE_SECTORS
	//Devices or index may have changed
	td_opt_reset(td);
#endif //MOVE_SECTORS

	spin_lock(&td->tdisk_lock);
	td->modifying = false;
	spin_unlock(&td->tdisk_lock);

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,14,0)
	blk_mq_unfreeze_queue(td->queue, q->memflags);
#else
	memalloc_noio_restore(q->memflags);
	blk_mq_unfreeze_queue(td->queue);
#endif
}

/**
  * A function call which is executed by the worker thread
 **/
struct td_call
{
	struct kthread_work work;
	struct completion done;
	struct tdisk *td;
	int (*fn)(struct tdisk *td, void *arg);
	void *arg;
	int ret;
};

static void td_call_work_fn(struct kthread_work *work)
{
	struct td_call *call = container_of(work, struct td_call, work);
	call->ret = call->fn(call->td, call->arg);
	complete(&call->done);
}

/**
  * Executes the given function in the worker thread and waits for it.
  * The worker thread is the only one which modifies the index and the
  * device statistics while the tDisk is running. So functions which
  * access those (e.g. the debug ioctls) run there to get consistent data.
 **/
static int td_worker_call(struct tdisk *td, int (*fn)(struct tdisk *td, void *arg), void *arg)
{
	struct td_call call;

	init_thread_work_timeout(&call.work);
	call.work.func = td_call_work_fn;
	init_completion(&call.done);
	call.td = td;
	call.fn = fn;
	call.arg = arg;
	call.ret = 0;

	enqueue_work(&td->worker_timeout, &call.work);
	wait_for_completion(&call.done);

	return call.ret;
}

/**
  * Adds the given internal device to the tDisk.
  * This function reads the disk header, performs the correct
  * index operation (WRITE, READ, TD_COMPARE), adds it to the tDisk
  * and informs user space about any changes (size, partitions...)
 **/
static int td_add_disk(struct tdisk *td, blk_mode_t mode, struct block_device *bdev, struct internal_device_add_parameters __user *arg)
{
	struct internal_device_add_parameters parameters;
	struct td_quiesce_state quiesce;
	struct tdisk_header header;
	int error;
	loff_t device_size = 0;
	sector_t sector = 0;
	sector_t new_max_sectors;
	struct sector_index *physical_sector;
	struct sector_index new_entry;
	struct td_internal_device new_device;
	int index_operation_to_do;
	bool first_device = (td->internal_devices_count == 0);
	int additional_sectors;
	bool newer = false;
	bool older = false;

	//Check for disk limit
	if(td->internal_devices_count == TDISK_MAX_PHYSICAL_DISKS)
	{
		printk(KERN_ERR "tDisk: Limit (%u) of devices reached.\n", TDISK_MAX_PHYSICAL_DISKS);
		return -ENODEV;
	}

	if(copy_from_user(&parameters, arg, sizeof(struct internal_device_add_parameters)) != 0)
		return -EFAULT;

	memset(&new_device, 0, sizeof(struct td_internal_device));
	set_device_parameters(&new_device, &parameters);

	//Preparing the new device. The tDisk itself is not touched yet,
	//so it keeps working in the meantime (e.g. during the performance
	//measurement)
	switch(new_device.type)
	{
#ifdef USE_FILES
	case internal_device_type_file:
	{
		struct address_space *mapping;

		DEBUG_POINT(&td->debug, "tDisk: Adding new internal device file: %s (Path: %s)\n", new_device.name, new_device.path);
		printk(KERN_INFO "tDisk: Adding new internal device file: %s (Path: %s)\n", new_device.name, new_device.path);
		error = -EBADF;
		if(!new_device.file)goto out_putf;

		error = td_add_check_file(td, mode, bdev, new_device.file);
		if(error)goto out_putf;

		mapping = new_device.file->f_mapping;
		new_device.old_gfp_mask = mapping_gfp_mask(mapping);
		mapping_set_gfp_mask(mapping, new_device.old_gfp_mask & ~(__GFP_IO|__GFP_FS));

#ifdef ASYNC_OPERATIONS
		new_device.direct_io = file_can_direct_io(new_device.file);
#else
		new_device.direct_io = READ_ONCE(td_direct_io) && file_can_direct_io(new_device.file);
#endif //ASYNC_OPERATIONS
		if(new_device.direct_io)printk(KERN_INFO "tDisk: using direct I/O for %s\n", new_device.path);

		//File size in bytes
		device_size = file_get_size(new_device.file);
		break;
	}
#else
	case internal_device_type_file:	//Disabled
#endif //USE_FILES

#ifdef USE_PLUGINS
	case internal_device_type_plugin:
		DEBUG_POINT(&td->debug, "tDisk: Adding new internal device plugin: %s (Path: %s)\n", new_device.name, new_device.path);
		printk(KERN_INFO "tDisk: Adding new internal device plugin: %s (Path: %s)\n", new_device.name, new_device.path);

		//Plugin size in bytes
		device_size = plugin_get_size(new_device.name);
		break;
#else
	case internal_device_type_plugin:	//Disabled
#endif //USE_PLUGINS

	default:
		printk(KERN_WARNING "tDisk: Invalid device type %d\n", new_device.type);
		error = -EINVAL;
		goto out_putf;
	}

	//The sector index can only address 2^32 blocks per device
	if(div64_u64((u64)device_size, td->blocksize) > TD_MAX_PHYSICAL_BLOCKS)
	{
		printk(KERN_WARNING "tDisk: Device too large: %lld bytes. With a blocksize of %u, at most %llu bytes are supported per device\n", device_size, td->blocksize, TD_MAX_PHYSICAL_BLOCKS * td->blocksize);
		error = -EFBIG;
		goto out_putf;
	}

#ifdef MEASURE_PING_PERFORMANCE
	td_measure_device_performance(&new_device, device_size);

	//Reset read and write counters
	new_device.bytes_read = 0;
	new_device.bytes_written = 0;
#else
#pragma message "Ping performance measurement is disabled"
#endif //MEASURE_PING_PERFORMANCE

	error = td_read_header(td, &new_device, &header, first_device, &index_operation_to_do, parameters.format != 0);
	if(error)
	{
		printk(KERN_WARNING "tDisk: Can't read device header: %d\n", error);
		goto out_putf;
	}

	//From here on the tDisk itself is modified. All I/O is stopped and
	//the optimizer is paused until the device is added.
	td_quiesce(td, &quiesce);

	//A new device changes the split of the logical sectors into visible
	//sectors, cache and parity reserve
	if(index_operation_to_do == WRITE && td->par && td->par->used_stripes)
	{
		printk(KERN_ERR "tDisk: Adding a new device to a tDisk with parity is not implemented yet\n");
		error = -EOPNOTSUPP;
		goto out_unquiesce_putf;
	}

	//Calculate new max_sectors of tDisk
	if(index_operation_to_do == WRITE)
	{
		tdisk_index disk;
		loff_t device_size_blocks = device_size;
		for(disk = 1; disk <= td->internal_devices_count; ++disk)
			device_size_blocks += (loff_t)td->internal_devices[disk-1].size_blocks * td->blocksize;

		if(td_div64_32((uint64_t*)&device_size_blocks, td->blocksize))device_size_blocks++;
		new_max_sectors = (sector_t)device_size_blocks;
	}
	else new_max_sectors = td->max_sectors;

	//Set values if it's a known device
	if(index_operation_to_do != WRITE)
	{
		if(header.blocksize != td->blocksize)
		{
			printk(KERN_ERR "tDisk: Can't add device with blocksize of %llu to tDisk with blocksize of %llu\n", header.blocksize, td->blocksize);
			error = -EINVAL;
			goto out_unquiesce_putf;
		}

		if(!first_device)
		{
			if(header.current_max_sectors != new_max_sectors)printk(KERN_WARNING "tDisk: max_sectors of the individual devices don't match: %llu != %llu\n", new_max_sectors, header.current_max_sectors);
			if(header.size_blocks != td->size_blocks)printk(KERN_WARNING "tDisk: size_blocks of the individual devices don't match: %llu != %llu\n", td->size_blocks, header.size_blocks);
		}

		error = td_par_adopt_header(td, &header, first_device);
		if(error)goto out_unquiesce_putf;

		if(header.current_max_sectors > new_max_sectors)new_max_sectors = header.current_max_sectors;
		if(header.size_blocks > td->size_blocks)td->size_blocks = header.size_blocks;
	}

	//Check if the header needs to be increased
	//If yes, also check if the new device has enough capacity
	error = -ENOMEM;
	additional_sectors = td_get_max_sectors_header_increase(td, new_max_sectors);
	if(additional_sectors < 0)goto out_unquiesce_putf;

	error = -EINVAL;
	if(additional_sectors != 0)printk(KERN_DEBUG "tDisk: %d additional sectors needed --> %u\n", additional_sectors, td->header_size+(unsigned)additional_sectors);
	if(device_size < ((loff_t)td->header_size+additional_sectors*(td->internal_devices_count+1)+1)*td->blocksize)	//Disk too small
	{
		printk(KERN_WARNING "tDisk: Can't add disk, too small: %llu. Should be at least %llu\n", device_size, ((loff_t)td->header_size+additional_sectors*(td->internal_devices_count+1)+1)*td->blocksize);
		goto out_unquiesce_putf;
	}

	if(additional_sectors != 0)
	{
		if(index_operation_to_do != WRITE && index_operation_to_do != READ)
		{
			printk(KERN_ERR "tDisk: Can't add known disk because it would increase the tDisk index\n");
			error = -EINVAL;
			goto out_unquiesce_putf;
		}

		if(!td_is_ready(td))
		{
			printk(KERN_WARNING "tDisk: This disk would increase the tDisk index size but not all disks are loaded yet.\n");
			printk(KERN_WARNING "tDisk: ...can't continue, please add all disks first.\n");
			error = -EINVAL;
			goto out_unquiesce_putf;
		}

		//Resize sector indices an sorted sectors
		additional_sectors = td_set_max_sectors(td, new_max_sectors);
		if(additional_sectors < 0)
		{
			//td_set_max_sectors didn't change anything
			error = additional_sectors;
			goto out_unquiesce_putf;
		}
		else if(additional_sectors == 0)printk(KERN_ERR "tDisk: sector increase was neccessary but was not performed!\n");
	}

	//Subtract (new) header size from disk size
	device_size -= ((loff_t)td->header_size)*td->blocksize;

	//Set disk references in tDisk
	if(header.disk_index > td->internal_devices_count)td->internal_devices_count = (tdisk_index)(header.disk_index);

	//Calculate actual device size
	new_device.size_blocks = td_div64_32_nomod((uint64_t)device_size, td->blocksize) - 1;	//-1 to leave one sector for movement
	printk(KERN_DEBUG "tDisk: new device size in blocks: %llu\n", new_device.size_blocks);

	error = 0;

	//Use the whole disk device and not the bdev given by the ioctl
	//which might be a partition or can be closed in the meantime
	td->block_device = td->kernel_disk->part0;

	//Perform index operations
	switch(index_operation_to_do)
	{
	case WRITE:
		//Save sector indices
		physical_sector = &new_entry;
		for(sector = 0; sector < new_device.size_blocks; ++sector, ++td->size_blocks)
		{
			int internal_ret;
			memset(physical_sector, 0, sizeof(struct sector_index));
			physical_sector->disk = (tdisk_index)(header.disk_index);
			physical_sector->sector = (u32)(td->header_size + sector);

			if(td->indices[td->size_blocks+td->cache_sectors].disk != 0)
				printk(KERN_WARNING "tDisk: Sector %llu was already used!\n", td->size_blocks+td->cache_sectors);

			internal_ret = td_perform_index_operation(td, WRITE, td->size_blocks+td->cache_sectors, physical_sector, false, false);
			if(internal_ret == 1)
			{
				//This should be impossible since we increase the index everytime it is necessary
				printk(KERN_ERR "tDisk: Additional disk doesn't fit in index. Shrinking to fit.\n");
				break;
			}
		}

		new_device.move_help_sector = td->header_size + sector;

		if(td->percent_cache != 0)
		{
			sector_t additional_cache = td_div64_32_nomod(new_device.size_blocks * td->percent_cache, 100);
			printk(KERN_DEBUG "tDisk: Additional cache: %lu sectors\n", additional_cache);
			td->cache_sectors += additional_cache;
			td->size_blocks -= additional_cache;
		}

		//Writing header to disk
		header.blocksize = td->blocksize;
		header.size_blocks = td->size_blocks;
		header.current_max_sectors = td->max_sectors;
		td_fill_par_header(td, &header, &new_device);
		td_write_header(&new_device, &header);

		//Write indices. The indices of the other devices are written after
		//the device was added: if the index grew, their header area grew as
		//well and still contains data which needs to be moved first.
		td_write_all_indices(td, &new_device);

		break;
	case TD_COMPARE:
		//Reading all indices into temporary memory
		physical_sector = vmalloc((size_t)(sizeof(struct sector_index) * td->max_sectors));
		error = -ENOMEM;
		if(!physical_sector)goto out_unquiesce_putf;
		error = td_read_all_indices(td, &new_device, (u8*)physical_sector);
		if(error)
		{
			vfree(physical_sector);
			goto out_unquiesce_putf;
		}

		//The index of the disk with the highest generation is right
		newer = header.par.generation > td->generation;
		older = header.par.generation < td->generation;
		if(newer)
		{
			tdisk_index other;

			printk(KERN_WARNING "tDisk: The device %u is newer (generation %u) than the others (%u). Its index is used\n", header.disk_index, header.par.generation, td->generation);
			//The devices which are present have an outdated index and need to be rewritten
			for(other = 1; other <= td->internal_devices_count; ++other)
				if(device_is_ready(&td->internal_devices[other-1]))td->internal_devices[other-1].stale = true;
		}
		if(older)
		{
			printk(KERN_WARNING "tDisk: The device %u is outdated (generation %u, current %u). Its index is replaced\n", header.disk_index, header.par.generation, td->generation);
			new_device.stale = true;
		}

		//Now comparing all sector indices
		for(sector = 0; sector < td->max_sectors; ++sector)
		{
			int internal_ret = td_perform_index_operation(td, TD_COMPARE, sector, &physical_sector[sector], false, false);
			if(internal_ret == -1)
			{
				//We have the rule that if the index doesn't match, each disk
				//has priority of it's own index
				if(newer || (!older && physical_sector[sector].disk == header.disk_index))
				{
					//Replace index value
					td_perform_index_operation(td, WRITE, sector, &physical_sector[sector], false, false);
				}
				else printk_ratelimited(KERN_WARNING "tDisk: Disk index doesn't match. Probably wrong or corrupt disk attached. Pay attention before you write to disk!\n");
			}
		}

		new_device.move_help_sector = find_move_help_sector(td, header.disk_index, new_device.size_blocks+1);

		vfree(physical_sector);
		if(newer)
		{
			td->generation = header.par.generation;
			td_par_read_regions(td, &new_device, true);
		}
		else td_par_read_regions(td, &new_device, false);
		break;
	case READ:
		//reading all indices from disk
		error = td_read_all_indices(td, &new_device, (u8*)td->indices);
		if(error)goto out_unquiesce_reset;

		for(sector = 0; sector < td->max_sectors; ++sector)
		{
			if(td->indices[sector].disk > td->internal_devices_count)
				td->internal_devices_count = td->indices[sector].disk;

			if(td->indices[sector].disk != 0 && sector >= td->size_blocks)
				td->cache_sectors++;
		}
		td_par_read_regions(td, &new_device, true);
		new_device.move_help_sector = find_move_help_sector(td, header.disk_index, new_device.size_blocks+1);
		if(td->size_blocks == 0)
		{
			error = -EINVAL;
			printk(KERN_WARNING "tDisk: size_blocks is 0. This probably means that the system crashed.\n");
			printk(KERN_WARNING "tDisk: Sorry but the disk is broken. Maybe it can be reconstructed if you use another disk from this tDisk first\n");
			goto out_unquiesce_reset;
		}
		printk(KERN_DEBUG "tDisk: %llu cache sectors\n", td->cache_sectors);
		break;
	default:
		printk(KERN_ERR "tDisk: Invalid index_operation_to_do: %d\n", index_operation_to_do);
		BUG_ON(true);
	}

	printk(KERN_DEBUG "tDisk: move_help_sector is %llu\n", new_device.move_help_sector);

	if(additional_sectors != 0 && !first_device)
	{
		//Header size increased. Let's create available sectors
		//At the beginning of each disk by moving them to the new disk.
		//The tDisk is quiesced, so there is no I/O in the meantime.

		sector_t search;
		tdisk_index disk;

		//Now we need to set the partially finished device
		//to make sector movement possible
		td->internal_devices[header.disk_index-1] = new_device;

		printk(KERN_DEBUG "tDisk: Need to move sectors because index size increased by %d\n", additional_sectors);

		for(sector = 0; sector < td->max_sectors; ++sector)
		{
			if(td->indices[sector].disk != header.disk_index && td->indices[sector].disk != 0)
			{
				//sector is not a sector of the current disk (=header.disk_index) but it's used (!= 0)

				if(td->indices[sector].sector < td->header_size)
				{
					//This sector needs to be moved

					bool moved = false;
					disk = td->indices[sector].disk;

					for(search = td->max_sectors - 1; search > sector; --search)
					{
						if(td->indices[search].disk == header.disk_index)
						{
							//Appropriate block found
							printk(KERN_DEBUG "tDisk: Moved header block %llu (disk: %u, sector: %llu) to %llu (disk: %u, sector: %llu)",
									sector, td->indices[sector].disk, td->indices[sector].sector, search, td->indices[search].disk, td->indices[search].sector);

							//The indices are not written to the devices here: their
							//header area is exactly what is being freed. All indices
							//are written when the device was added.
							if(td_swap_sectors(td, sector, &td->indices[sector], search, &td->indices[search], false))
							{
								printk(KERN_ERR "tDisk: Error moving header block %llu\n", sector);
								error = -EIO;
								goto out_unquiesce_putf;
							}

							//Resetting moved-block values
							td->indices[search].disk = 0;
							td->indices[search].sector = 0;
							td->indices[search].access = 0;

							//The logical sector "search" is gone. It is the last
							//logical sector of the new device, so usually a cache
							//sector (otherwise the last visible sector)
							if(search >= td->size_blocks)td->cache_sectors--;
							else
							{
								if(search != td->size_blocks - 1)
									printk(KERN_WARNING "tDisk: Removed logical sector %llu is not the last one (%llu)\n", search, td->size_blocks - 1);
								td->size_blocks--;
							}
							td->internal_devices[disk-1].size_blocks--;

							moved = true;
							break;
						}
					}
					MY_BUG_ON(!moved, PRINT_INT(td->indices[sector].disk), PRINT_ULL(td->indices[sector].sector), PRINT_ULL(search));
				}
			}
		}

		printk(KERN_DEBUG "tDisk: New sizes after moving indices:\n");
		printk(KERN_DEBUG "tDisk: tDisk size: %llu\n", td->size_blocks);

		for(disk = 1; disk <= td->internal_devices_count; ++disk)
			printk(KERN_DEBUG "tDisk: disk %u size: %llu\n", disk, td->internal_devices[disk-1].size_blocks);

	}

	td->internal_devices[header.disk_index-1] = new_device;
	printk(KERN_DEBUG "tDisk: new physical disk %u: size: %llu bytes. Logical size(%llu)\n", header.disk_index, device_size, td->size_blocks*td->blocksize);

	//A new device changes size, index and header of all devices
	if(index_operation_to_do == WRITE)td_par_apply_capacity(td, true);
	else if(td_is_ready(td))td_par_apply_capacity(td, false);

	if(td_is_ready(td))
	{
		//The tDisk is assembled
		td_par_build(td);
		td->generation++;
		kick_worker_timeout(&td->worker_timeout);
	}

	if(index_operation_to_do == WRITE || (td_is_ready(td) && td_any_stale(td)))td_write_all_headers(td);
	else if(td_is_ready(td))td_write_headers(td);

	td_unquiesce(td, &quiesce);

	//let user-space know about this change
#if LINUX_VERSION_CODE <= KERNEL_VERSION(5,9,16)
	set_capacity(td->kernel_disk, (td->size_blocks*td->blocksize) >> 9);
	bd_set_size(bdev, (loff_t)td->size_blocks*td->blocksize);
#else
	set_capacity_and_notify(td->kernel_disk, (td->size_blocks*td->blocksize) >> 9);
#endif

	//Read partitions if the device is ready --> all internal devices present
	if(td_is_ready(td))
	{
		td_reread_partitions(td, bdev);
	}
	else
	{
		printk(KERN_DEBUG "tDisk: Device not yet ready. Not reading partition table\n");
	}

#if LINUX_VERSION_CODE <= KERNEL_VERSION(5,14,21)
	//Grab the block_device to prevent its destruction
	if(first_device)bdgrab(bdev);
#endif

	return 0;

 out_unquiesce_reset:
	//Only used when the first device couldn't be loaded
	td_reset_sectors(td);
 out_unquiesce_putf:
	if(first_device && td->internal_devices_count == 0 && td->par_from_header)
	{
		//The configuration of the device which couldn't be added
		td->par_parity = 0;
		td->par_width = 0;
		td->par_from_header = false;
		td->generation = 0;
	}
	td_unquiesce(td, &quiesce);
 out_putf:
#ifdef USE_FILES
	if(new_device.file)
	{
		if(new_device.old_gfp_mask)mapping_set_gfp_mask(new_device.file->f_mapping, new_device.old_gfp_mask);
		fput(new_device.file);
	}
#endif //USE_FILES
	return error;
}

/**
  * This function removes the disk with the given index
  * from the tdisk. It does so by moving the disk to be
  * removed to the end and then shrinking the tDisk. If
  * the file system was previously shrinked then there will
  * be no data loss
 **/
static int td_remove_disk(struct tdisk *td, tdisk_index disk)
{
	int error = 0;
	sector_t sector;
	sector_t sector_rev = td->max_sectors - 1;
	sector_t amount_sectors_removed = 0;
	sector_t new_disk_size;
	tdisk_index i;
	struct tdisk_header invalid_header;
	struct td_quiesce_state quiesce;

	printk(KERN_DEBUG "tDisk: Removing internal device %u\n", disk);

	if(td->par_parity)
	{
		printk(KERN_WARNING "tDisk: Removing a device of a tDisk with parity is not implemented yet\n");
		return -EOPNOTSUPP;
	}

	if(disk == 0 || disk > td->internal_devices_count || !device_is_ready(&td->internal_devices[disk-1]))
	{
		printk(KERN_WARNING "tDisk: Can't remove device %u because it is not ready\n", disk);
		return -EINVAL;
	}

	//For such a critical operation all I/O is stopped
	td_quiesce(td, &quiesce);

	//Move all sectors which belong to the internal device to the end of the tDisk
	for(sector = 0; sector < td->max_sectors; ++sector)
	{
		if(td->indices[sector].disk == disk)
		{
			//This sector needs to be moved to the end

			//Find sector at the end which can be swapped
			while(td->indices[sector_rev].disk == 0 || td->indices[sector_rev].disk == disk)
			{
				if(unlikely(sector_rev == 0))break;
				sector_rev--;
			}

			if(sector >= sector_rev)
			{
				//Make sector "empty". look below for more details
				td->indices[sector].disk = 0;
				td->indices[sector].access = 0;
				td->indices[sector].sector = 0;

				amount_sectors_removed++;
				continue;
			}

			if(td->indices[sector_rev].disk == 0 || td->indices[sector_rev].disk == disk)
			{
				//No sector found
				printk(KERN_WARNING "tDisk: No sector found at the end while removing disk %d\n", disk);
				error = -ENODEV;
				goto out;
			}

			if(!SECTOR_USED(td->indices[sector].access) && !SECTOR_USED(td->indices[sector_rev].access))
			{
				//Both sectors are unused. We can simply swap
				//the indices instead of copying data
				swap(td->indices[sector].disk, td->indices[sector_rev].disk);
				swap(td->indices[sector].access, td->indices[sector_rev].access);
				swap(td->indices[sector].sector, td->indices[sector_rev].sector);
				td_perform_index_operation(td, WRITE, sector, &td->indices[sector], false, false);
				td_perform_index_operation(td, WRITE, sector_rev, &td->indices[sector_rev], false, false);
			}
			else
			{
				error = td_swap_sectors(td, sector, &td->indices[sector], sector_rev, &td->indices[sector_rev], false);
				if(error)
				{
					printk(KERN_WARNING "tDisk: Error swapping sectors %llu and %llu when removing disk %u\n", sector, sector_rev, disk);
					goto out;
				}
			}

			//Now we make the sector invalid by setting the disk to 0
			//Then it is not usable anymore. If there was any data
			//beyond the size limit after the disk is removed then
			//this will be the first point where data is lost. But
			//we assume that the user either modified the partition table
			//or resized the filesystem before.
			td->indices[sector_rev].disk = 0;
			td->indices[sector_rev].access = 0;
			td->indices[sector_rev].sector = 0;

			amount_sectors_removed++;
		}
	}

	MY_BUG_ON(td->internal_devices[disk-1].size_blocks != amount_sectors_removed, PRINT_ULL(td->internal_devices[disk-1].size_blocks), PRINT_ULL(amount_sectors_removed));

	//All the sectors are now moved at the end of the tDisk and the 
	//disk is set to 0 which makes them "empty".
	//Now we decrement all disk indices with an id higher than the
	//disk which was removed
	for(sector = 0; sector < td->max_sectors; ++sector)
	{
		if(td->indices[sector].disk > disk)
			td->indices[sector].disk--;
	}

	//Invalidate header
	memset(&invalid_header, 0, sizeof(struct tdisk_header));
	write_data(&td->internal_devices[disk-1], &invalid_header, 0, sizeof(struct tdisk_header));

	//Release file if any
	if(td->internal_devices[disk-1].file)
	{
		gfp_t gfp = td->internal_devices[disk-1].old_gfp_mask;
		mapping_set_gfp_mask(td->internal_devices[disk-1].file->f_mapping, gfp);
		fput(td->internal_devices[disk-1].file);
		td->internal_devices[disk-1].file = NULL;
	}

	//Now we remove the internal device from the array
	for(i = disk; i < td->internal_devices_count; ++i)
		td->internal_devices[i-1] = td->internal_devices[i];
	td->internal_devices_count--;

	//Write all disk indices
	for(i = 1; i <= td->internal_devices_count; ++i)
		td_write_all_indices(td, &td->internal_devices[i-1]);

	//Set new size
	new_disk_size = 0;
	for(i = 1; i <= td->internal_devices_count; ++i)
		new_disk_size += td->internal_devices[i-1].size_blocks;
	new_disk_size -= td_div64_32_nomod(new_disk_size * td->percent_cache, 100);
	td->size_blocks = new_disk_size;

	//let user-space know about this change
#if LINUX_VERSION_CODE <= KERNEL_VERSION(5,9,16)
	set_capacity(td->kernel_disk, (td->size_blocks*td->blocksize) >> 9);
	bd_set_size(td->block_device, (loff_t)td->size_blocks*td->blocksize);
#else
	set_capacity_and_notify(td->kernel_disk, (td->size_blocks*td->blocksize) >> 9);
#endif

 out:
	td_unquiesce(td, &quiesce);
	td_reread_partitions(td, td->block_device);

	return error;
}

/**
  * This function transfers device status information
  * to user space
 **/
static int td_get_status(struct tdisk *td, struct tdisk_info __user *arg)
{
	struct tdisk_info info;

	memset(&info, 0, sizeof(info));
	//info.block_device = huge_encode_dev(td->block_device);
	info.max_sectors = td->max_sectors;
	info.size_blocks = td->size_blocks;
	info.blocksize = td->blocksize;
	info.number = (__u32)td->number;
	info.flags = (__u32)td->flags;
	info.internaldevices = td->internal_devices_count;

	if(copy_to_user(arg, &info, sizeof(info)) != 0)
		return -EFAULT;

	return 0;
}

/**
  * This function transfers information about the internal
  * devices to user space
 **/
static int td_call_get_device_info(struct tdisk *td, void *arg)
{
	struct internal_device_info *info = arg;
	struct td_internal_device *dev;

	if(info->disk == 0 || info->disk > td->internal_devices_count)
		return -EINVAL;

	dev = &td->internal_devices[info->disk-1];
	info->type = dev->type;
	memcpy(info->name, dev->name, TDISK_MAX_INTERNAL_DEVICE_NAME);
	memcpy(info->path, dev->path, TDISK_MAX_INTERNAL_DEVICE_NAME);
	info->performance = dev->performance;
	info->size = dev->size_blocks * td->blocksize;
	info->bytes_read = dev->bytes_read;
	info->bytes_written = dev->bytes_written;

	return 0;
}

static int td_get_device_info(struct tdisk *td, struct internal_device_info __user *arg)
{
	struct internal_device_info info;
	int ret;

	if(copy_from_user(&info, arg, sizeof(struct internal_device_info)) != 0)
		return -EFAULT;

	//The statistics are updated by the worker thread
	ret = td_worker_call(td, td_call_get_device_info, &info);
	if(ret)return ret;

	if(copy_to_user(arg, &info, sizeof(info)) != 0)
		return -EFAULT;

	return 0;
}

/**
  * This function transfers information about the given
  * logical sector to user space
 **/
/**
  * Fills the user space representation of a sector index
 **/
static void td_fill_physical_sector_index(struct physical_sector_index *out, const struct sector_index *in)
{
	u32 estimate = td_access_estimate(ACCESS_COUNT(in->access));

	out->disk = in->disk;
	out->sector = in->sector;
	out->access_count = (__u16)min_t(u32, estimate, 0xFFFF);
	out->used = SECTOR_USED(in->access);
}

/**
  * Copies a range of sector indices. Runs in the worker thread.
 **/
struct td_index_copy
{
	sector_t start;
	sector_t count;
	struct sector_index *buffer;
};

static int td_call_copy_indices(struct tdisk *td, void *arg)
{
	struct td_index_copy *copy = arg;

	if(copy->start + copy->count > td->max_sectors)return -EINVAL;
	memcpy(copy->buffer, &td->indices[copy->start], (size_t)copy->count * sizeof(struct sector_index));

	return 0;
}

static int td_get_sector_index(struct tdisk *td, struct physical_sector_index __user *arg)
{
	struct physical_sector_index index;
	struct sector_index entry;
	struct td_index_copy copy;
	int ret;

	if(copy_from_user(&index, arg, sizeof(struct physical_sector_index)) != 0)
		return -EFAULT;

	if(index.sector >= td->max_sectors)return -EINVAL;

	copy.start = index.sector;
	copy.count = 1;
	copy.buffer = &entry;
	ret = td_worker_call(td, td_call_copy_indices, &copy);
	if(ret)return ret;

	td_fill_physical_sector_index(&index, &entry);

	if(copy_to_user(arg, &index, sizeof(struct physical_sector_index)) != 0)
		return -EFAULT;

	return 0;
}

/**
  * This function transfers information about all
  * logical sectors to user space
 **/
/** Amount of sector indices which are copied at once **/
#define TD_INDEX_COPY_CHUNK 4096

/**
  * Copies the sector indices of a range of logical sectors to user space.
  * At most req.count entries are written, so the buffer of user space can't
  * overflow if the index grew in the meantime. The current size of the
  * index is returned, so user space can detect that. The index is copied in
  * chunks by the worker thread, I/O goes on in between. The size of the
  * index doesn't change during the call (adding/removing devices needs the
  * ctl_mutex as well).
 **/
static int td_get_sector_indices(struct tdisk *td, struct sector_info_request __user *arg)
{
	struct sector_info_request req;
	struct sector_info __user *out;
	struct td_index_copy copy;
	struct sector_info *info;
	sector_t max = td->max_sectors;
	sector_t end;
	sector_t start;
	int ret = 0;

	if(copy_from_user(&req, arg, sizeof(req)) != 0)
		return -EFAULT;

	out = u64_to_user_ptr(req.buffer);

	end = req.start;
	if(req.start < max)end = req.start + min_t(u64, req.count, max - req.start);

	copy.buffer = vmalloc(TD_INDEX_COPY_CHUNK * sizeof(struct sector_index));
	info = vmalloc(TD_INDEX_COPY_CHUNK * sizeof(struct sector_info));
	if(!copy.buffer || !info)
	{
		ret = -ENOMEM;
		goto out;
	}

	for(start = req.start; start < end; start += TD_INDEX_COPY_CHUNK)
	{
		sector_t i;

		copy.start = start;
		copy.count = min_t(sector_t, TD_INDEX_COPY_CHUNK, end - start);
		ret = td_worker_call(td, td_call_copy_indices, &copy);
		if(ret)goto out;

		for(i = 0; i < copy.count; ++i)
		{
			memset(&info[i], 0, sizeof(info[i]));
			td_fill_physical_sector_index(&info[i].physical_sector, &copy.buffer[i]);
			info[i].logical_sector = start + i;
		}

		if(copy_to_user(&out[start - req.start], info, (size_t)copy.count * sizeof(struct sector_info)) != 0)
		{
			ret = -EFAULT;
			goto out;
		}

		cond_resched();
	}

	req.count = end - req.start;
	req.max_sectors = max;
	req.size_blocks = td->size_blocks;
	if(copy_to_user(arg, &req, sizeof(req)) != 0)ret = -EFAULT;

 out:
	vfree(info);
	vfree(copy.buffer);
	return ret;
}

/**
  * This function clears the access count of all
  * sectors. This is just for debugging purposes.
 **/
static int td_call_clear_access_count(struct tdisk *td, void *arg)
{
	sector_t i;

	for(i = 0; i < td->max_sectors; ++i)
	{
		//Only the access count is reset. The sector must stay marked as used,
		//otherwise the initial optimization would remap it (index only, without
		//moving the data) the next time it is accessed and the data would be lost.
		RESET_ACCESS_COUNT(td->indices[i].access);
	}

	td->opt_dirty = true;
	return 0;
}

static int td_clear_access_count(struct tdisk *td)
{
	//The access counts are modified by the worker thread
	return td_worker_call(td, td_call_clear_access_count, NULL);
}

/**
  * This function retrieves the next debug info
 **/
static int td_get_debug(struct tdisk *td, struct tdisk_debug_info __user *arg)
{
	struct tdisk_debug_info info;

	if(copy_from_user(&info, arg, sizeof(struct tdisk_debug_info)) != 0)
		return -EFAULT;

	get_next_debug_point(&td->debug, info.id, &info);
	info.hz = HZ;

	if(copy_to_user(arg, &info, sizeof(struct tdisk_debug_info)) != 0)
		return -EFAULT;

	return 0;
}

/**
  * Collects the parity status. Runs in the worker thread.
 **/
static int td_call_get_parity_status(struct tdisk *td, void *arg)
{
	struct tdisk_parity_info *info = arg;
	unsigned int d;

	memset(info, 0, sizeof(*info));
	info->parity = td->par_parity;
	info->width = td->par_width;
	info->format = TD_PAR_FORMAT;
	info->generation = td->generation;
	info->usable_blocks = td->par_parity ? td->par_usable : td->size_blocks;
	info->devices = td->internal_devices_count;

	for(d = 0; d < td->internal_devices_count; ++d)
	{
		u8 state = td->internal_devices[d].par_state;

		if(!device_is_ready(&td->internal_devices[d]))state = TD_PAR_DEV_MISSING;
		info->device_state[d] = state;
		if(state != TD_PAR_DEV_OK)info->degraded = 1;
	}

	if(td->par)
	{
		info->max_stripes = td->par->max_stripes;
		info->used_stripes = td->par->used_stripes;
		for(d = 0; d < td->par->ndisks; ++d)info->pending_blocks += td->par->disk[d].pending;
		info->dirty_groups = td->par_dirty_groups;
		info->stripes_computed = td->par_stripes_computed;
		info->work_pending = td_par_has_work(td) ? 1 : 0;
	}

	return 0;
}

static int td_get_parity_status(struct tdisk *td, struct tdisk_parity_info __user *arg)
{
	struct tdisk_parity_info info;
	int ret;

	ret = td_worker_call(td, td_call_get_parity_status, &info);
	if(ret)return ret;

	if(copy_to_user(arg, &info, sizeof(info)) != 0)
		return -EFAULT;

	return 0;
}

/**
  * Sets the parity configuration. This is only possible as long as no
  * device was added: the layout of the header area depends on it.
 **/
static int td_set_parity(struct tdisk *td, struct tdisk_parity_config __user *arg)
{
#ifdef USE_PARITY
	struct tdisk_parity_config config;
	struct td_quiesce_state quiesce;

	if(copy_from_user(&config, arg, sizeof(config)) != 0)
		return -EFAULT;

	if(td->internal_devices_count != 0)
	{
		printk(KERN_WARNING "tDisk: The parity can only be configured before the first device is added\n");
		return -EBUSY;
	}

	if(config.parity > TD_PAR_MAX_PARITY)return -EINVAL;
	if(config.parity > 2)
	{
		printk(KERN_WARNING "tDisk: Only a parity of 0, 1 or 2 is implemented\n");
		return -EOPNOTSUPP;
	}

	if(config.parity == 0)config.width = 0;
	else
	{
		if(config.width == 0)config.width = 8;
		if(config.width <= config.parity || config.width > TD_PAR_MAX_WIDTH)
		{
			printk(KERN_WARNING "tDisk: Invalid stripe width %u for a parity of %u (maximum %u)\n", config.width, config.parity, TD_PAR_MAX_WIDTH);
			return -EINVAL;
		}
	}

	td_quiesce(td, &quiesce);
	td->par_parity = config.parity;
	td->par_width = config.width;
	td->par_from_header = false;
	//The header area has a different layout now
	td_reset_sectors(td);
	td_unquiesce(td, &quiesce);

	return 0;
#else
	return -EOPNOTSUPP;
#endif //USE_PARITY
}

/**
  * This function handles all ioctl coming from userspace
 **/
static int td_ioctl(struct block_device *bdev, blk_mode_t mode, unsigned int cmd, unsigned long arg)
{
	struct tdisk *td = bdev->bd_disk->private_data;
	int err;

	mutex_lock(&td->ctl_mutex);
	switch(cmd)
	{
	case TDISK_ADD_DISK:
		err = td_add_disk(td, mode, bdev, (struct internal_device_add_parameters __user *) arg);
		break;
	case TDISK_GET_STATUS:
		err = td_get_status(td, (struct tdisk_info __user *) arg);
		break;
	case TDISK_GET_DEVICE_INFO:
		err = td_get_device_info(td, (struct internal_device_info __user *) arg);
		break;
	case TDISK_GET_SECTOR_INDEX:
		err = td_get_sector_index(td, (struct physical_sector_index __user *) arg);
		break;
	case TDISK_GET_SECTOR_INDICES:
		err = td_get_sector_indices(td, (struct sector_info_request __user *) arg);
		break;
	case TDISK_GET_PARITY_STATUS:
		err = td_get_parity_status(td, (struct tdisk_parity_info __user *) arg);
		break;
	case TDISK_SET_PARITY:
		err = td_set_parity(td, (struct tdisk_parity_config __user *) arg);
		break;
	case TDISK_CLEAR_ACCESS_COUNT:
		err = td_clear_access_count(td);
		break;
	case TDISK_GET_DEBUG_INFO:
		err = td_get_debug(td, (struct tdisk_debug_info __user *) arg);
		break;
	case TDISK_REMOVE_DISK:
		err = td_remove_disk(td, (tdisk_index)arg);
		break;
	case CDROM_GET_CAPABILITY:
		//Udev sends it and we don't want to spam dmesg
		err = -ENOTTY;
		break;
	default:
		printk(KERN_WARNING "tDisk: Invalid IOCTL: %d\n", cmd);
		err = -ENOTTY;
		break;
	}
	mutex_unlock(&td->ctl_mutex);

	return err;
}

//For older kernels
#ifdef CONFIG_COMPAT
/**
  * This function handles all ioctl coming from userspace.
  * Compatibility version.
 **/
static int td_compat_ioctl(struct block_device *bdev, blk_mode_t mode, unsigned int cmd, unsigned long arg)
{
	int err;

	switch(cmd)
	{
	case TDISK_ADD_DISK:
	case TDISK_GET_STATUS:
	case TDISK_GET_DEVICE_INFO:
	case TDISK_GET_SECTOR_INDEX:
	case TDISK_GET_SECTOR_INDICES:
	case TDISK_GET_PARITY_STATUS:
	case TDISK_SET_PARITY:
	case TDISK_CLEAR_ACCESS_COUNT:
	case TDISK_GET_DEBUG_INFO:
	case CDROM_GET_CAPABILITY:
		arg = (unsigned long)compat_ptr((compat_uptr_t)arg);
		err = td_ioctl(bdev, mode, cmd, arg);
		break;
	case TDISK_REMOVE_DISK:
		err = td_ioctl(bdev, mode, cmd, arg);
		break;
	default:
		err = -ENOTTY;
		break;
	}
	return err;
}
#endif

/**
  * This function is called by the kernel whenever it
  * it needs the device. This is useful for us to count the references
 **/
static int td_open(struct gendisk *disk, blk_mode_t mode)
{
	struct tdisk *td = disk->private_data;

	//td_open is called with disk->open_mutex held, tdisk_remove sets
	//deleting while holding it as well
	if(!td || td->deleting)return -ENXIO;

	atomic_inc(&td->refcount);

	return 0;
}

/**
  * This function is called by the kernel whenever it doesn't
  * need the device anymore.
 **/
static void td_release(struct gendisk *disk)
{
	struct tdisk *td = disk->private_data;

	if(atomic_dec_return(&td->refcount))
		return;

	td_flush(td);
}

/**
  * The block device operations which are presented to the kernel
 **/
static const struct block_device_operations td_fops = {
	.owner =	THIS_MODULE,
	.open =		td_open,
	.release =	td_release,
	.ioctl =	td_ioctl,
#ifdef CONFIG_COMPAT
	.compat_ioctl =	td_compat_ioctl,
#endif
};

/**
  * This function starts the worker thread to handle
  * the actual device operations.
 **/
static int td_start_worker_thread(struct tdisk *td)
{
	td->worker_timeout.private_data = td;
	td->worker_timeout.timeout = DEFAULT_WORKER_TIMEOUT;
	td->worker_timeout.secondary_work_delay = DEFAULT_SECONDARY_WORK_DELAY;
	td->worker_timeout.work_func = &td_queue_work;
	td->worker_task = start_worker_timeout(&td->worker_timeout, "td%d", td->number);
	//td->worker_task = kthread_run(kthread_worker_fn_timeout, &td->worker_timeout, "td%d", td->number);

	if(IS_ERR(td->worker_task))
	{
		printk(KERN_ERR "tDisk: Error starting worker thread: No memory\n");
		return -ENOMEM;
	}

	printk(KERN_DEBUG "tDisk: Worker thread successfully started\n");

	set_user_nice(td->worker_task, MIN_NICE);
	return 0;
}

/**
  * Stops the worker thread
 **/
static void td_stop_worker_thread(struct tdisk *td)
{
	flush_kthread_worker_timeout(&td->worker_timeout);
	kthread_stop(td->worker_task);

	printk(KERN_DEBUG "tDisk: Worker thread stopped\n");
}

#if LINUX_VERSION_CODE <= KERNEL_VERSION(3,19,0)

/**
  * This function is called by the kernel for each request
  * it receives. This function hands it over to the worker
  * thread.
 **/
static int td_queue_rq(struct blk_mq_hw_ctx *hctx, struct request *rq)
{
	struct td_command *cmd = blk_mq_rq_to_pdu(rq);
	struct tdisk *td = cmd->rq->q->queuedata;

	//blk_mq_start_request(rq);

	enqueue_work(&td->worker_timeout, &cmd->td_work);

	return BLK_MQ_RQ_QUEUE_OK;
}

#elif LINUX_VERSION_CODE <= KERNEL_VERSION(4,12,14)

/**
  * This function is called for every request before it is
  * given to the workr thread. This makes it possible to initialize it
  * and add information
 **/
static int td_init_request(void *data, struct request *rq, unsigned int hctx_idx, unsigned int request_idx, unsigned int numa_node)
{
	struct td_command *cmd = blk_mq_rq_to_pdu(rq);
	cmd->rq = rq;
	init_thread_work_timeout(&cmd->td_work);
	return 0;
}

/**
  * This function is called by the kernel for each request
  * it reqeives. This function hands it over to the worker
  * thread.
 **/
static int td_queue_rq(struct blk_mq_hw_ctx *hctx, const struct blk_mq_queue_data *bd)
{
	struct td_command *cmd = blk_mq_rq_to_pdu(bd->rq);
	struct tdisk *td = cmd->rq->q->queuedata;

	blk_mq_start_request(bd->rq);

	enqueue_work(&td->worker_timeout, &cmd->td_work);

	return BLK_MQ_RQ_QUEUE_OK;
}

/**
  * This struct defines the functions to dispatch requests
 **/
static struct blk_mq_ops tdisk_mq_ops = {
	.queue_rq       = td_queue_rq,
	.map_queue      = blk_mq_map_queue,
	.init_request	= td_init_request,
};

#else

/**
  * This function is called for every request before it is
  * given to the workr thread. This makes it possible to initialize it
  * and add information
 **/
static int td_init_request(struct blk_mq_tag_set *data, struct request *rq, unsigned int hctx_idx, unsigned int request_idx)
{
	struct td_command *cmd = blk_mq_rq_to_pdu(rq);
	cmd->rq = rq;
	init_thread_work_timeout(&cmd->td_work);
	return 0;
}

/**
  * This function is called by the kernel for each request
  * it reqeives. This function hands it over to the worker
  * thread.
 **/
static blk_status_t td_queue_rq(struct blk_mq_hw_ctx *hctx, const struct blk_mq_queue_data *bd)
{
	struct td_command *cmd = blk_mq_rq_to_pdu(bd->rq);
	struct tdisk *td = cmd->rq->q->queuedata;

	blk_mq_start_request(bd->rq);

	enqueue_work(&td->worker_timeout, &cmd->td_work);

	return BLK_STS_OK;
}

/**
  * This struct defines the functions to dispatch requests
 **/
static struct blk_mq_ops tdisk_mq_ops = {
	.queue_rq       = td_queue_rq,
	.init_request	= td_init_request,
};

#endif //LINUX_VERSION_CODE <= KERNEL_VERSION(3,19,0)

/**
  * This is the actual worker function which is called by
  * the worker thread. It does the file operations and moves
  * the sectors
 **/
static enum worker_status td_queue_work(void *private_data, struct kthread_work *work)
{
	struct tdisk *td = private_data;

	//Since we are not using the standard kthread_work_fn
	//It is possible that this funtion is called without work.
	//The reason behind this is that we can reorganize the indices
	//and sector operations when there is nothing to do
	if(work)
	{
		struct td_command *cmd = container_of(work, struct td_command, td_work);
		int ret = 0;
		//td_flush sends a request without data when the tDisk is closed (a barrier).
		//It is no activity of the user, so the background work is not delayed by it
		bool barrier = req_op(cmd->rq) == REQ_OP_DRV_OUT;
		enum worker_status status = barrier ? next_primary_work_idle : next_primary_work;

		//The access counts change with every request, so the
		//optimizer has something to do afterwards
		if(!barrier)td->opt_dirty = true;

		//Parity which waits for too long is also calculated while the tDisk is busy
		if(td_par_overdue(td))td_par_work(td, max(1u, READ_ONCE(td_parity_batch)));

		if(rq_is_write(cmd->rq) && (td->flags & TD_FLAGS_READ_ONLY))
			ret = -EIO;
		else if(td->internal_devices_count == 0)
			ret = -EIO;
		else
		{
#ifdef ASYNC_OPERATIONS
			//The request is completed asynchronously
			td_do_disk_operation_async(td, cmd->rq);
			return status;
#else
			ret = td_do_disk_operation(td, cmd->rq);
#endif //ASYNC_OPERATIONS
		}

	#if LINUX_VERSION_CODE <= KERNEL_VERSION(4,1,14)
		if(ret)cmd->rq->errors = -EIO;
		blk_mq_complete_request(cmd->rq);
	#elif LINUX_VERSION_CODE <= KERNEL_VERSION(4,11,12)
		blk_mq_complete_request(cmd->rq, ret ? -EIO : 0);
	#else
		//We don't register a .complete handler, therefore the request
		//must be finished directly with its status
		blk_mq_end_request(cmd->rq, (ret == -ENOSPC) ? BLK_STS_NOSPC : (ret ? BLK_STS_IOERR : BLK_STS_OK));
	#endif //LINUX_VERSION_CODE <= KERNEL_VERSION(4,1,14)

		return status;
	}
	else
	{
		bool modifying;

		//Return if there are no devices attached yet
		if(td->internal_devices_count == 0)
			return secondary_work_finished;

		spin_lock(&td->tdisk_lock);
		modifying = td->modifying;
		spin_unlock(&td->tdisk_lock);

		//We can't work on the tDisk while it is being modified.
		//Returning secondary_work_finished so the thread goes to sleep
		if(modifying)return secondary_work_finished;

#ifdef MOVE_SECTORS
		//A plan of the optimizer (at most TD_OPT_CANDIDATES swaps) is finished first,
		//so the parity of the moved blocks is calculated and written once for all of them
		if(td->opt && td->opt->plan_next < td->opt->plan_count)return td_optimize_step(td);
#endif //MOVE_SECTORS

		//Calculating the parity has priority over moving sectors
		if(td_par_work(td, 8 * max(1u, READ_ONCE(td_parity_batch))))return secondary_work_to_do;

#ifdef MOVE_SECTORS
		//No work to do. This means we have reached the timeout
		//and have now the opportunity to organize the sectors.
		return td_optimize_step(td);
#else
#pragma message "Moving sectors is disabled"
		return secondary_work_finished;
#endif //MOVE_SECTORS
	}
}

/**
  * This function creates a new tDisk with the given
  * minor number, and blocksize.
 **/
int tdisk_add(struct tdisk **t, struct tdisk_add_parameters *params)
{
	struct tdisk *td;
	struct gendisk *disk;
	int err;
	unsigned int header_size_byte;

	if(params->blocksize == 0 || params->blocksize % TDISK_BLOCKSIZE_MOD)
	{
		printk(KERN_WARNING"tDisk: Failed to add tDisk. blocksize must be a multiple of 4096 but is %u\n", params->blocksize);
		return -EINVAL;
	}

	//Calculate header size which consists
	//of a header, disk mappings and indices
	header_size_byte = sizeof(struct tdisk_header);

	err = -ENOMEM;
	td = kzalloc(sizeof(struct tdisk), GFP_KERNEL);
	if(!td)goto out;

	td->size_blocks = 0;
	td->percent_cache = params->percent_cache;

	mutex_init(&td->ctl_mutex);
	spin_lock_init(&td->tdisk_lock);
	atomic_set(&td->refcount, 0);
	atomic_set(&td->async_inflight, 0);
	td->opt_dirty = true;

	//allocate id, if id >= 0, we're requesting that specific id
	if(params->minornumber >= 0)
	{
		err = idr_alloc_cyclic(&td_index_idr, td, params->minornumber, params->minornumber + 1, GFP_KERNEL);
		if(err == -ENOSPC)err = -EEXIST;
	}
	else
	{
		err = idr_alloc_cyclic(&td_index_idr, td, 0, 0, GFP_KERNEL);
	}
	if(err < 0)goto out_free_dev;
	params->minornumber = err;

	//Set queue data
	err = -ENOMEM;
	td->tag_set.ops = &tdisk_mq_ops;
	td->tag_set.nr_hw_queues = 1;
	td->tag_set.queue_depth = 128;
	td->tag_set.numa_node = NUMA_NO_NODE;
	td->tag_set.cmd_size = sizeof(struct td_command);
	
#if LINUX_VERSION_CODE <= KERNEL_VERSION(5,0,21)
	td->tag_set.flags = BLK_MQ_F_SHOULD_MERGE | BLK_MQ_F_SG_MERGE;
#else
	td->tag_set.flags = BLK_MQ_F_SHOULD_MERGE;
#endif

	td->tag_set.driver_data = td;

	err = blk_mq_alloc_tag_set(&td->tag_set);
	if(err)goto out_free_idr;

#if LINUX_VERSION_CODE <= KERNEL_VERSION(5,13,19)
	td->queue = blk_mq_init_queue(&td->tag_set);
	if(IS_ERR_OR_NULL(td->queue))
	{
		err = (int)PTR_ERR(td->queue);
		goto out_cleanup_tags;
	}
	queue_flag_set_unlocked(QUEUE_FLAG_NOMERGES, td->queue);

	disk = td->kernel_disk = alloc_disk(1);
	if(!disk)goto out_free_queue;
#elif LINUX_VERSION_CODE < KERNEL_VERSION(6,9,0)
	disk = td->kernel_disk = blk_mq_alloc_disk(&td->tag_set, td);
	if(IS_ERR(disk))
	{
		err = (int)PTR_ERR(disk);
		goto out_cleanup_tags;
	}

	td->queue = disk->queue;
	blk_queue_flag_set(QUEUE_FLAG_NOMERGES, td->queue);
#else
	{
		//Since kernel 6.9 the queue limits are handed over when the disk is
		//allocated. BLK_FEAT_WRITE_CACHE is required so that the block layer
		//actually forwards flush requests to us (otherwise fsync() on the
		//tDisk would never reach the underlying files).
		struct queue_limits lim = {
			.features = BLK_FEAT_WRITE_CACHE,
		};

		disk = td->kernel_disk = blk_mq_alloc_disk(&td->tag_set, &lim, td);
		if(IS_ERR(disk))
		{
			err = (int)PTR_ERR(disk);
			goto out_cleanup_tags;
		}

		td->queue = disk->queue;
		blk_queue_flag_set(QUEUE_FLAG_NOMERGES, td->queue);
	}
#endif

	td->queue->queuedata = td;
	
	td->blocksize = params->blocksize;
	td->index_offset_byte = header_size_byte;
	err = td_set_max_sectors(td, 0);
	if(err < 0)goto out_free_disk;

#ifdef MOVE_SECTORS
	err = -ENOMEM;
	td->opt = kzalloc(sizeof(struct td_opt_state), GFP_KERNEL);
	if(!td->opt)goto out_free_disk;
	td->opt->swap_ok = td_par_swap_ok_cb;
	td->opt->cold = td_par_cold_cb;
	td->opt->swap_ctx = td;
#endif //MOVE_SECTORS

	//The worker needs the number for its name
	td->number = params->minornumber;

	//Start the worker thread which handles all the disk
	//operations such as reading, writing and all the sector
	//movements.
	err = td_start_worker_thread(td);
	if(err)
	{
		printk(KERN_WARNING "tDisk: Error setting up worker thread\n");
		goto out_free_disk;
	}

	init_debug_struct(&td->debug);

#if LINUX_VERSION_CODE <= KERNEL_VERSION(5,16,20)
	disk->flags |= GENHD_FL_EXT_DEVT;
#endif

#if LINUX_VERSION_CODE > KERNEL_VERSION(5,4,290)
	mutex_init(&td->open_mutex);
#endif //LINUX_VERSION_CODE > KERNEL_VERSION(5,4,290)

	td->number		= params->minornumber;
#if LINUX_VERSION_CODE <= KERNEL_VERSION(5,16,20)
	disk->major		= TD_MAJOR;
	disk->first_minor	= params->minornumber;
#endif //Newer kernels allocate major/minor dynamically (extended devt)
	disk->fops		= &td_fops;
	disk->private_data	= td;
#if LINUX_VERSION_CODE <= KERNEL_VERSION(5,13,19)
	disk->queue		= td->queue;
#endif
	//set_blocksize(td->block_device, blocksize);	TODO?
	sprintf(disk->disk_name, "td%d", params->minornumber);
#if LINUX_VERSION_CODE <= KERNEL_VERSION(5,13,19)
	add_disk(disk);
#else
	err = add_disk(disk);
	if(err)goto out_stop_worker;
#endif

	*t = td;

	DEBUG_POINT(&td->debug, "tDisk: new disk %s: blocksize: %u, header size: %u sec\n", disk->disk_name, params->blocksize, td->header_size);
	printk(KERN_DEBUG "tDisk: new disk %s: blocksize: %u, header size: %u sec\n", disk->disk_name, params->blocksize, td->header_size);

	return td->number;

out_stop_worker:
	td_stop_worker_thread(td);
out_free_disk:
#if LINUX_VERSION_CODE <= KERNEL_VERSION(5,13,19)
	del_gendisk(td->kernel_disk);
out_free_queue:
	blk_cleanup_queue(td->queue);
#else
	put_disk(td->kernel_disk);
#endif

out_cleanup_tags:
	blk_mq_free_tag_set(&td->tag_set);
out_free_idr:
	idr_remove(&td_index_idr, (unsigned long)params->minornumber);
out_free_dev:
	vfree(td->indices);
	kfree(td->opt);
	kfree(td);
out:
	return err;
}

/**
  * This function is called to remove a tDisk.
  * this frees all the resources
 **/
int tdisk_remove(struct tdisk *td)
{
	tdisk_index i;

	//Nobody must use the tDisk anymore. td_open is called with open_mutex
	//held, so after setting deleting nobody can open the tDisk anymore.
#if LINUX_VERSION_CODE > KERNEL_VERSION(5,13,19)
	mutex_lock(&td->kernel_disk->open_mutex);
#endif
	if(atomic_read(&td->refcount) > 0)
	{
#if LINUX_VERSION_CODE > KERNEL_VERSION(5,13,19)
		mutex_unlock(&td->kernel_disk->open_mutex);
#endif
		return -EBUSY;
	}
	td->deleting = true;
#if LINUX_VERSION_CODE > KERNEL_VERSION(5,13,19)
	mutex_unlock(&td->kernel_disk->open_mutex);
#endif

#if LINUX_VERSION_CODE <= KERNEL_VERSION(5,14,21)
	if(td->block_device)bdput(td->block_device);
#endif

	//Removes the tDisk from the system. Requests which are still in
	//flight are finished by the worker thread before it returns.
	del_gendisk(td->kernel_disk);

#if LINUX_VERSION_CODE > KERNEL_VERSION(3,19,0) && LINUX_VERSION_CODE <= KERNEL_VERSION(5,13,19)
	blk_cleanup_queue(td->queue);
#endif

	//The worker is started when the tDisk is created, so it must always be stopped
	td_stop_worker_thread(td);

	//Write header and indices to all files
	td_write_all_headers(td);

	for(i = 1; i <= td->internal_devices_count; ++i)
	{
		struct file *file = td->internal_devices[i-1].file;

		if(file)
		{
			mapping_set_gfp_mask(file->f_mapping, td->internal_devices[i-1].old_gfp_mask);
			fput(file);
		}
	}

	printk(KERN_DEBUG "tDisk: disk %d removed\n", td->number);

	idr_remove(&td_index_idr, (unsigned long)td->number);

	//The queue lives as long as the disk, so the disk must be
	//released before the tag set is freed
	put_disk(td->kernel_disk);

	blk_mq_free_tag_set(&td->tag_set);

	vfree(td->opt_dev);
	kfree(td->opt);
	td_par_free(td);
	vfree(td->par_loaded);
	vfree(td->par_loaded_bits);
	vfree(td->indices);
	kfree(td);

	return 0;
}

/**
  * This function returns the tDisk for the given
  * minor number. If the given minor number is < 0,
  * the minor number of an unbound tDisk is returned
  * or -ENODEV if there is no unbound tDisk
 **/
int tdisk_lookup(struct tdisk **t, int i)
{
	struct tdisk *td;
	int ret = -ENODEV;

	if(i >= 0)
	{
		//lookup and return a specific i
		td = idr_find(&td_index_idr, (unsigned long)i);
		if(td)
		{
			*t = td;
			ret = td->number;
		}
	}

	return ret;
}

/**
  * This funtction is the main entry point of
  * the driver. It registers the major number
  * and the control "td-control" device
 **/
static int __init tdisk_init(void)
{
	int err;

	err = register_tdisk_control();
	if(err < 0)goto error;

#ifdef USE_NETLINK
	err = nltd_register();
	if(err < 0)goto error_tdisk_control;
#else
#pragma message "Netlink is disabled"
#endif //USE_NETLINK

	err = -EBUSY;
	TD_MAJOR = register_blkdev((unsigned)TD_MAJOR, "td");
	if(TD_MAJOR <= 0)goto error_nltd;

	printk(KERN_INFO "tDisk: driver " DRIVER_VERSION_STRING " loaded\n");
	return 0;

 error_nltd:
#ifdef USE_NETLINK
	nltd_unregister();
 error_tdisk_control:
#else
#pragma message "Netlink is disabled"
#endif //USE_NETLINK
	unregister_tdisk_control();
 error:
	return err;
}

/**
  * This callback function is called for each tDisk
  * at driver exit time to clean up all remaining devices.
 **/
static int tdisk_exit_callback(int id, void *ptr, void *data)
{
	return tdisk_remove((struct tdisk*)ptr);
}

/**
  * This is the exit function for the tDisk driver. It
  * cleans up all remaining tDisks, unregisters the major
  * number and unregisters the control device "td-control"
 **/
static void __exit tdisk_exit(void)
{
	idr_for_each(&td_index_idr, &tdisk_exit_callback, NULL);
	idr_destroy(&td_index_idr);

	unregister_blkdev((unsigned)TD_MAJOR, "td");

#ifdef USE_NETLINK
	nltd_unregister();
#else
#pragma message "Netlink is disabled"
#endif //USE_NETLINK

	unregister_tdisk_control();
}

module_init(tdisk_init);
module_exit(tdisk_exit);
