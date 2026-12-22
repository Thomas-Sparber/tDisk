/**
  *
  * tDisk Driver
  * @author Thomas Sparber (2015-2016)
  *
 **/

#ifndef TDSIK_DEVICE_OPERATIONS_H
#define TDSIK_DEVICE_OPERATIONS_H

#include <tdisk/config.h>
#include "helpers.h"
#include "tdisk_file.h"
#include "tdisk_plugin.h"
#include "tdisk_performance.h"

/**
  * Generic function that writes data to a device.
  * The device can be a file or a plugin.
 **/
inline static int write_data(struct td_internal_device *device, void *data, loff_t position, unsigned int length)
{
	int ret;

#ifdef MEASURE_PERFORMANCE
	u64 startTime = ktime_get_ns();
#else
//#pragma message "Performance measurement is disabled"
#endif //MEASURE_PERFORMANCE

	//Record bytes written
	device->bytes_written += length;

	switch(device->type)
	{
#ifdef USE_FILES
	case internal_device_type_file:
		if(unlikely(!device->file))return -ENODEV;
		ret = file_write_data(device->file, data, position, length, device->direct_io);
		break;
#else
	case internal_device_type_file:	//Disabled
#endif //USE_FILES

#ifdef USE_PLUGINS
	case internal_device_type_plugin:
		ret = plugin_write_data(device->name, data, position, length);
		break;
#else
	case internal_device_type_plugin:	//Disabled
#endif //USE_PLUGINS

	default:
		//E.g. a device of a tDisk which is not added yet
		printk_ratelimited(KERN_ERR "tDisk: Invalid internal device type: %d\n", device->type);
		ret = -ENODEV;
		break;
	}

#ifdef MEASURE_PERFORMANCE
	update_performance(WRITE, startTime, ktime_get_ns(), length, &device->performance);
#else
//#pragma message "Performance measurement is disabled"
#endif //MEASURE_PERFORMANCE

	return ret;
}

/**
  * Generic function that reads data from a device.
  * The device can be a file or a plugin.
 **/
inline static int read_data(struct td_internal_device *device, void *data, loff_t position, unsigned int length)
{
	int ret;

#ifdef MEASURE_PERFORMANCE
	u64 startTime = ktime_get_ns();
#else
//#pragma message "Performance measurement is disabled"
#endif //MEASURE_PERFORMANCE

	//Record bytes read
	device->bytes_read += length;

	switch(device->type)
	{
#ifdef USE_FILES
	case internal_device_type_file:
		if(unlikely(!device->file))return -ENODEV;
		ret = file_read_data(device->file, data, position, length, device->direct_io);
		break;
#else
	case internal_device_type_file:	//Disabled
#endif //USE_FILES

#ifdef USE_PLUGINS
	case internal_device_type_plugin:
		ret = plugin_read_data(device->name, data, position, length);
		break;
#else
	case internal_device_type_plugin:	//Disabled
#endif //USE_PLUGINS

	default:
		//E.g. a device of a tDisk which is not added yet
		printk_ratelimited(KERN_ERR "tDisk: Invalid internal device type: %d\n", device->type);
		ret = -ENODEV;
		break;
	}

#ifdef MEASURE_PERFORMANCE
	update_performance(READ, startTime, ktime_get_ns(), length, &device->performance);
#else
//#pragma message "Performance measurement is disabled"
#endif //MEASURE_PERFORMANCE

	return ret;
}

/**
  * Generic function that writes a bio_vec to a device.
  * The device can be a file or a plugin.
 **/
