#include <iostream>
#include <cstdlib>
#include <string>

#include <blackholetdisk.hpp>

using std::cerr;
using std::cout;
using std::endl;
using std::string;
using std::vector;

using namespace td;

int main(int argc, char *args[])
{
	//Size in bytes can be given as first argument, default 1 TiB.
//Note: the tDisk keeps an index of all sectors in RAM, so very large
//sizes need a lot of memory (about 32 bytes per block).
unsigned long long size = 1024LLU * 1024 * 1024 * 1024;
if(argc > 1)size = std::strtoull(args[1], nullptr, 0);

BlackholeTDisk api(size);
	api.registerInKernel();
	api.listen();

	return 0;
}
