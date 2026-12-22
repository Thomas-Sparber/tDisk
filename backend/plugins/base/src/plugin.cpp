#include <netlink/netlink.h>
#include <netlink/socket.h>
#include <netlink/types.h>
#include <netlink/genl/genl.h>
#include <netlink/genl/ctrl.h>
#include <netlink/genl/mngt.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <set>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include <linux/ublk_cmd.h>

namespace td {
	namespace c {
		extern "C" {
			#include <tdisk/interface.h>	//Kernel module interface
		}
	}
}

#include <communication_helper.hpp>
#include <plugin.hpp>
#include <pluginexception.hpp>
#include <ublkdevice.hpp>

using std::cerr;
using std::cout;
using std::endl;
using std::string;
using std::vector;
using std::set;

using namespace td;
using namespace c;

namespace
{

set<Plugin*> currentPlugins;

void signalHandler(int)
{
	//Only async signal safe operations here: stop just sets a flag
	Plugin::stopAllPlugins();
}

void installSignalHandlers()
{
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = signalHandler;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGINT, &sa, nullptr);
	sigaction(SIGTERM, &sa, nullptr);
}

PluginTransport defaultTransport()
{
	const char *env = getenv("TDISK_PLUGIN_TRANSPORT");
	if(env && strcmp(env, "netlink") == 0)return PluginTransport::netlink;
	return PluginTransport::ublk;
}

/**
  * Creates the given directory and all parents
 **/
void makeDirectories(const string &path)
{
	for(std::size_t pos = 1; pos != string::npos; )
	{
		pos = path.find('/', pos);
		const string dir = path.substr(0, pos);
		mkdir(dir.c_str(), 0755);
		if(pos != string::npos)pos++;
	}
}

} //end anonymous namespace

namespace td
{

void Plugin::stopAllPlugins()
{
	for(Plugin *p : currentPlugins)
	{
		p->stop();
	}
}

int worker_function(nl_msg *msg, void *arg)
{
	Plugin *currentPlugin = (Plugin*)arg;
	genlmsghdr *header = genlmsg_hdr(nlmsg_hdr(msg));
	nlattr *attrs = genlmsg_attrdata(header, NLTD_HEADER_SIZE);
	int attributes = genlmsg_attrlen(header, NLTD_HEADER_SIZE);

	if(!currentPlugin)
	{
		cerr<<"Plugin can't be null!"<<endl;
		return -1;
	}

	nlattr *requestNumber = nla_find(attrs, attributes, NLTD_REQ_NUMBER);
	nlattr *offset = nla_find(attrs, attributes, NLTD_REQ_OFFSET);
	nlattr *length = nla_find(attrs, attributes, NLTD_REQ_LENGTH);
	nlattr *buffer = nla_find(attrs, attributes, NLTD_REQ_BUFFER);

	if(!requestNumber)
	{
		cerr<<"Received a message without request number!"<<endl;
		return -1;
	}

	if(!offset || !length)
	{
		cerr<<"Received a message without an offset or length!"<<endl;
		return -1;
	}

	PluginOperation operation;
	if(header->cmd == NLTD_CMD_READ)operation = PluginOperation::read;
	else if(header->cmd ==  NLTD_CMD_WRITE)operation = PluginOperation::write;
	else if(header->cmd ==  NLTD_CMD_SIZE)operation = PluginOperation::size;
	else
	{
		cerr<<"Invalid message type "<<header->cmd<<endl;
		return -1;
	}

	std::size_t l = (std::size_t)nla_get_u32(length);

	vector<char> b;
	if(buffer)
	{
		//Never trust the length field more than the actual attribute
		std::size_t available = (std::size_t)nla_len(buffer);
		if(l > available)l = available;
		b = vector<char>((char*)nla_data(buffer), (char*)nla_data(buffer) + l);
	}

	bool success = currentPlugin->messageReceived(nla_get_u32(requestNumber), operation, nla_get_u64(offset), b, l);

	if(success)return 0;
	else return -1;
}

} //end namespace td

Plugin::Plugin(const string &str_name, unsigned long long maxWriteBytesJoin, unsigned int writeQueues, unsigned int maxHistoryBuffer, bool b_registerInKernel) :
	name(str_name),
	transport(defaultTransport()),
	socket(nullptr),
	familyId(),
	ublk(),
	running(false),
	destroying(false),
	writeBuffers(writeQueues ? writeQueues : 1, maxWriteBytesJoin),
	history(maxHistoryBuffer)
{
	currentPlugins.insert(this);
	installSignalHandlers();

	if(b_registerInKernel)
	{
		registerInKernel();
	}
}

