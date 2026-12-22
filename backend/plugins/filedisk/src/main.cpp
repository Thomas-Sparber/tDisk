/**
  *
  * tDisk filedisk plugin
  * A plugin which stores the data in a regular file. It is mainly used
  * for testing the plugin interface with real data, e.g. when the kernel
  * module is built without support for files (TD_NO_FILES).
  *
  * Usage: filedisk <plugin name> <file> [delay in microseconds]
  * By default the plugin is a ublk block device, which is added to a tDisk
  * by its name (see plugin.hpp). TDISK_PLUGIN_TRANSPORT=netlink uses the
  * netlink interface instead.
  * The optional delay is added to every read and write operation, which
  * makes it possible to simulate a slow device.
  *
 **/

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <plugin.hpp>
#include <pluginexception.hpp>

using std::cerr;
using std::endl;
using std::string;

namespace td
{

class FileTDisk : public Plugin
{
public:
	FileTDisk(const string &str_name, int i_fd, unsigned long long llu_size, unsigned int ui_delay) :
		Plugin(str_name),
		fd(i_fd),
		size(llu_size),
		delay(ui_delay)
	{}

	virtual bool read(unsigned long long offset, char *data, std::size_t length) const
	{
		if(delay)usleep(delay);
		return transfer(offset, data, length, false);
	}

	virtual bool write(unsigned long long offset, const char *data, std::size_t length)
	{
		if(delay)usleep(delay);
		return transfer(offset, const_cast<char*>(data), length, true);
	}

	virtual unsigned long long getSize() const
	{
		return size;
	}

private:
	bool transfer(unsigned long long offset, char *data, std::size_t length, bool doWrite) const
	{
		if(offset + length > size)
		{
			cerr<<"Access beyond end of file: "<<offset<<" + "<<length<<endl;
			return false;
		}

		while(length > 0)
		{
			ssize_t ret = doWrite ? pwrite(fd, data, length, (off_t)offset) : pread(fd, data, length, (off_t)offset);
			if(ret < 0)
			{
				if(errno == EINTR)continue;
				cerr<<(doWrite ? "pwrite" : "pread")<<" failed: "<<strerror(errno)<<endl;
				return false;
			}
			if(ret == 0)
			{
				//End of file. Can't happen because of the check above
				memset(data, 0, length);
				return true;
			}
			data += ret;
			offset += (unsigned long long)ret;
			length -= (std::size_t)ret;
		}
		return true;
	}

	int fd;
	unsigned long long size;
	unsigned int delay;
}; //end class FileTDisk

} //end namespace td

int main(int argc, char *args[])
{
	if(argc < 3)
	{
		cerr<<"Usage: "<<args[0]<<" <plugin name> <file> [delay in microseconds]"<<endl;
		return 1;
	}

	int fd = open(args[2], O_RDWR);
	if(fd < 0)
	{
		cerr<<"Can't open "<<args[2]<<": "<<strerror(errno)<<endl;
		return 1;
	}

	struct stat st;
	if(fstat(fd, &st) != 0)
	{
		cerr<<"Can't stat "<<args[2]<<": "<<strerror(errno)<<endl;
		return 1;
	}

	unsigned int delay = (argc > 3) ? (unsigned int)std::strtoul(args[3], nullptr, 0) : 0;

	try {
		td::FileTDisk plugin(args[1], fd, (unsigned long long)st.st_size, delay);
		plugin.registerInKernel();
		plugin.listen();
	} catch(const td::PluginException &e) {
		cerr<<"Error: "<<e.what<<endl;
		close(fd);
		return 1;
	}

	close(fd);
	return 0;
}
