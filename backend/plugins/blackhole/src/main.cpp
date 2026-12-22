#include <iostream>
#include <cstdlib>
#include <string>

#include <blackholetdisk.hpp>
#include <pluginexception.hpp>

using std::cerr;
using std::cout;
using std::endl;
using std::string;
using std::vector;

using namespace td;

int main(int argc, char *args[])
{
	//Size in bytes can be given as first argument, default 1 TiB.
	//Note: the tDisk keeps an index of all sectors in RAM (6 bytes
	//per block), so very large sizes need a lot of memory.
	unsigned long long size = 1024LLU * 1024 * 1024 * 1024;
	if(argc > 1)size = std::strtoull(args[1], nullptr, 0);
	if(size == 0)
	{
		cerr<<"Usage: "<<args[0]<<" [size in bytes]"<<endl;
		return 1;
	}

	try {
		BlackholeTDisk api(size);
		api.registerInKernel();
		api.listen();
	} catch(const PluginException &e) {
		cerr<<"Error: "<<e.what<<endl;
		return 1;
	}

	return 0;
}
