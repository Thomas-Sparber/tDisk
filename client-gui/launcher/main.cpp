/**
  *
  * tDisk backend share
  * @author Thomas Sparber (2015-2016)
  *
 **/

#include <string>
#include <fstream>
#include <iostream>

#include <utils.hpp>

using std::string;

using namespace td;

int main(int /*argc*/, char *args[])
{
	string folder = utils::dirnameOf(".\\launcher.exe", args[0]);
	string electron_executable = utils::concatPath(folder, "node_modules\\electron-prebuilt\\dist\\electron.exe");
	string arg = utils::concat('"',utils::concatPath(folder, "main.js"),'"');
	
	SetCurrentDirectory(folder.c_str());
	execlp(electron_executable.c_str(), electron_executable.c_str(), arg.c_str(), nullptr);

	return 0;
}