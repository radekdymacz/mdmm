#include "webOriginal.h"

#include "nativeOriginalData.h"

std::string mdmmWeb::loadOriginal(const uint8_t* const _data, const size_t _size) { return mdNative::loadOriginalData(_data, _size); }
