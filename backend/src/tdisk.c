/**
  *
  * tDisk backend
  * @author Thomas Sparber (2015-2016)
  *
  * This file contains basic communication functions to the linux kernel
  * and is only available in linux
 **/

#ifdef __linux__
#define _GNU_SOURCE

#include <tdisk.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <stdio.h>
#include <errno.h>
#include <dirent.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <limits.h>

#include <tdisk/interface.h>

#if TDISK_MAX_INTERNAL_DEVICE_NAME != F_TDISK_MAX_INTERNAL_DEVICE_NAME
	#warning Interface changed: TDISK_MAX_INTERNAL_DEVICE_NAME != F_TDISK_MAX_INTERNAL_DEVICE_NAME
#endif

#define CONTROL_FILE "/dev/td-control"

inline static void set_sector_index(struct f_sector_index *target, const struct physical_sector_index *source)
{
	target->disk = source->disk;
	target->sector = source->sector;
	target->access_count = source->access_count;
	target->used = source->used;
}

inline static void set_sector_info(struct f_sector_info *target, const struct sector_info *source)
{
	target->logical_sector = source->logical_sector;
	target->access_sorted_index = source->access_sorted_index;
	set_sector_index(&target->physical_sector, &source->physical_sector);
}

inline static void set_device_performance(struct f_device_performance *target, const struct device_performance *source)
{
	target->avg_read_time_cycles = source->avg_read_time_cycles;
	target->stdev_read_time_cycles = source->stdev_read_time_cycles;
	target->avg_write_time_cycles = source->avg_write_time_cycles;
	target->stdev_write_time_cycles = source->stdev_write_time_cycles;

	target->mod_avg_read = source->mod_avg_read;
	target->mod_stdev_read = source->mod_stdev_read;
	target->mod_avg_write = source->mod_avg_write;
	target->mod_stdev_write = source->mod_stdev_write;
}

inline static void set_internal_device_info(struct f_internal_device_info *target, const struct internal_device_info *source)
{
	target->disk = source->disk;
	strncpy(target->name, source->name, F_TDISK_MAX_INTERNAL_DEVICE_NAME - 1);
	target->name[F_TDISK_MAX_INTERNAL_DEVICE_NAME - 1] = 0;
	strncpy(target->path, source->path, F_TDISK_MAX_INTERNAL_DEVICE_NAME - 1);
	target->path[F_TDISK_MAX_INTERNAL_DEVICE_NAME - 1] = 0;
	target->type = (source->type == internal_device_type_plugin) ? f_internal_device_type_plugin : f_internal_device_type_file;
	target->size = source->size;
	target->bytes_read = source->bytes_read;
	target->bytes_written = source->bytes_written;
	set_device_performance(&target->performance, &source->performance);
}

inline static void set_tdisk_debug_info(struct f_tdisk_debug_info *target, const struct tdisk_debug_info *source)
{
	target->id = source->id;
	strncpy(target->file, source->file, sizeof(target->file));
	target->line = source->line;
	strncpy(target->function, source->function, sizeof(target->function));
	strncpy(target->message, source->message, sizeof(target->message));
	target->time = (double)((long double)source->time / source->hz);
}

int check_td_control()
{
	return (access(CONTROL_FILE, F_OK) != -1);
}

void build_device_name(int device, char *out_name)
{
	sprintf(out_name, "/dev/td%d", device);
}

int tdisk_get_devices_count()
{
	DIR *dir;
	struct dirent *ent;
	int counted = 0;
	char *end;

	if((dir = opendir("/dev")) != NULL)
	{
		while((ent = readdir (dir)) != NULL)
		{
			size_t len = strlen(ent->d_name);
			if(len < 3)continue;
			if(strncmp(ent->d_name, "td", 2) != 0)continue;
			strtol(ent->d_name+2, &end, 10);
			if(end != ent->d_name + len)continue;
			counted++;
		}
		closedir(dir);

		return counted;
	}
	else
	{
		return -1;
	}
}

int tdisk_get_devices(char **devices, int size, int length)
{
	DIR *dir;
	struct dirent *ent;
	int counter = 0;
	char *end;

	if((dir = opendir("/dev")) != NULL)
	{
		while((ent = readdir (dir)) != NULL)
		{
			size_t len = strlen(ent->d_name);
			if(len < 3)continue;
			if(strncmp(ent->d_name, "td", 2) != 0)continue;
			strtol(ent->d_name+2, &end, 10);
			if(end != ent->d_name + len)continue;
			if(counter == length)return -2;
			strncpy(devices[counter++], ent->d_name, (size_t)size);
		}
		closedir(dir);

		return counter;
	}
	else
	{
		return -1;
	}
}

