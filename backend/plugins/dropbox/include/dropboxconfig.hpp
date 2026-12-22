/**
  *
  * tDisk dropbox plugin
  * Configuration of the plugin. The configuration contains credentials, so it
  * is read from a file which must not be readable by other users.
  *
  * Format: one "key = value" per line, lines starting with # are comments.
  *   consumer_key     Key of the Dropbox app (required)
  *   consumer_secret  Secret of the Dropbox app (required)
  *   access_token     OAuth token of the account. If it is missing, the
  *                    plugin asks for an authorization and prints the token
  *   path             Folder in the Dropbox where the data is stored (default: tdisk)
  *   blocksize        Size of one file in the Dropbox in bytes (default: 163840)
  *   size             Size of the plugin device in bytes (required)
  *   name             Name of the plugin (default: dropbox_<user>_<path>)
  *   history          Amount of blocks which are cached (default: 10)
  *
 **/

#ifndef DROPBOXCONFIG_HPP
#define DROPBOXCONFIG_HPP

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

#include <sys/stat.h>

#include <dropboxexception.hpp>

namespace td
{

struct DropboxConfig
{
	DropboxConfig() :
		consumerKey(),
		consumerSecret(),
		accessToken(),
		path("tdisk"),
		blocksize(163840),
		size(0),
		name(),
		history(10)
	{}

	std::string consumerKey;
	std::string consumerSecret;
	std::string accessToken;
	std::string path;
	unsigned int blocksize;
	unsigned long long size;
	std::string name;
	unsigned int history;

	/** Default location of the configuration file **/
	static constexpr const char *defaultFile = "/etc/tdisk/dropbox.conf";

	/**
	  * Reads the configuration from the given file.
	  * Throws a DropboxException on errors.
	 **/
	static DropboxConfig load(const std::string &file)
	{
		struct stat st;
		if(stat(file.c_str(), &st) != 0)
			throw DropboxException("Can't read the configuration ", file, ": ", strerror(errno));

		//The file contains credentials
		if(st.st_mode & (S_IRWXG | S_IRWXO))
			throw DropboxException("The configuration ", file, " contains credentials and must not be accessible by other users (chmod 600 ", file, ")");

		std::ifstream in(file);
		if(!in)throw DropboxException("Can't open the configuration ", file);

		DropboxConfig config;
		std::string line;
		unsigned int lineNumber = 0;
		while(std::getline(in, line))
		{
			lineNumber++;
			line = trim(line);
			if(line.empty() || line[0] == '#')continue;

			const std::size_t eq = line.find('=');
			if(eq == std::string::npos)
				throw DropboxException(file, ":", lineNumber, ": expected \"key = value\"");

			const std::string key = trim(line.substr(0, eq));
			const std::string value = trim(line.substr(eq + 1));

			if(key == "consumer_key")config.consumerKey = value;
			else if(key == "consumer_secret")config.consumerSecret = value;
			else if(key == "access_token")config.accessToken = value;
			else if(key == "path")config.path = value;
			else if(key == "blocksize")config.blocksize = (unsigned int)toNumber(value, file, lineNumber);
			else if(key == "size")config.size = toNumber(value, file, lineNumber);
			else if(key == "name")config.name = value;
			else if(key == "history")config.history = (unsigned int)toNumber(value, file, lineNumber);
			else throw DropboxException(file, ":", lineNumber, ": unknown key \"", key, "\"");
		}

		if(config.consumerKey.empty() || config.consumerSecret.empty())
			throw DropboxException(file, ": consumer_key and consumer_secret are required");
		if(config.size == 0)
			throw DropboxException(file, ": size is required");
		if(config.blocksize == 0)
			throw DropboxException(file, ": blocksize must not be 0");

		return config;
	}

private:
	static std::string trim(const std::string &s)
	{
		const std::size_t start = s.find_first_not_of(" \t\r\n");
		if(start == std::string::npos)return "";
		const std::size_t end = s.find_last_not_of(" \t\r\n");
		return s.substr(start, end - start + 1);
	}

	static unsigned long long toNumber(const std::string &value, const std::string &file, unsigned int lineNumber)
	{
		char *end = nullptr;
		errno = 0;
		const unsigned long long n = std::strtoull(value.c_str(), &end, 0);
		if(errno != 0 || end == value.c_str() || *end != 0)
			throw DropboxException(file, ":", lineNumber, ": \"", value, "\" is not a number");
		return n;
	}

}; //end struct DropboxConfig

} //end namespace td

#endif //DROPBOXCONFIG_HPP
