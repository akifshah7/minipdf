#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace minipdf::pdf {

// PDF's standard security handler in its first two forms (revisions 2 and
// 3), which encrypt every string and stream of a file with RC4. The key is
// made from the user password and from entries of the file, so a file whose
// user password is empty can be read by anyone: it is locked against
// printing or changing, not against reading.
struct StandardSecurity {
    int revision = 2;         // /R: 2 or 3
    int keyBytes = 5;         // 5 for a 40-bit key; up to 16 in revision 3
    std::string owner, user;  // /O and /U, 32 bytes each
    int32_t permissions = 0;  // /P
    std::string fileId;       // the first string of the trailer's /ID
};

// A password made 32 bytes long: cut off, or filled up from a fixed string.
std::string padPassword(std::string_view password);

// The key of the file for a user password.
std::string fileKey(const StandardSecurity& s, std::string_view userPassword);

// What /U holds when `key` is the file's key: 32 bytes, of which revision 3
// defines the first 16.
std::string userEntry(const StandardSecurity& s, std::string_view key);

// True when the password is the file's user password; `key` is then the
// key of the file.
bool isUserPassword(const StandardSecurity& s, std::string_view password, std::string& key);

// The key for the strings and the stream of one object.
std::string objectKey(std::string_view fileKey, int num, int gen);

}  // namespace minipdf::pdf