inline static int write_bio_vec(struct td_internal_device *device, struct bio_vec *bvec, loff_t *position)
{
	int ret;

#ifdef MEASURE_PERFORMANCE
	u64 startTime = ktime_get_ns();
#else
//#pragma message "Performance measurement is disabled"
#endif //MEASURE_PERFORMANCE

	//Record bytes written
	device->bytes_written += bvec->bv_len;

	switch(device->type)
	{
#ifdef USE_FILES
	case internal_device_type_file:
		if(unlikely(!device->file))return -ENODEV;
		ret = file_write_bio_vec(device->file, bvec, position, device->direct_io);
		break;
#else
	case internal_device_type_file:	//Disabled
#endif //USE_FILES

#ifdef USE_PLUGINS
	case internal_device_type_plugin:
		ret = plugin_write_bio_vec(device->name, bvec, position);
		break;
#else
	case internal_device_type_plugin:	//Disabled
#endif //USE_PLUGINS

	default:
		//E.g. a device of a tDisk which is not added yet
		printk_ratelimited(KERN_ERR "tDisk: Invalid internal device type: %d\n", device->type);
		ret = -ENODEV;
		break;
	}

#ifdef MEASURE_PERFORMANCE
	update_performance(WRITE, startTime, ktime_get_ns(), bvec->bv_len, &device->performance);
#else
//#pragma message "Performance measurement is disabled"
#endif //MEASURE_PERFORMANCE

	return ret;
}

/**
  * Generic function that reads a bio_vec from a device.
  * The device can be a file or a plugin.
 **/
inline static int read_bio_vec(struct td_internal_device *device, struct bio_vec *bvec, loff_t *position)
{
	int ret;

#ifdef MEASURE_PERFORMANCE
	u64 startTime = ktime_get_ns();
#else
//#pragma message "Performance measurement is disabled"
#endif //MEASURE_PERFORMANCE

	//Record bytes read
	device->bytes_read += bvec->bv_len;

	switch(device->type)
	{
#ifdef USE_FILES
	case internal_device_type_file:
		if(unlikely(!device->file))return -ENODEV;
		ret = file_read_bio_vec(device->file, bvec, position, device->direct_io);
		break;
#else
	case internal_device_type_file:	//Disabled
#endif //USE_FILES

#ifdef USE_PLUGINS
	case internal_device_type_plugin:
		ret = plugin_read_bio_vec(device->name, bvec, position);
		break;
#else
	case internal_device_type_plugin:	//Disabled
#endif //USE_PLUGINS

	default:
		//E.g. a device of a tDisk which is not added yet
		printk_ratelimited(KERN_ERR "tDisk: Invalid internal device type: %d\n", device->type);
		ret = -ENODEV;
		break;
	}

#ifdef MEASURE_PERFORMANCE
	update_performance(READ, startTime, ktime_get_ns(), bvec->bv_len, &device->performance);
#else
//#pragma message "Performance measurement is disabled"
#endif //MEASURE_PERFORMANCE

	return ret;
}

#ifdef ASYNC_OPERATIONS

/**
  * Generic function that writes a bio_vec asynchronously to a device.
  * The device can be a file or a plugin. The callback is called
  * with a negative error code or a value >= 0 on success.
 **/
inline static void write_bio_vec_async(struct td_internal_device *device, struct bio_vec *bvec, loff_t position, void *private_data, void (*callback)(void*,long))
{
	//Record bytes written
	device->bytes_written += bvec->bv_len;

	switch(device->type)
	{
#ifdef USE_FILES
	case internal_device_type_file:
		if(unlikely(!device->file))
		{
			if(callback)callback(private_data, -ENODEV);
			break;
		}
		file_write_bio_vec_async(device->file, bvec, position, device->direct_io, private_data, callback);
		break;
#else
	case internal_device_type_file:	//Disabled
#endif //USE_FILES

#ifdef USE_PLUGINS
	case internal_device_type_plugin:
		plugin_write_bio_vec_async(device->name, bvec, position, private_data, callback);
		break;
#else
	case internal_device_type_plugin:	//Disabled
#endif //USE_PLUGINS

	default:
		//E.g. a device of a tDisk which is not added yet
		printk_ratelimited(KERN_ERR "tDisk: Invalid internal device type: %d\n", device->type);
		if(callback)callback(private_data, -ENODEV);
		break;
	}
}

