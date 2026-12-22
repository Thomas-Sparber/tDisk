/**
  *
  * tDisk plugin base
  * A ublk block device (kernel >= 6.0, module ublk_drv). The requests of the
  * block device /dev/ublkbN are handed over to a handler in user space.
  * The communication with the kernel uses io_uring, the data is copied by the
  * kernel into/from one buffer per request.
  *
 **/

#ifndef UBLKDEVICE_HPP
#define UBLKDEVICE_HPP

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct io_uring;
struct ublksrv_io_desc;

namespace td
{

class UblkDevice
{
public:
	/**
	  * Handles a request: op is UBLK_IO_OP_READ, UBLK_IO_OP_WRITE or
	  * UBLK_IO_OP_FLUSH. Returns true on success.
	 **/
	typedef std::function<bool(unsigned int op, unsigned long long offset, char *data, std::size_t length)> Handler;

	/**
	  * Creates and starts the block device with the given size in bytes.
	  * Throws a PluginException on error.
	 **/
	UblkDevice(unsigned long long size, Handler handler, unsigned int queueDepth = 32);

	UblkDevice(const UblkDevice&) = delete;
	UblkDevice& operator=(const UblkDevice&) = delete;

	/**
	  * Stops and deletes the block device
	 **/
	~UblkDevice();

	/**
	  * Returns the path of the block device, e.g. /dev/ublkb0
	 **/
	std::string getPath() const;

	/**
	  * Processes requests for up to timeoutMs milliseconds.
	  * Returns false if the device was stopped (e.g. by the kernel)
	 **/
	bool process(unsigned int timeoutMs);

private:
	void controlCommand(unsigned int cmd, void *buffer, unsigned int length, uint64_t data);

	/**
	  * Executes a control command in another thread while requests are
	  * processed. Needed for START_DEV and STOP_DEV: the kernel adds/removes
	  * the block device, which sends requests (e.g. reading the partition
	  * table, flushing) that must be answered while the command waits.
	 **/
	void controlCommandWhileProcessing(unsigned int cmd, uint64_t data);
	void queueIo(unsigned int tag, unsigned int cmd, int result);
	void cleanup();

	Handler handler;
	unsigned int queueDepth;
	unsigned int maxIoBytes;
	int devId;
	int controlFd;
	int charFd;
	io_uring *controlRing;
	io_uring *ioRing;
	ublksrv_io_desc *descriptors;
	std::size_t descriptorsSize;
	std::vector<char*> buffers;
	bool started;
	bool aborted;
}; //end class UblkDevice

} //end namespace td

#endif //UBLKDEVICE_HPP
