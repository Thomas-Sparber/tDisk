/**
  *
  * tDisk plugin base
  * ublk block device, see ublkdevice.hpp
  *
 **/

#include <atomic>
#include <cerrno>
#include <exception>
#include <thread>
#include <cstdlib>
#include <cstring>
#include <string>

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <liburing.h>
#include <linux/ublk_cmd.h>

#include <pluginexception.hpp>
#include <ublkdevice.hpp>

using std::string;
using namespace td;

namespace
{

string errorString(int err)
{
	return string(strerror(err < 0 ? -err : err));
}

/**
  * Waits until the given device node exists (it is created by udev)
 **/
bool waitForFile(const string &path, unsigned int timeoutMs)
{
	for(unsigned int waited = 0; waited <= timeoutMs; waited += 10)
	{
		if(access(path.c_str(), F_OK) == 0)return true;
		usleep(10000);
	}
	return false;
}

} //end anonymous namespace

UblkDevice::UblkDevice(unsigned long long size, Handler h, unsigned int ui_queueDepth) :
	handler(h),
	queueDepth(ui_queueDepth),
	maxIoBytes(512 * 1024),
	devId(-1),
	controlFd(-1),
	charFd(-1),
	controlRing(new io_uring()),
	ioRing(new io_uring()),
	descriptors(nullptr),
	descriptorsSize(0),
	buffers(),
	started(false),
	aborted(false)
{
	int ret;
	bool ioRingInitialized = false;

	try {
		controlFd = open("/dev/ublk-control", O_RDWR);
		if(controlFd < 0)throw PluginException("Can't open /dev/ublk-control (is the module ublk_drv loaded?): ", errorString(errno));

		//Control commands need 128 byte submission entries
		ret = io_uring_queue_init(4, controlRing, IORING_SETUP_SQE128);
		if(ret < 0)
		{
			delete controlRing;
			controlRing = nullptr;
			throw PluginException("Can't create the io_uring for ublk control commands: ", errorString(ret));
		}

		//Add the device
		struct ublksrv_ctrl_dev_info info;
		memset(&info, 0, sizeof(info));
		info.nr_hw_queues = 1;
		info.queue_depth = (uint16_t)queueDepth;
		info.max_io_buf_bytes = maxIoBytes;
		info.dev_id = (uint32_t)-1;
		info.flags = UBLK_F_CMD_IOCTL_ENCODE;
		controlCommand(UBLK_U_CMD_ADD_DEV, &info, sizeof(info), 0);
		devId = (int)info.dev_id;
		maxIoBytes = info.max_io_buf_bytes;

		//Parameters of the block device
		struct ublk_params params;
		memset(&params, 0, sizeof(params));
		params.len = sizeof(params);
		params.types = UBLK_PARAM_TYPE_BASIC;
		params.basic.attrs = UBLK_ATTR_VOLATILE_CACHE;	//Flushes are handed over to the plugin
		params.basic.logical_bs_shift = 9;
		params.basic.physical_bs_shift = 12;
		params.basic.io_opt_shift = 12;
		params.basic.io_min_shift = 9;
		params.basic.max_sectors = maxIoBytes >> 9;
		params.basic.dev_sectors = size >> 9;
		controlCommand(UBLK_U_CMD_SET_PARAMS, &params, sizeof(params), 0);

		//The character device which is used for the requests
		const string charPath = "/dev/ublkc" + std::to_string(devId);
		if(!waitForFile(charPath, 5000))throw PluginException("ublk character device ", charPath, " doesn't appear");
		charFd = open(charPath.c_str(), O_RDWR);
		if(charFd < 0)throw PluginException("Can't open ", charPath, ": ", errorString(errno));

		//The descriptors of the requests are shared with the kernel
		const std::size_t page = (std::size_t)sysconf(_SC_PAGESIZE);
		descriptorsSize = (queueDepth * sizeof(struct ublksrv_io_desc) + page - 1) / page * page;
		void *mapped = mmap(nullptr, descriptorsSize, PROT_READ, MAP_SHARED | MAP_POPULATE, charFd, UBLKSRV_CMD_BUF_OFFSET);
		if(mapped == MAP_FAILED)throw PluginException("Can't map the ublk request descriptors: ", errorString(errno));
		descriptors = (struct ublksrv_io_desc*)mapped;

		ret = io_uring_queue_init(queueDepth * 2, ioRing, 0);
		if(ret < 0)throw PluginException("Can't create the io_uring for ublk requests: ", errorString(ret));
		ioRingInitialized = true;

		//One buffer per request. All requests are handed over to the kernel,
		//it completes them when there is a request
		buffers.resize(queueDepth, nullptr);
		for(unsigned int tag = 0; tag < queueDepth; ++tag)
		{
			void *buffer = nullptr;
			if(posix_memalign(&buffer, page, maxIoBytes) != 0)throw PluginException("No memory for the ublk buffers");
			buffers[tag] = (char*)buffer;
			queueIo(tag, UBLK_U_IO_FETCH_REQ, -1);
		}
		ret = io_uring_submit(ioRing);
		if(ret < 0)throw PluginException("Can't submit the ublk requests: ", errorString(ret));

		//Start the device. This adds the block device (see controlCommandWhileProcessing)
		controlCommandWhileProcessing(UBLK_U_CMD_START_DEV, (uint64_t)getpid());
		started = true;

		if(!waitForFile(getPath(), 5000))throw PluginException("ublk block device ", getPath(), " doesn't appear");
	} catch(...) {
		if(!ioRingInitialized)
		{
			delete ioRing;
			ioRing = nullptr;
		}
		cleanup();
		throw;
	}
}

