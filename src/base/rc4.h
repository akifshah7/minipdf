#pragma once

#include <string>
#include <string_view>

namespace minipdf {

// The data put through RC4 with the key (1 to 256 bytes). The cipher is its
// own inverse: the same call encrypts and decrypts. An empty key gives the
// data back as it is.
std::string rc4(std::string_view key, std::string_view data);

}  // namespace minipdf