/**
  * Generic function that reads a bio_vec asynchronously from a device.
  * The device can be a file or a plugin. The callback is called
  * with a negative error code or a value >= 0 on success.
 **/
inline static void read_bio_vec_async(struct td_internal_device *device, struct bio_vec *bvec, loff_t position, void *private_data, void (*callback)(void*,long))
{
	//Record bytes read
	device->bytes_read += bvec->bv_len;

	switch(device->type)
	{
#ifdef USE_FILES
	case internal_device_type_file:
		if(unlikely(!device->file))
		{
			if(callback)callback(private_data, -ENODEV);
			break;
		}
		file_read_bio_vec_async(device->file, bvec, position, device->direct_io, private_data, callback);
		break;
#else
	case internal_device_type_file:	//Disabled
#endif //USE_FILES

#ifdef USE_PLUGINS
	case internal_device_type_plugin:
		plugin_read_bio_vec_async(device->name, bvec, position, private_data, callback);
		break;
#else
	case internal_device_type_plugin:	//Disabled
#endif //USE_PLUGINS

	default:
		//E.g. a device of a tDisk which is not added yet
		printk_ratelimited(KERN_ERR "tDisk: Invalid internal device type: %d\n", device->type);
		if(callback)callback(private_data, -ENODEV);
		break;
	}
}

#endif //ASYNC_OPERATIONS

/**
  * Generic function that flushes a device.
  * The device can be a file or a plugin.
 **/
inline static int flush_device(struct td_internal_device *device)
{
	switch(device->type)
	{
#ifdef USE_FILES
	case internal_device_type_file:
		if(unlikely(!device->file))return -ENODEV;
		return file_flush(device->file);
#else
	case internal_device_type_file:	//Disabled
#endif //USE_FILES

#ifdef USE_PLUGINS
	case internal_device_type_plugin:
		return plugin_flush(device->name);
#else
	case internal_device_type_plugin:	//Disabled
#endif //USE_PLUGINS

	default:
		//E.g. a device of a tDisk which is not added yet
		printk_ratelimited(KERN_ERR "tDisk: Invalid internal device type: %d\n", device->type);
		return -ENODEV;
	}
}

/**
  * Generic function that allocs space on a device.
  * The device can be a file or a plugin.
 **/
inline static int device_alloc(struct td_internal_device *device, loff_t position, unsigned int length)
{
	switch(device->type)
	{
#ifdef USE_FILES
	case internal_device_type_file:
		if(unlikely(!device->file))return -ENODEV;
		return file_alloc(device->file, position, length);
#else
	case internal_device_type_file:	//Disabled
#endif //USE_FILES

#ifdef USE_PLUGINS
	case internal_device_type_plugin:
		return 0; //TODO
#else
	case internal_device_type_plugin:	//Disabled
#endif //USE_PLUGINS

	default:
		//E.g. a device of a tDisk which is not added yet
		printk_ratelimited(KERN_ERR "tDisk: Invalid internal device type: %d\n", device->type);
		return -ENODEV;
	}
}

/**
  * Generic function that checks if a device is ready or not.
  * The device can be a file or a plugin.
 **/
inline static bool device_is_ready(struct td_internal_device *device)
{
	switch(device->type)
	{
#ifdef USE_FILES
	case internal_device_type_file:
		return (device->file != NULL);
#else
	case internal_device_type_file:	//Disabled
#endif //USE_FILES

#ifdef USE_PLUGINS
	case internal_device_type_plugin:
		return plugin_is_loaded(device->name);
#else
	case internal_device_type_plugin:	//Disabled
#endif //USE_PLUGINS

	default:
		//E.g. a device of a tDisk which is not added yet
		return false;
	}
}

#endif //TDSIK_DEVICE_OPERATIONS_H
