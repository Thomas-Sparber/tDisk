/**
  *
  * tDisk plugin base
  *
  * A plugin is a storage which is used as internal device of a tDisk. A
  * plugin implements read, write and getSize. The base class connects it
  * to the kernel using one of the transports:
  *  - ublk (default): the plugin is a block device /dev/ublkbN (kernel >= 6.0,
  *    module ublk_drv). It is added to a tDisk like any other block device.
  *    A symlink /run/tdisk/plugins/<name> points to the block device, so the
  *    backend can add the plugin by its name.
  *  - netlink: the old interface of the tDisk kernel module. It needs a
  *    module which was built with TD_NETLINK.
  * The transport is chosen with the environment variable
  * TDISK_PLUGIN_TRANSPORT (ublk or netlink) or setTransport.
  *
 **/

#ifndef PLUGIN_HPP
#define PLUGIN_HPP

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <historybuffer.hpp>
#include <writebuffer.hpp>

struct nl_sock;
struct nl_msg;

namespace td
{

class UblkDevice;

enum class PluginOperation : char
{
	read = 'r',
	write = 'w',
	size = 's'
}; //end class PluginOperation

enum class PluginTransport
{
	ublk,
	netlink
}; //end enum class PluginTransport

/** The directory with the symlinks of the ublk plugins **/
#define TDISK_PLUGIN_DIR "/run/tdisk/plugins"

int worker_function(nl_msg *msg, void *arg);

class Plugin
{

public:
	Plugin(const std::string &name="", unsigned long long maxWriteBytesJoin=0, unsigned int writeQueues=1, unsigned int maxHistoryBuffer=0, bool registerInKernel=false);

	Plugin(Plugin &&other) = delete;

	Plugin(const Plugin &other) = delete;

	virtual ~Plugin();

	Plugin& operator= (Plugin &&other) = delete;

	Plugin& operator= (const Plugin &other) = delete;

	/**
	  * Connects the plugin to the kernel (ublk: creates the block device)
	 **/
	void registerInKernel();

	/**
	  * Disconnects the plugin. Returns whether it was connected
	 **/
	bool unregister();

	virtual bool read(unsigned long long offset, char *data, std::size_t length) const = 0;

	virtual bool write(unsigned long long offset, const char *data, std::size_t length) = 0;

	virtual unsigned long long getSize() const = 0;

	/**
	  * Processes requests until stop is called or a signal is received.
	  * Afterwards the plugin is disconnected from the kernel (the ublk device
	  * is removed), so it must be called again with registerInKernel first.
	 **/
	void listen();

	bool isRunning() const
	{
		return running;
	}

	void stop()
	{
		running = false;
	}

	const std::string& getName() const
	{
		return name;
	}

	/**
	  * Returns the block device of a ublk plugin (empty for netlink)
	 **/
	std::string getDevicePath() const;

	PluginTransport getTransport() const
	{
		return transport;
	}

	/**
	  * Sets the transport. Must be called before registerInKernel
	 **/
	void setTransport(PluginTransport t)
	{
		transport = t;
	}

	static void stopAllPlugins();

	friend int td::worker_function(nl_msg *msg, void *arg);

protected:
	/**
	  * Read and write including the history and write buffers
	 **/
	bool handleRead(unsigned long long offset, char *data, std::size_t length);
	bool handleWrite(unsigned long long offset, const char *data, std::size_t length);

	/**
	  * Writes all buffered data
	 **/
	bool flushWriteBuffers();

	bool messageReceived(uint32_t sequenceNumber, PluginOperation operation, unsigned long long offset, std::vector<char> &data, std::size_t length);

	bool sendFinishedMessage(uint32_t sequenceNumber, std::vector<char> &data, bool success);

	bool writeBufferedData(WriteBuffer &writeBuffer);

	void setName(const std::string &str_name)
	{
		bool wasRegistered = unregister();
		name = str_name;
		if(wasRegistered)registerInKernel();
	}

private:
	void registerNetlink();
	void registerUblk();
	void listenNetlink();
	void listenUblk();
	bool poll(unsigned int time);
	int receive();
	void flushAgedWriteBuffers();
	std::string symlinkPath() const;

	std::string name;
	PluginTransport transport;
	mutable struct nl_sock *socket;
	int familyId;
	std::unique_ptr<UblkDevice> ublk;
	bool running;

	//Set in the destructor: the derived class is already destroyed then, so
	//its read/write must not be called anymore
	bool destroying;
	std::vector<WriteBuffer> writeBuffers;
	HistoryBuffer history;

}; //end class Plugin

} //end namespace td

#endif //PLUGIN_HPP