UblkDevice::~UblkDevice()
{
	cleanup();
}

void UblkDevice::cleanup()
{
	if(controlRing && devId >= 0 && started)
	{
		try {
			controlCommandWhileProcessing(UBLK_U_CMD_STOP_DEV, 0);
		} catch(...) {}
		started = false;
	}

	if(ioRing)
	{
		io_uring_queue_exit(ioRing);
		delete ioRing;
		ioRing = nullptr;
	}

	if(descriptors)
	{
		munmap(descriptors, descriptorsSize);
		descriptors = nullptr;
	}

	if(charFd >= 0)
	{
		close(charFd);
		charFd = -1;
	}

	for(char *buffer : buffers)free(buffer);
	buffers.clear();

	if(controlRing && devId >= 0)
	{
		try {
			controlCommand(UBLK_U_CMD_DEL_DEV, nullptr, 0, 0);
		} catch(...) {}
		devId = -1;
	}

	if(controlRing)
	{
		io_uring_queue_exit(controlRing);
		delete controlRing;
		controlRing = nullptr;
	}

	if(controlFd >= 0)
	{
		close(controlFd);
		controlFd = -1;
	}
}

string UblkDevice::getPath() const
{
	return "/dev/ublkb" + std::to_string(devId);
}

void UblkDevice::controlCommand(unsigned int cmd, void *buffer, unsigned int length, uint64_t data)
{
	struct io_uring_sqe *sqe = io_uring_get_sqe(controlRing);
	struct io_uring_cqe *cqe;
	int ret;

	if(!sqe)throw PluginException("No submission entry for a ublk control command");

	memset(sqe, 0, 128);
	sqe->opcode = IORING_OP_URING_CMD;
	sqe->fd = controlFd;
	sqe->cmd_op = cmd;

	struct ublksrv_ctrl_cmd *c = (struct ublksrv_ctrl_cmd*)sqe->cmd;
	c->dev_id = (uint32_t)devId;
	c->queue_id = (uint16_t)-1;
	c->addr = (uint64_t)(uintptr_t)buffer;
	c->len = (uint16_t)length;
	c->data[0] = data;

	ret = io_uring_submit_and_wait(controlRing, 1);
	if(ret < 0)throw PluginException("Can't submit a ublk control command: ", errorString(ret));

	ret = io_uring_wait_cqe(controlRing, &cqe);
	if(ret < 0)throw PluginException("Error waiting for a ublk control command: ", errorString(ret));
	ret = cqe->res;
	io_uring_cqe_seen(controlRing, cqe);

	if(ret < 0)throw PluginException("ublk control command ", cmd & 0xff, " failed: ", errorString(ret));
}

