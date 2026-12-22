/**
  *
  * tDisk dropbox plugin
  * Stores the data of a tDisk device in a Dropbox account.
  *
  * Usage: dropbox [configuration file]
  * The default configuration file is /etc/tdisk/dropbox.conf, see
  * dropboxconfig.hpp and dropbox.conf.example for the format.
  *
 **/

#include <iostream>
#include <string>

#include <curldefinitions.hpp>
#include <dropboxconfig.hpp>
#include <dropboxexception.hpp>
#include <dropboxtdisk.hpp>
#include <pluginexception.hpp>

using std::cerr;
using std::endl;
using std::string;

using namespace td;

int main(int argc, char *args[])
{
	if(argc > 2 || (argc == 2 && (string(args[1]) == "-h" || string(args[1]) == "--help")))
	{
		cerr<<"Usage: "<<args[0]<<" [configuration file (default "<<DropboxConfig::defaultFile<<")]"<<endl;
		return 1;
	}

	const string configFile = (argc == 2) ? args[1] : DropboxConfig::defaultFile;
	int ret = 0;

	initCurl();

	try {
		const DropboxConfig config = DropboxConfig::load(configFile);
		DropboxTDisk api(config);
		api.registerInKernel();
		api.listen();
	} catch(const DropboxException &e) {
		cerr<<"Error: "<<e.what<<endl;
		ret = 1;
	} catch(const PluginException &e) {
		cerr<<"Error: "<<e.what<<endl;
		ret = 1;
	}

	cleanupCurl();
	return ret;
}
