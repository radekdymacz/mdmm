#include "nativeOriginalContent.h"

#include <atomic>

#if MDMM_ORIGINAL_CONTENT
namespace mdNative::originalData { const OriginalContent& content(); }	// originalContent/originalContent.cpp
#endif

namespace mdNative
{
	namespace
	{
		std::atomic<const OriginalContent*> g_test{nullptr};
	}

	const OriginalContent& originalContent()
	{
		if(const auto* const test = g_test.load())
			return *test;
#if MDMM_ORIGINAL_CONTENT
		return originalData::content();
#else
		static const OriginalContent none{};
		return none;
#endif
	}

	void setOriginalContentForTest(const OriginalContent* const _content)
	{
		g_test = _content;
	}

	std::vector<std::vector<uint8_t>> splitDumps(const uint8_t* const _data, const size_t _size)
	{
		std::vector<std::vector<uint8_t>> dumps;
		size_t from = _size;
		for(size_t i = 0; i < _size; ++i)
		{
			if(_data[i] == 0xf0)
				from = i;
			else if(_data[i] == 0xf7 && from < i)
			{
				dumps.emplace_back(_data + from, _data + i + 1);
				from = _size;
			}
		}
		return dumps;
	}
}