int tdisk_add(char *out_name, unsigned int blocksize, unsigned int percent_cache)
{
	return tdisk_add_specific(out_name, -1, blocksize, percent_cache);
}

int tdisk_add_specific(char *out_name, int minor, unsigned int blocksize, unsigned int percent_cache)
{
	int controller;
	int device;

	if(!check_td_control())return -ENODEV;

	controller = open(CONTROL_FILE, O_RDWR);
	if(controller < 0)return -EACCES;

	struct tdisk_add_parameters params = {
		.minornumber = minor,
		.blocksize = blocksize,
		.percent_cache = percent_cache
	};

	device = ioctl(controller, TDISK_CTL_ADD, &params);

	if(device >= 0)
		build_device_name(device, out_name);

	close(controller);

	return device;
}

int tdisk_remove(int device)
{
	int controller;
	int ret;

	if(!check_td_control())return -ENODEV;

	controller = open(CONTROL_FILE, O_RDWR);
	if(controller < 0)return -EACCES;

	ret = ioctl(controller, TDISK_CTL_REMOVE, device);

	close(controller);

	return ret;
}

/**
  * Plugins (ublk block devices) are found by their name in this directory
 **/
#define TDISK_PLUGIN_DIR "/run/tdisk/plugins"

int tdisk_add_disk(const char *device, const char *new_disk, int format)
{
	int dev;
	int ret;
	int file;
	struct stat info;
	struct internal_device_add_parameters parameters;
	char plugin_path[PATH_MAX];
	const char *path = new_disk;

	if(!check_td_control())return -ENODEV;
	if(strlen(new_disk) >= TDISK_MAX_INTERNAL_DEVICE_NAME)return -ENAMETOOLONG;

	memset(&parameters, 0, sizeof(parameters));

	//A name which is not a file can be the name of a ublk plugin
	if(stat(new_disk, &info) != 0 && strchr(new_disk, '/') == NULL)
	{
		snprintf(plugin_path, sizeof(plugin_path), "%s/%s", TDISK_PLUGIN_DIR, new_disk);
		if(stat(plugin_path, &info) == 0)path = plugin_path;
	}

	file = open(path, O_RDWR | O_LARGEFILE | O_CLOEXEC);
	if(file >= 0)
	{
		parameters.type = internal_device_type_file;
		parameters.fd = (unsigned int)file;
	}
	else
	{
		//Existing file which can't be opened
		if(stat(path, &info) == 0)return -errno;

		//Otherwise it is a netlink plugin
		parameters.type = internal_device_type_plugin;
	}

	//The name is the one given by the user (e.g. the plugin name), so the
	//device can be found again with the same name
	strncpy(parameters.name, new_disk, TDISK_MAX_INTERNAL_DEVICE_NAME - 1);
	strncpy(parameters.path, new_disk, TDISK_MAX_INTERNAL_DEVICE_NAME - 1);
	parameters.format = format;

	dev = open(device, O_RDWR | O_CLOEXEC);
	if(dev < 0)
	{
		if(file >= 0)close(file);
		return -EACCES;
	}

	ret = ioctl(dev, TDISK_ADD_DISK, &parameters);
	if(ret < 0)ret = -errno;

	close(dev);
	if(file >= 0)close(file);

	return ret;
}

int tdisk_remove_disk(const char *device, unsigned int disk)
{
	int dev;
	int ret;

	if(!check_td_control())return -ENODEV;

	dev = open(device, O_RDWR);
	if(dev < 0)return -EACCES;

	ret = ioctl(dev, TDISK_REMOVE_DISK, disk);

	close(dev);

	return ret;
}

/*
 * The functions which only read information open the tDisk read only: closing a
 * block device which was opened for writing makes udev probe it again (inotify
 * IN_CLOSE_WRITE), which are requests to the tDisk.
 */
int tdisk_get_max_sectors(const char *device, uint64_t *out)
{
	int dev;
	int ret;

	if(!check_td_control())return -ENODEV;

	dev = open(device, O_RDONLY);
	if(dev < 0)return -EACCES;

	struct tdisk_info info;
	ret = ioctl(dev, TDISK_GET_STATUS, &info);
	if(ret == 0)(*out) = info.max_sectors;

	close(dev);

	return ret;
}