Plugin::~Plugin()
{
	//Normally listen already disconnected the plugin. Otherwise requests
	//which arrive while the device is removed are answered with an error.
	destroying = true;
	unregister();
	currentPlugins.erase(this);
}

string Plugin::symlinkPath() const
{
	return string(TDISK_PLUGIN_DIR) + "/" + name;
}

string Plugin::getDevicePath() const
{
	return ublk ? ublk->getPath() : string();
}

void Plugin::registerInKernel()
{
	unregister();

	if(transport == PluginTransport::netlink)registerNetlink();
	else registerUblk();
}

void Plugin::registerNetlink()
{
	cout<<"Registering plugin \""<<name<<"\" (netlink)"<<endl;

	socket = nl_socket_alloc();
	nl_socket_disable_seq_check(socket);
	nl_socket_modify_cb(socket, NL_CB_VALID, NL_CB_CUSTOM, worker_function, this);
	nl_socket_modify_err_cb(socket, NL_CB_DEBUG, nullptr, nullptr);
	nl_socket_set_buffer_size(socket, 2097152, 2097152);
	genl_connect(socket);
	familyId = genl_ctrl_resolve(socket, NLTD_NAME);
	if(familyId < 0)cerr<<"tDisk netlink interface not found. Is the module built with TD_NETLINK?"<<endl;

	sendNlMessage(socket, NLTD_CMD_REGISTER, 0, familyId,
		createArg<NLTD_PLUGIN_NAME>(name)
	);
}

void Plugin::registerUblk()
{
	if(name.empty() || name.find('/') != string::npos)
		throw PluginException("Invalid plugin name \"", name, "\"");

	ublk.reset(new UblkDevice(getSize(), [this](unsigned int op, unsigned long long offset, char *data, std::size_t length) {
		if(destroying)return false;
		if(op == UBLK_IO_OP_READ)return handleRead(offset, data, length);
		if(op == UBLK_IO_OP_WRITE)return handleWrite(offset, data, length);
		return flushWriteBuffers();
	}));

	//The backend finds the plugin by its name
	makeDirectories(TDISK_PLUGIN_DIR);
	unlink(symlinkPath().c_str());
	if(symlink(ublk->getPath().c_str(), symlinkPath().c_str()) != 0)
		cerr<<"Can't create "<<symlinkPath()<<": "<<strerror(errno)<<endl;

	cout<<"Plugin \""<<name<<"\" is block device "<<ublk->getPath()<<" ("<<symlinkPath()<<")"<<endl;
}

bool Plugin::unregister()
{
	bool wasRegistered = false;

	stop();

	if(socket)
	{
		sendNlMessage(socket, NLTD_CMD_UNREGISTER, 0, familyId,
			createArg<NLTD_PLUGIN_NAME>(name)
		);
		nl_socket_free(socket);
		socket = nullptr;
		wasRegistered = true;
	}

	if(ublk)
	{
		//Only remove the symlink if it still belongs to this plugin
		char target[256];
		ssize_t len = readlink(symlinkPath().c_str(), target, sizeof(target)-1);
		if(len > 0)
		{
			target[len] = 0;
			if(ublk->getPath() == target)unlink(symlinkPath().c_str());
		}

		ublk.reset();
		wasRegistered = true;
	}

	return wasRegistered;
}

void Plugin::listen()
{
	if(!socket && !ublk)registerInKernel();

	running = true;
	if(transport == PluginTransport::netlink)listenNetlink();
	else listenUblk();

	flushWriteBuffers();

	//Disconnect while the derived class still exists: removing the ublk
	//device can cause requests (e.g. a flush) which call read/write
	unregister();
	flushWriteBuffers();
}

void Plugin::listenNetlink()
{
	while(running)
	{
		if(!poll(1000))
		{
			flushAgedWriteBuffers();
			continue;
		}

		int ret = receive();
		if(ret != 0)cout<<"Code: "<<ret<<": "<<nl_geterror(ret)<<endl;
	}
}

void Plugin::listenUblk()
{
	while(running)
	{
		try {
			if(!ublk->process(1000))
			{
				cerr<<"ublk device "<<ublk->getPath()<<" was stopped"<<endl;
				break;
			}
		} catch(const PluginException &e) {
			cerr<<"Error: "<<e.what<<endl;
			break;
		}
		flushAgedWriteBuffers();
	}
}

void Plugin::flushAgedWriteBuffers()
{
	//Flushing buffers when there is nothing to do
	for(WriteBuffer &writeBuffer : writeBuffers)
	{
		if(writeBuffer.age() > 5 && !writeBuffer.empty())
			writeBufferedData(writeBuffer);
	}
}

