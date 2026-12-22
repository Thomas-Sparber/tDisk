/**
  *
  * tDisk Driver
  * @author Thomas Sparber (2015-2016)
  *
 **/

#ifndef TDISK_FILE_H
#define TDISK_FILE_H

#include <tdisk/config.h>
#include <tdisk/interface.h>

#ifdef USE_FILES

#include "kernel_headers.h"

/**
  * Since kernel 6.0 the direction of an iov_iter is described
  * from the point of view of the data buffer: ITER_SOURCE means
  * the buffer is read from (-> writing to a file), ITER_DEST means
  * the buffer is written to (-> reading from a file). The iterator
  * type (ITER_BVEC) is no longer passed by the caller.
 **/
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,0,0)
#define TD_ITER_SOURCE ITER_SOURCE
#define TD_ITER_DEST ITER_DEST
#else
#define TD_ITER_SOURCE (ITER_BVEC | WRITE)
#define TD_ITER_DEST (ITER_BVEC | READ)
#endif

/**
  * Returns the size of a file 
 **/
inline static loff_t file_get_size(struct file *file)
{
	return i_size_read(file->f_mapping->host);
}

/**
  * Allocates the given space in the given file
 **/
inline static int file_alloc(struct file *file, loff_t pos, unsigned int length)
{
	//We use punch hole to reclaim the free space used by the image a.k.a. discard.
	long ret;
	int mode = FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE;

	if((!file->f_op->fallocate))
		return -EOPNOTSUPP;

	ret = file->f_op->fallocate(file, mode, pos, length);

	if(unlikely(ret && ret != -EINVAL && ret != -EOPNOTSUPP))
		ret = -EIO;

	return (int)ret;
}

/**
  * Flushes the given file
 **/
inline static int file_flush(struct file *file)
{
	return vfs_fsync(file, 0);
}

/**
  * Returns whether direct I/O can be used for the given file. This is only
  * done for block devices: tDisk requests are always 512 byte aligned, which
  * fulfils their requirements. (For regular files the requirements depend
  * on the filesystem.)
 **/
inline static bool file_can_direct_io(struct file *file)
{
	return S_ISBLK(file_inode(file)->i_mode) && (file->f_mode & FMODE_CAN_ODIRECT);
}

/**
  * Reads or writes the given bio_vec from/to the file at the given position.
  * With direct, the page cache of the file is bypassed (O_DIRECT). If the
  * request doesn't fulfil the alignment requirements of direct I/O (e.g. the
  * small index updates), buffered I/O is used. Returns the amount of bytes
  * or a negative error code. pos is advanced.
 **/
inline static int file_rw_bio_vec(struct file *file, struct bio_vec *bvec, loff_t *pos, bool write, bool direct)
{
	ssize_t ret;
	struct iov_iter i;

	if(direct)
	{
		struct kiocb kiocb;

		iov_iter_bvec(&i, write ? TD_ITER_SOURCE : TD_ITER_DEST, bvec, 1, bvec->bv_len);
		init_sync_kiocb(&kiocb, file);
		kiocb.ki_pos = *pos;
		kiocb.ki_flags |= IOCB_DIRECT;

		ret = write ? file->f_op->write_iter(&kiocb, &i) : file->f_op->read_iter(&kiocb, &i);

		if(ret != -EINVAL)
		{
			if(ret > 0)*pos += ret;
			return (int)ret;
		}

		//Not aligned: using buffered I/O
	}

	iov_iter_bvec(&i, write ? TD_ITER_SOURCE : TD_ITER_DEST, bvec, 1, bvec->bv_len);

	if(write)
	{
		file_start_write(file);
#if LINUX_VERSION_CODE <= KERNEL_VERSION(4,12,14)
		ret = vfs_iter_write(file, &i, pos);
#else
		ret = vfs_iter_write(file, &i, pos, 0);
#endif
		file_end_write(file);
	}
	else
	{
#if LINUX_VERSION_CODE <= KERNEL_VERSION(4,12,14)
		ret = vfs_iter_read(file, &i, pos);
#else
		ret = vfs_iter_read(file, &i, pos, 0);
#endif
	}

	return (int)ret;
}

/**
  * This function writes the given bio_vec to
  * file at the given position.
 **/
inline static int file_write_bio_vec(struct file *file, struct bio_vec *bvec, loff_t *pos, bool direct)
{
	return file_rw_bio_vec(file, bvec, pos, true, direct);
}

/**
  * This function reads the given bio_vec from
  * file at the given position.
 **/
inline static int file_read_bio_vec(struct file *file, struct bio_vec *bvec, loff_t *pos, bool direct)
{
	return file_rw_bio_vec(file, bvec, pos, false, direct);
}

/**
  * Reads or writes the given buffer (which can be vmalloc memory)
  * from/to the file at the given position. The data is copied through a
  * page, so the buffer doesn't need any alignment.
  * Returns 0 on success or a negative error code.
 **/
inline static int file_rw_data(struct file *file, void *data, loff_t pos, unsigned int length, bool write, bool direct)
{
	int ret = 0;
	struct page *p = alloc_page(GFP_NOIO);

	if(!p)return -ENOMEM;

	while(length)
	{
		unsigned int len = (length > PAGE_SIZE) ? (unsigned int)PAGE_SIZE : length;
		struct bio_vec bvec = {
			.bv_page = p,
			.bv_len = len,
			.bv_offset = 0
		};
		int done;

		if(write)memcpy(page_address(p), data, len);

		done = file_rw_bio_vec(file, &bvec, &pos, write, direct);
		if(unlikely(done < 0))
		{
			ret = done;
			break;
		}

		//End of file
		if(unlikely(done == 0))
		{
			ret = -EIO;
			break;
		}

		if(!write)memcpy(data, page_address(p), (size_t)done);

		data += done;
		length -= (unsigned int)done;
	}

	__free_page(p);
	return ret;
}