void UblkDevice::controlCommandWhileProcessing(unsigned int cmd, uint64_t data)
{
	std::atomic<bool> done(false);
	std::exception_ptr error;

	std::thread worker([&]() {
		try {
			controlCommand(cmd, nullptr, 0, data);
		} catch(...) {
			error = std::current_exception();
		}
		done = true;
	});

	try {
		//The requests are processed until the command is finished. When the
		//device is stopped, the kernel aborts the requests (process returns
		//false), but it can still be waiting for requests in flight.
		while(!done)
		{
			if(!process(100) && !done)usleep(10000);
		}
	} catch(...) {
		worker.join();
		throw;
	}
	worker.join();

	if(error)std::rethrow_exception(error);
}

void UblkDevice::queueIo(unsigned int tag, unsigned int cmd, int result)
{
	struct io_uring_sqe *sqe = io_uring_get_sqe(ioRing);
	if(!sqe)
	{
		//The ring has twice the size of the queue, so this can't happen
		throw PluginException("No submission entry for a ublk request");
	}

	memset(sqe, 0, sizeof(*sqe));
	sqe->opcode = IORING_OP_URING_CMD;
	sqe->fd = charFd;
	sqe->cmd_op = cmd;
	sqe->user_data = tag;

	struct ublksrv_io_cmd *c = (struct ublksrv_io_cmd*)sqe->cmd;
	c->q_id = 0;
	c->tag = (uint16_t)tag;
	c->result = result;
	c->addr = (uint64_t)(uintptr_t)buffers[tag];
}

bool UblkDevice::process(unsigned int timeoutMs)
{
	struct io_uring_cqe *cqe;
	struct __kernel_timespec timeout;
	unsigned int handled = 0;

	timeout.tv_sec = timeoutMs / 1000;
	timeout.tv_nsec = (long long)(timeoutMs % 1000) * 1000000;

	int ret = io_uring_wait_cqe_timeout(ioRing, &cqe, &timeout);
	if(ret == -ETIME || ret == -EINTR)return true;
	if(ret < 0)throw PluginException("Error waiting for ublk requests: ", errorString(ret));

	//Process all available requests
	while(io_uring_peek_cqe(ioRing, &cqe) == 0)
	{
		const unsigned int tag = (unsigned int)cqe->user_data;
		const int res = cqe->res;
		io_uring_cqe_seen(ioRing, cqe);

		if(res == UBLK_IO_RES_ABORT)
		{
			//The device was stopped
			aborted = true;
			continue;
		}
		if(res != UBLK_IO_RES_OK || tag >= queueDepth)continue;

		const struct ublksrv_io_desc *iod = &descriptors[tag];
		const unsigned int op = ublksrv_get_op(iod);
		const unsigned long long offset = iod->start_sector << 9;
		const std::size_t length = (std::size_t)iod->nr_sectors << 9;
		int result;

		if(length > maxIoBytes)result = -EIO;
		else if(op == UBLK_IO_OP_READ || op == UBLK_IO_OP_WRITE || op == UBLK_IO_OP_FLUSH)
			result = handler(op, offset, buffers[tag], length) ? (int)length : -EIO;
		else result = -EOPNOTSUPP;

		queueIo(tag, UBLK_U_IO_COMMIT_AND_FETCH_REQ, result);
		handled++;
	}

	if(handled)
	{
		ret = io_uring_submit(ioRing);
		if(ret < 0)throw PluginException("Can't submit ublk results: ", errorString(ret));
	}

	return !aborted;
}
