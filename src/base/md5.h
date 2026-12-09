#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace minipdf {

// The MD5 digest of the bytes (RFC 1321). PDF's older encryption makes its
// keys with it; nothing here relies on it being hard to break.
std::array<uint8_t, 16> md5(std::string_view data);

// The same as a string of 16 bytes, which is how the keys are put together.
std::string md5String(std::string_view data);

}  // namespace minipdf
