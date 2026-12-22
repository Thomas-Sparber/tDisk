#ifndef WRITEBUFFER_HPP
#define WRITEBUFFER_HPP

#include <algorithm>
#include <cstring>
#include <ctime>
#include <deque>
#include <vector>

#include <historybuffer.hpp>

namespace td
{

typedef HistoryElement WriteBufferElement;

class WriteBuffer
{

public:
	WriteBuffer(unsigned long long llu_maxBytes) :
		maxBytes(llu_maxBytes),
		buffer(),
		lastAccessTime()
	{}

	bool empty() const
	{
		if(buffer.empty())return true;

		for(const WriteBufferElement &e : buffer)
			if(!e.data.empty())return false;

		return true;
	}

	unsigned long long size() const
	{
		unsigned long long s = 0;
		for(const WriteBufferElement &e : buffer)
			s += e.data.size();
		return s;
	}

	std::time_t age() const
	{
		return (std::time(nullptr) - lastAccessTime);
	}

	bool canBeCombined(unsigned long long offset, const char */*data*/, std::size_t length)
	{
		if(buffer.empty())return true;
		if(offset + length == buffer.front().pos)return true;
		if((buffer.back().pos + buffer.back().data.size()) == offset)return true;
		return false;
	}

	bool append(unsigned long long offset, const char *data, std::size_t length)
	{
		if(!buffer.empty() && offset + length == buffer.front().pos)
			buffer.emplace_front(offset, data, length);
		else
			buffer.emplace_back(offset, data, length);

		lastAccessTime = std::time(nullptr);

		return size() >= maxBytes;
	}

	std::vector<char> getAndPop(unsigned long long &outPos)
	{
		std::vector<char> ret;

		if(buffer.empty())
		{
			outPos = 0;
			return ret;
		}
		else outPos = buffer.front().pos;

		for(const WriteBufferElement &e : buffer)
			ret.insert(ret.end(), e.data.begin(), e.data.end());

		lastAccessTime = std::time(nullptr);
		buffer.clear();
		return ret;
	}

	bool read(unsigned long long offset, char *data, std::size_t length)
	{
		if(buffer.empty())return false;
		if(buffer.front().pos > offset || buffer.back().pos+buffer.back().data.size() < offset+length)return false;

		//The elements are contiguous (see canBeCombined)
		unsigned long long pos = offset;
		for(const WriteBufferElement &e : buffer)
		{
			if(length == 0)break;
			if(e.pos + e.data.size() <= pos)continue;

			const std::size_t start = (std::size_t)(pos - e.pos);
			const std::size_t len = std::min(length, e.data.size() - start);
			memcpy(data, &e.data[start], len);
			data += len;
			pos += len;
			length -= len;
		}

		return true;
	}

	/**
	  * Returns whether the buffer contains data of the given range
	 **/
	bool intersects(unsigned long long offset, std::size_t length) const
	{
		for(const WriteBufferElement &e : buffer)
			if(e.pos < offset + length && e.pos + e.data.size() > offset)return true;
		return false;
	}

private:
	unsigned long long maxBytes;
	std::deque<WriteBufferElement> buffer;
	std::time_t lastAccessTime;

}; //end class WriteBuffer

} //end namespace td

#endif //WRITEBUFFER_HPP
