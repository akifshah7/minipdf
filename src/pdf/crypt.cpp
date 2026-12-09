#include "pdf/crypt.h"

#include <algorithm>

#include "base/md5.h"
#include "base/rc4.h"

namespace minipdf::pdf {

namespace {

// What a password is filled up with, from the PDF standard.
const char kPadding[] = "\x28\xBF\x4E\x5E\x4E\x75\x8A\x41\x64\x00\x4E\x56\xFF\xFA\x01\x08"
                        "\x2E\x2E\x00\xB6\xD0\x68\x3E\x80\x2F\x0C\xA9\xFE\x64\x53\x69\x7A";

std::string_view padding() { return std::string_view(kPadding, 32); }

// The key with every byte changed by `round`, as revision 3 uses it for the
// rounds after the first.
std::string keyForRound(std::string_view key, int round) {
    std::string out(key);
    for (char& c : out) c = static_cast<char>(static_cast<uint8_t>(c) ^ static_cast<uint8_t>(round));
    return out;
}

}  // namespace

std::string padPassword(std::string_view password) {
    std::string out(password.substr(0, 32));
    out.append(padding().substr(0, 32 - out.size()));
    return out;
}

std::string fileKey(const StandardSecurity& s, std::string_view userPassword) {
    std::string input = padPassword(userPassword);
    input += s.owner.substr(0, 32);
    const uint32_t p = static_cast<uint32_t>(s.permissions);
    for (int i = 0; i < 4; ++i) input += static_cast<char>(p >> (8 * i));
    input += s.fileId;
    const size_t n = static_cast<size_t>(std::clamp(s.keyBytes, 1, 16));
    std::string digest = md5String(input);
    if (s.revision >= 3) {
        for (int i = 0; i < 50; ++i) digest = md5String(std::string_view(digest).substr(0, n));
    }
    return digest.substr(0, n);
}

std::string userEntry(const StandardSecurity& s, std::string_view key) {
    if (s.revision < 3) return rc4(key, padding());
    std::string input(padding());
    input += s.fileId;
    std::string out = rc4(key, md5String(input));
    for (int round = 1; round <= 19; ++round) out = rc4(keyForRound(key, round), out);
    out.append(16, '\0');
    return out;
}

bool isUserPassword(const StandardSecurity& s, std::string_view password, std::string& key) {
    const std::string tried = fileKey(s, password);
    const std::string expected = userEntry(s, tried);
    // Revision 3 leaves the second half of /U to the program that wrote it.
    const size_t compared = s.revision < 3 ? 32 : 16;
    if (s.user.size() < compared || s.user.compare(0, compared, expected, 0, compared) != 0) return false;
    key = tried;
    return true;
}

std::string objectKey(std::string_view fileKey, int num, int gen) {
    std::string input(fileKey);
    for (int i = 0; i < 3; ++i) input += static_cast<char>(static_cast<uint32_t>(num) >> (8 * i));
    for (int i = 0; i < 2; ++i) input += static_cast<char>(static_cast<uint32_t>(gen) >> (8 * i));
    return md5String(input).substr(0, std::min<size_t>(fileKey.size() + 5, 16));
}

}  // namespace minipdf::pdf