int tdisk_get_size_bytes(const char *device, uint64_t *out)
{
	int dev;
	int ret;

	if(!check_td_control())return -ENODEV;

	dev = open(device, O_RDONLY);
	if(dev < 0)return -EACCES;

	struct tdisk_info info;
	ret = ioctl(dev, TDISK_GET_STATUS, &info);
	if(ret == 0)(*out) = info.size_blocks * info.blocksize;

	close(dev);

	return ret;
}

int tdisk_get_blocksize(const char *device, uint32_t *out)
{
	int dev;
	int ret;

	if(!check_td_control())return -ENODEV;

	dev = open(device, O_RDONLY);
	if(dev < 0)return -EACCES;

	struct tdisk_info info;
	ret = ioctl(dev, TDISK_GET_STATUS, &info);
	if(ret == 0)(*out) = info.blocksize;

	close(dev);

	return ret;
}

int tdisk_get_sector_index(const char *device, uint64_t logical_sector, struct f_sector_index *out)
{
	int dev;
	int ret;
	struct physical_sector_index temp;

	if(!check_td_control())return -ENODEV;

	dev = open(device, O_RDONLY);
	if(dev < 0)return -EACCES;

	temp.sector = logical_sector;
	ret = ioctl(dev, TDISK_GET_SECTOR_INDEX, &temp);
	if(ret == 0)set_sector_index(out, &temp);

	close(dev);

	return ret;
}

/** Amount of sector indices which are requested at once **/
#define SECTOR_INDICES_CHUNK 65536

/** Sort key of a sector for access_sorted_index **/
struct sector_rank
{
	uint64_t key;	//higher = earlier
	uint64_t index;
};

static int compare_sector_rank(const void *a, const void *b)
{
	const struct sector_rank *ra = a;
	const struct sector_rank *rb = b;
	if(ra->key != rb->key)return (ra->key > rb->key) ? -1 : 1;
	return (ra->index > rb->index) - (ra->index < rb->index);
}

int tdisk_get_all_sector_indices(const char *device, struct f_sector_info **out, uint64_t *size)
{
	struct sector_info *chunk;
	struct f_sector_info *result = NULL;
	struct sector_rank *ranks;
	uint64_t max = 0;
	uint64_t size_blocks = 0;
	uint64_t i;
	int attempt;
	int dev;
	int ret = 0;

	*out = NULL;
	*size = 0;

	if(!check_td_control())return -ENODEV;

	dev = open(device, O_RDONLY | O_CLOEXEC);
	if(dev < 0)return -EACCES;

	chunk = malloc(sizeof(struct sector_info) * SECTOR_INDICES_CHUNK);
	if(!chunk)
	{
		close(dev);
		return -ENOMEM;
	}

	//If the index grows while it is read (a device was added), it is read again
	for(attempt = 0; attempt < 5; ++attempt)
	{
		uint64_t start = 0;
		int changed = 0;

		free(result);
		result = NULL;
		max = 0;

		do
		{
			struct sector_info_request req;
			memset(&req, 0, sizeof(req));
			req.start = start;
			req.count = SECTOR_INDICES_CHUNK;
			req.buffer = (uint64_t)(uintptr_t)chunk;

			if(ioctl(dev, TDISK_GET_SECTOR_INDICES, &req) < 0)
			{
				ret = -errno;
				goto out;
			}

			if(start == 0)
			{
				max = req.max_sectors;
				size_blocks = req.size_blocks;
				result = malloc(sizeof(struct f_sector_info) * (max ? max : 1));
				if(!result)
				{
					ret = -ENOMEM;
					goto out;
				}
			}
			else if(req.max_sectors != max)
			{
				changed = 1;
				break;
			}

			for(i = 0; i < req.count && start + i < max; ++i)
				set_sector_info(&result[start + i], &chunk[i]);

			start += req.count;
			if(req.count == 0)break;
		}
		while(start < max);

		if(!changed)break;
	}
	if(attempt == 5)
	{
		ret = -EAGAIN;
		goto out;
	}

	//access_sorted_index: cache sectors first, then by access count, unmapped sectors last
	ranks = malloc(sizeof(struct sector_rank) * (max ? max : 1));
	if(!ranks)
	{
		ret = -ENOMEM;
		goto out;
	}
	for(i = 0; i < max; ++i)
	{
		ranks[i].index = i;
		if(result[i].physical_sector.disk == 0)ranks[i].key = 0;
		else if(result[i].logical_sector >= size_blocks)ranks[i].key = UINT64_MAX;
		else ranks[i].key = 1 + (uint64_t)result[i].physical_sector.access_count;
	}
	qsort(ranks, (size_t)max, sizeof(struct sector_rank), compare_sector_rank);
	for(i = 0; i < max; ++i)result[ranks[i].index].access_sorted_index = i;
	free(ranks);

	*out = result;
	*size = max;
	result = NULL;

 out:
	free(result);
	free(chunk);
	close(dev);
	return ret;
}