bool Plugin::poll(unsigned int time)
{
	struct pollfd fd;
	fd.fd = nl_socket_get_fd(socket);
	fd.events = POLLIN;

	const int result = ::poll(&fd, 1, (int)time);

	return (result > 0);
}

int Plugin::receive()
{
	return nl_recvmsgs_default(socket);
}

bool Plugin::writeBufferedData(WriteBuffer &writeBuffer)
{
	unsigned long long oldPos;
	vector<char> oldData = writeBuffer.getAndPop(oldPos);
	if(oldData.empty())return true;

	return write(oldPos, &oldData[0], oldData.size());
}

bool Plugin::flushWriteBuffers()
{
	bool success = true;
	for(WriteBuffer &writeBuffer : writeBuffers)
		if(!writeBufferedData(writeBuffer))success = false;
	return success;
}

bool Plugin::handleRead(unsigned long long offset, char *data, std::size_t length)
{
	//Check read history
	if(history.get(offset, data, length))return true;

	//Check write buffers
	for(WriteBuffer &writeBuffer : writeBuffers)
	{
		if(writeBuffer.read(offset, data, length))return true;

		//Partly buffered data must be written first, otherwise
		//the read would return old data for that part
		if(writeBuffer.intersects(offset, length) && !writeBufferedData(writeBuffer))return false;
	}

	//Finally, call actual read function
	if(!read(offset, data, length))return false;

	history.set(offset, data, length);
	return true;
}

bool Plugin::handleWrite(unsigned long long offset, const char *data, std::size_t length)
{
	bool success;

	//Find suitable write buffer
	WriteBuffer *suitableWriteBuffer = nullptr;
	for(WriteBuffer &writeBuffer : writeBuffers)
	{
		if(writeBuffer.canBeCombined(offset, data, length))
		{
			suitableWriteBuffer = &writeBuffer;
			break;
		}
	}

	//Empty oldest WriteBuffer if nothing suitable was found
	if(!suitableWriteBuffer)
	{
		for(WriteBuffer &writeBuffer : writeBuffers)
		{
			if(!suitableWriteBuffer ||
				writeBuffer.age() > suitableWriteBuffer->age() ||
				(writeBuffer.age() == suitableWriteBuffer->age() && writeBuffer.size() > suitableWriteBuffer->size()))
			{
				suitableWriteBuffer = &writeBuffer;
			}
		}

		if(!writeBufferedData(*suitableWriteBuffer))return false;
	}

	//Other write buffers may contain older data for the same range
	for(WriteBuffer &writeBuffer : writeBuffers)
	{
		if(&writeBuffer != suitableWriteBuffer && writeBuffer.intersects(offset, length) && !writeBufferedData(writeBuffer))
			return false;
	}

	//Save data in WriteBuffer. If it is full, it is written to the actual plugin
	if(suitableWriteBuffer->append(offset, data, length))
		success = writeBufferedData(*suitableWriteBuffer);
	else success = true;

	if(success)history.set(offset, data, length);
	else history.invalidate(offset, length);

	return success;
}

bool Plugin::messageReceived(uint32_t sequenceNumber, PluginOperation operation, unsigned long long offset, vector<char> &data, std::size_t length)
{
	bool success = false;

	if(operation == PluginOperation::read)
	{
		data = vector<char>(length);
		success = (length == 0) || handleRead(offset, &data[0], length);
	}
	else if(operation == PluginOperation::write)
	{
		if(data.size() != length)
		{
			cerr<<"Invalid data size given: "<<data.size()<<"/"<<length<<endl;
			success = false;
		}
		else success = (length == 0) || handleWrite(offset, &data[0], length);
		data.clear();
	}
	else if(operation == PluginOperation::size)
	{
		data = vector<char>(length);
		if(length > 0)snprintf(&data[0], length, "%llu", getSize());
		success = true;
	}
	else
	{
		cerr<<"Invalid message type "<<(char)operation<<endl;
		success = false;
	}

	return sendFinishedMessage(sequenceNumber, data, success);
}

bool Plugin::sendFinishedMessage(uint32_t sequenceNumber, vector<char> &data, bool success)
{
	int ret = success ? 0 : -1;
	std::size_t length = data.size();
	return sendNlMessage(socket, NLTD_CMD_FINISHED, 0, familyId,
		createArg<NLTD_REQ_NUMBER>(sequenceNumber),
		createArg<NLTD_REQ_BUFFER>(data),
		createArg<NLTD_REQ_LENGTH>(length),
		createArg<NLTD_REQ_RET>(ret)
	);
}