/**
  * This function writes the given bytes to
  * file at the given position.
 **/
inline static int file_write_data(struct file *file, void *data, loff_t pos, unsigned int length, bool direct)
{
	return file_rw_data(file, data, pos, length, true, direct);
}

/**
  * This function reads the given bytes from
  * file at the given position.
 **/
inline static int file_read_data(struct file *file, void *data, loff_t pos, unsigned int length, bool direct)
{
	return file_rw_data(file, data, pos, length, false, direct);
}

/*************************** AIO *******************************/

#ifdef ASYNC_OPERATIONS

/**
  * Data of an asynchronous file operation. It lives until the
  * operation is finished.
 **/
struct aio_data
{
	struct kiocb iocb;

	//The iterator references the bio_vec until the I/O is finished
	struct bio_vec bvec;
	struct iov_iter iter;

	bool write;
	void *private_data;
	void (*callback)(void*,long);
}; //end struct aio_data

/**
  * Collects the results of multiple asynchronous operations
  * (e.g. all segments of a request)
 **/
struct multi_aio_data
{
	atomic_t ret;
	atomic_t remaining;
	long length;
	void *private_data;
	void (*callback)(void*,long);
}; //end struct multi_aio_data

/**
  * Called when an asynchronous file operation finished. This can happen
  * in interrupt context.
 **/
inline static void file_aio_complete(struct kiocb *iocb, long ret)
{
	struct aio_data *data = container_of(iocb, struct aio_data, iocb);

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,6,0)
	if(data->write)kiocb_end_write(iocb);
#endif

	if(ret >= 0 && (size_t)ret < data->bvec.bv_len)
	{
		if(data->write)ret = -EIO;
		else
		{
			//Short read (end of file): the rest is zero
			zero_user(data->bvec.bv_page, data->bvec.bv_offset + (unsigned int)ret, data->bvec.bv_len - (unsigned int)ret);
			ret = data->bvec.bv_len;
		}
	}

	if(ret > 0 && !data->write)flush_dcache_page(data->bvec.bv_page);

	if(data->callback)data->callback(data->private_data, ret);
	kfree(data);
}

/**
  * Callback for one of multiple operations. When the last one finished,
  * the callback of the multi_aio_data is called with the total length
  * or -EIO if any of them failed.
 **/
inline static void file_multi_aio_complete(void *private_data, long ret)
{
	struct multi_aio_data *data = private_data;

	if(ret < 0)atomic_inc(&data->ret);

	if(atomic_dec_and_test(&data->remaining))
	{
		if(unlikely(atomic_read(&data->ret) != 0))data->length = -EIO;

		if(data->callback)data->callback(data->private_data, data->length);

		kfree(data);
	}
}

/**
  * Reads or writes the given bio_vec asyncronously from/to the file at
  * the given position. The callback is called with the amount of bytes
  * or a negative error code when the operation is finished.
 **/
inline static void file_rw_bio_vec_async(struct file *file, struct bio_vec *bvec, loff_t pos, bool write, bool direct, void *private_data, void (*callback)(void*,long))
{
	ssize_t ret;
	struct aio_data *data = kmalloc(sizeof(struct aio_data), GFP_NOIO);

	if(!data)
	{
		if(callback)callback(private_data, -ENOMEM);
		return;
	}

	data->bvec = *bvec;
	data->write = write;
	data->private_data = private_data;
	data->callback = callback;

 retry:
	iov_iter_bvec(&data->iter, write ? TD_ITER_SOURCE : TD_ITER_DEST, &data->bvec, 1, data->bvec.bv_len);

	init_sync_kiocb(&data->iocb, file);
	data->iocb.ki_pos = pos;
	data->iocb.ki_complete = file_aio_complete;
	if(direct)data->iocb.ki_flags |= IOCB_DIRECT;

	if(write)
	{
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,6,0)
		kiocb_start_write(&data->iocb);
		ret = file->f_op->write_iter(&data->iocb, &data->iter);
#else
		file_start_write(file);
		ret = file->f_op->write_iter(&data->iocb, &data->iter);
		file_end_write(file);
#endif
	}
	else ret = file->f_op->read_iter(&data->iocb, &data->iter);

	//Completion is called later
	if(ret == -EIOCBQUEUED)return;

	//Direct I/O isn't possible for this request: using buffered I/O
	if(ret == -EINVAL && direct)
	{
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,6,0)
		if(write)kiocb_end_write(&data->iocb);
#endif
		direct = false;
		goto retry;
	}

	//The operation finished synchronously
	file_aio_complete(&data->iocb, (long)ret);
}

/**
  * Writes the given bio_vec asyncronously to the file
 **/
inline static void file_write_bio_vec_async(struct file *file, struct bio_vec *bvec, loff_t pos, bool direct, void *private_data, void (*callback)(void*,long))
{
	file_rw_bio_vec_async(file, bvec, pos, true, direct, private_data, callback);
}

/**
  * Reads the given bio_vec asyncronously from the file
 **/
inline static void file_read_bio_vec_async(struct file *file, struct bio_vec *bvec, loff_t pos, bool direct, void *private_data, void (*callback)(void*,long))
{
	file_rw_bio_vec_async(file, bvec, pos, false, direct, private_data, callback);
}

#endif //ASYNC_OPERATIONS

#else
#pragma message "Files are disabled"
#endif //USE_FILES

#endif //TDISK_FILE_H