int tdisk_clear_access_count(const char *device)
{
	int dev;
	int ret;

	if(!check_td_control())return -ENODEV;

	dev = open(device, O_RDWR);
	if(dev < 0)return -EACCES;

	ret = ioctl(dev, TDISK_CLEAR_ACCESS_COUNT);

	close(dev);

	return ret;
}

int tdisk_get_internal_devices_count(const char *device, unsigned int *out)
{
	int dev;
	int ret;

	if(!check_td_control())return -ENODEV;

	dev = open(device, O_RDONLY);
	if(dev < 0)return -EACCES;

	struct tdisk_info info;
	ret = ioctl(dev, TDISK_GET_STATUS, &info);
	if(ret == 0)(*out) = info.internaldevices;

	close(dev);

	return ret;
}

int tdisk_get_device_info(const char *device, unsigned int disk, struct f_internal_device_info *out)
{
	int dev;
	int ret;
	struct internal_device_info temp;

	if(!check_td_control())return -ENODEV;

	dev = open(device, O_RDONLY);
	if(dev < 0)return -EACCES;

	temp.disk = (tdisk_index)disk;
	ret = ioctl(dev, TDISK_GET_DEVICE_INFO, &temp);
	if(ret == 0)set_internal_device_info(out, &temp);

	close(dev);

	return ret;
}

int tdisk_get_parity_status(const char *device, struct f_parity_info *out)
{
	int dev;
	int ret;
	int saved_errno;
	struct tdisk_parity_info temp;

	if(!check_td_control())return -ENODEV;

	dev = open(device, O_RDONLY);
	if(dev < 0)return -EACCES;

	memset(&temp, 0, sizeof(temp));
	ret = ioctl(dev, TDISK_GET_PARITY_STATUS, &temp);
	saved_errno = errno;
	close(dev);
	errno = saved_errno;
	if(ret != 0)return ret;

	memset(out, 0, sizeof(*out));
	out->parity = temp.parity;
	out->width = temp.width;
	out->format = temp.format;
	out->generation = temp.generation;
	out->usable_blocks = temp.usable_blocks;
	out->max_stripes = temp.max_stripes;
	out->used_stripes = temp.used_stripes;
	out->pending_blocks = temp.pending_blocks;
	out->dirty_groups = temp.dirty_groups;
	out->degraded = temp.degraded;
	out->devices = temp.devices;
	out->scrub_position = temp.scrub_position;
	out->scrub_errors = temp.scrub_errors;
	out->stripes_computed = temp.stripes_computed;
	out->work_pending = temp.work_pending;
	memcpy(out->device_state, temp.device_state, sizeof(out->device_state));

	return 0;
}

int tdisk_set_parity(const char *device, unsigned int parity, unsigned int width)
{
	int dev;
	int ret;
	int saved_errno;
	struct tdisk_parity_config config;

	if(!check_td_control())return -ENODEV;

	dev = open(device, O_RDWR);
	if(dev < 0)return -EACCES;

	config.parity = parity;
	config.width = width;
	ret = ioctl(dev, TDISK_SET_PARITY, &config);
	saved_errno = errno;
	close(dev);
	errno = saved_errno;

	return ret;
}

int tdisk_get_debug_info(const char *device, uint64_t current_id, struct f_tdisk_debug_info *out)
{
	int dev;
	int ret;
	struct tdisk_debug_info temp;

	if(!check_td_control())return -ENODEV;

	dev = open(device, O_RDONLY);
	if(dev < 0)return -EACCES;

	temp.id = current_id;
	ret = ioctl(dev, TDISK_GET_DEBUG_INFO, &temp);
	if(ret == 0)set_tdisk_debug_info(out, &temp);

	close(dev);

	return ret;
}

unsigned int get_measure_records_shift()
{
	return MEASURE_RECORDS_SHIFT;
}

unsigned int get_tdisk_blocksize_mod()
{
	return TDISK_BLOCKSIZE_MOD;
}

unsigned int get_tdisk_max_physical_disks()
{
	return TDISK_MAX_PHYSICAL_DISKS;
}

#endif //__linux__
