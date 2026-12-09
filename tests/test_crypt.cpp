#include <sstream>
#include <string>
#include <vector>

#include "app/script.h"
#include "base/md5.h"
#include "base/rc4.h"
#include "check.h"
#include "crypt_vectors.h"
#include "helpers.h"
#include "pdf/crypt.h"
#include "pdf/error.h"
#include "pdf/text.h"

using namespace minipdf;
using namespace minipdf::pdf;
using pdfwriter::Layout;
using pdfwriter::RawPdf;
using pdfwriter::Writer;

namespace {

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

std::string toHex(const std::string& bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (char ch : bytes) {
        const unsigned char c = static_cast<unsigned char>(ch);
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

std::string openError(const std::string& bytes) {
    try {
        Document::fromBytes(bytes);
    } catch (const PdfError& e) {
        return e.what();
    }
    return "";
}

std::vector<std::string> pageTexts(Document& doc) {
    std::vector<std::string> out;
    for (int i = 0; i < doc.pageCount(); ++i) {
        PageContent c = interpretPage(doc, i);
        out.push_back(c.error.empty() ? extractText(c.list) : "error: " + c.error);
    }
    return out;
}

// Three pages with a title that needs escaping in a string, written plain
// (0), with compressed content (1) or packed into object streams (2).
const char* const kTitle = "Locked (sample) \\ with a backslash";

Writer& fill(Writer& w, int mode) {
    w.setInfo(kTitle, "test");
    w.flate = mode >= 1;
    w.layout.objectStreams = mode == 2;
    w.layout.objectsPerStream = 4;
    for (int i = 1; i <= 3; ++i) {
        pdfwriter::Page& p = w.addPage();
        p.font("Helvetica-Bold", 20).text(72, 700, "Locked page " + std::to_string(i));
        p.font("Times-Roman", 11).paragraph(72, 670, 400, 14,
                                            "Some running text (with parentheses) for page " + std::to_string(i) +
                                                ", long enough to wrap onto a second line of the page.");
    }
    return w;
}

std::string sample(int mode, int revision, int bits, void (*adjust)(Writer&) = nullptr) {
    Writer w;
    fill(w, mode);
    w.layout.lock.revision = revision;
    w.layout.lock.keyBits = bits;
    if (adjust) adjust(w);
    return w.build();
}

bool readsLike(Document& doc, Document& open) {
    return doc.pageCount() == open.pageCount() && pageTexts(doc) == pageTexts(open) && doc.info("Title") == kTitle &&
           doc.info("Author") == "test";
}

}  // namespace

TEST(crypt_md5_gives_the_digests_of_its_standard) {
    // The test suite of RFC 1321.
    const std::pair<const char*, const char*> cases[] = {
        {"", "d41d8cd98f00b204e9800998ecf8427e"},
        {"a", "0cc175b9c0f1b6a831c399e269772661"},
        {"abc", "900150983cd24fb0d6963f7d28e17f72"},
        {"message digest", "f96b697d7cb7938d525a2f31aaf161d0"},
        {"abcdefghijklmnopqrstuvwxyz", "c3fcd3d76192e4007dfb496cca67e13b"},
        {"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", "d174ab98d277d9f5a5611c2c9f419d9f"},
        {"12345678901234567890123456789012345678901234567890123456789012345678901234567890",
         "57edf4a22be3c955ac49da2e2107b67a"},
    };
    for (const auto& [text, digest] : cases) CHECK_EQ(toHex(md5String(text)), std::string(digest));

    // Around the ends of its blocks of 64 bytes, where the filling changes;
    // the digests are Python's (hashlib).
    const std::pair<size_t, const char*> lengths[] = {
        {55, "ef1772b6dff9a122358552954ad0df65"},  {56, "3b0c8ac703f828b04c6c197006d17218"},
        {57, "652b906d60af96844ebd21b674f35e93"},  {63, "b06521f39153d618550606be297466d5"},
        {64, "014842d480b571495a4a0363793f7367"},  {65, "c743a45e0d2e6a95cb859adae0248435"},
        {119, "8a7bd0732ed6a28ce75f6dabc90e1613"}, {120, "5f61c0ccad4cac44c75ff505e1f1e537"},
        {128, "e510683b3f5ffe4093d021808bc6ff70"}, {1000, "cabe45dcc9ae5b66ba86600cca6b8ba8"},
    };
    for (const auto& [length, digest] : lengths) CHECK_EQ(toHex(md5String(std::string(length, 'a'))), std::string(digest));
    std::string everyByte;
    for (int i = 0; i < 256; ++i) everyByte += static_cast<char>(i);
    CHECK_EQ(toHex(md5String(everyByte)), std::string("e2c865db4162bed963bfaa9ef6ac18f0"));
}

TEST(crypt_rc4_gives_its_known_answers) {
    CHECK_EQ(toHex(rc4("Key", "Plaintext")), std::string("bbf316e8d940af0ad3"));
    CHECK_EQ(toHex(rc4("Wiki", "pedia")), std::string("1021bf0420"));
    CHECK_EQ(toHex(rc4("Secret", "Attack at dawn")), std::string("45a01f645fc35b383552544b9bf5"));
    // The same call undoes it, for keys of every length PDF uses and data with every byte.
    std::string data;
    for (int i = 0; i < 700; ++i) data += static_cast<char>(i * 7);
    for (size_t length : {size_t(5), size_t(10), size_t(16)}) {
        const std::string key = noise(length, 9);
        CHECK(rc4(key, data) != data);
        CHECK_EQ(rc4(key, rc4(key, data)), data);
    }
    CHECK_EQ(rc4("", data), data);
    CHECK_EQ(rc4("Key", ""), std::string());
}

TEST(crypt_passwords_are_made_32_bytes_long) {
    CHECK_EQ(toHex(padPassword("")), std::string("28bf4e5e4e758a4164004e56fffa01082e2e00b6d0683e802f0ca9fe6453697a"));
    CHECK_EQ(toHex(padPassword("ab")), std::string("616228bf4e5e4e758a4164004e56fffa01082e2e00b6d0683e802f0ca9fe6453"));
    CHECK_EQ(padPassword(std::string(40, 'x')), std::string(32, 'x'));
}

TEST(crypt_reads_the_files_ghostscript_locked) {
    auto open = Document::fromBytes(fromHex(kGhostscriptPlainPdf));
    CHECK(open->encryption().empty());
    CHECK_EQ(open->pageCount(), 2);
    CHECK_EQ(pageTexts(*open)[0], std::string(kLockedFirstPage));

    for (const LockedPdf& locked : kGhostscriptLockedPdfs) {
        const std::string bytes = fromHex(locked.pdf);
        CHECK(contains(bytes, "/Encrypt"));
        auto doc = Document::fromBytes(bytes);
        CHECK_EQ(doc->encryption(), "RC4 with a " + std::to_string(locked.keyBits) + "-bit key; opened without a password");
        CHECK_EQ(doc->trailer().get("Encrypt").isRef(), true);
        CHECK_EQ(doc->pageCount(), 2);
        CHECK_EQ(doc->info("Title"), std::string(kLockedTitle));
        CHECK_EQ(doc->info("Author"), std::string("minipdf tests"));
        CHECK_EQ(pageTexts(*doc)[0], std::string(kLockedFirstPage));
        CHECK_EQ(pageTexts(*doc)[1], std::string(kLockedSecondPage));
        CHECK(doc->warnings().empty());
        CHECK(interpretPage(*doc, 0).warnings.empty());
    }

    // One that has a user password does not open, and says why.
    const std::string needsPassword = fromHex(kGhostscriptPasswordPdf);
    CHECK_EQ(openError(needsPassword), std::string("the file is password-protected (encrypted) and needs a password to "
                                                   "open, which minipdf cannot ask for yet"));
    CHECK_THROWS(Document::fromBytes(needsPassword), NotSupported);
}

TEST(crypt_locked_files_read_like_open_ones) {
    for (int mode = 0; mode <= 2; ++mode) {
        auto open = Document::fromBytes(sample(mode, 0, 40));
        CHECK(open->encryption().empty());
        CHECK_EQ(open->pageCount(), 3);
        for (const auto& [revision, bits] : {std::pair{2, 40}, std::pair{3, 40}, std::pair{3, 56}, std::pair{3, 128}}) {
            for (bool direct : {false, true}) {
                Writer w;
                fill(w, mode);
                w.layout.lock.revision = revision;
                w.layout.lock.keyBits = bits;
                w.layout.lock.direct = direct;
                const std::string bytes = w.build();
                // Nothing of the text is left to read in the file.
                CHECK(!contains(bytes, "Locked"));
                CHECK(!contains(bytes, "running text"));
                auto doc = Document::fromBytes(bytes);
                CHECK_EQ(doc->encryption(), "RC4 with a " + std::to_string(bits) + "-bit key; opened without a password");
                CHECK_EQ(doc->trailer().get("Encrypt").isRef(), !direct);
                CHECK(readsLike(*doc, *open));
                CHECK(doc->warnings().empty());
                CHECK(!doc->rebuilt());
            }
        }
    }
}

TEST(crypt_says_why_a_locked_file_does_not_open) {
    // A user password.
    const std::string withPassword = sample(0, 2, 40, [](Writer& w) { w.layout.lock.userPassword = "reader"; });
    CHECK(contains(openError(withPassword), "needs a password to open"));
    CHECK_THROWS(Document::fromBytes(withPassword), NotSupported);
    CHECK(contains(openError(sample(2, 3, 128, [](Writer& w) { w.layout.lock.userPassword = "reader"; })),
                   "needs a password to open"));

    // Other ways of encrypting, by what the dictionary says of itself.
    Writer w;
    w.addPage().font("Helvetica", 12).text(72, 700, "x");
    const std::string good = w.build();
    const std::string o = " /O <" + std::string(64, '0') + "> /U <" + std::string(64, '1') + "> /P -4 >> /Root";
    auto with = [&](const std::string& entries) {
        std::string bytes = good;
        bytes.replace(bytes.rfind("/Root"), 5, "/Encrypt << " + entries + o);
        return openError(bytes);
    };
    CHECK(contains(with("/Filter /Standard /V 4 /R 4 /Length 128"), "in a way minipdf cannot read yet (/V 4 /R 4"));
    CHECK(contains(with("/Filter /Standard /V 5 /R 6"), "in a way minipdf cannot read yet (/V 5 /R 6"));
    CHECK(contains(with("/Filter /Standard"), "in a way minipdf cannot read yet (/V 0 /R 0"));
    CHECK(contains(with("/Filter /Adobe.PubSec /V 1 /R 2"), "by /Adobe.PubSec, which is not the standard way"));
    CHECK(contains(with("/Filter /Standard /V 2 /R 3 /Length 4000"), "the dictionary that says how is damaged"));
    // The right kind, but the file's own entries do not fit the empty password.
    CHECK(contains(with("/Filter /Standard /V 1 /R 2"), "needs a password to open"));
    std::string noDictionary = good;
    noDictionary.replace(noDictionary.rfind("/Root"), 5, "/Encrypt 77 0 R /Root");
    CHECK(contains(openError(noDictionary), "the dictionary that says how cannot be read"));
    // All of them say first what the matter is.
    CHECK(openError(noDictionary).find("the file is password-protected (encrypted)") == 0);
}

TEST(crypt_damaged_locked_files_are_repaired_like_open_ones) {
    for (int mode : {0, 2}) {
        auto open = Document::fromBytes(sample(mode, 0, 40));
        const std::string good = sample(mode, 3, 128);

        // Bytes in front of the header, and offsets that are all off.
        auto late = Document::fromBytes("HTTP/1.1 200 OK\r\n\r\n" + good);
        CHECK(readsLike(*late, *open));
        auto shifted = Document::fromBytes(sample(mode, 3, 128, [](Writer& w) { w.layout.offsetError = 7; }));
        CHECK(readsLike(*shifted, *open));

        // A startxref that leads nowhere: the file is read through, and its
        // trailer, which is still there, says how it is locked.
        std::string lost = good;
        const size_t at = lost.rfind("startxref\n") + 10;
        lost.replace(at, lost.find('\n', at) - at, "7");
        auto rebuilt = Document::fromBytes(lost);
        CHECK(rebuilt->rebuilt());
        CHECK(!rebuilt->encryption().empty());
        CHECK(readsLike(*rebuilt, *open));
    }

    // With the trailer gone there is no key to be had: the file says so and
    // does not come up as pages of noise.
    const std::string good = sample(0, 2, 40);
    const std::string cut = pdfwriter::withoutTrailer(good);
    CHECK(contains(cut, "/Filter /Standard"));
    CHECK_EQ(openError(cut), std::string("the file is password-protected (encrypted), and the end of the file, which "
                                         "holds part of what is needed to read it, is lost"));

    // Bytes changed at random: whatever comes of it, it ends.
    for (int mode : {0, 2}) {
        const std::string sound = sample(mode, 3, 128);
        uint32_t state = 77;
        auto next = [&] {
            state = state * 1664525u + 1013904223u;
            return state >> 8;
        };
        for (int round = 0; round < 1500; ++round) {
            std::string bytes = sound;
            for (int i = 0, n = 1 + static_cast<int>(next() % 3); i < n; ++i) {
                bytes[next() % bytes.size()] = static_cast<char>(next());
            }
            try {
                auto doc = Document::fromBytes(bytes);
                pageTexts(*doc);
                doc->info("Title");
            } catch (const PdfError&) {
            }
        }
    }
}

TEST(crypt_info_says_that_the_file_is_locked) {
    const std::string path = tempPath("crypt_locked.pdf");
    {
        Writer w;
        fill(w, 0);
        w.layout.lock.revision = 2;
        CHECK(w.save(path));
    }
    Session session;
    session.useWindow = false;
    std::ostringstream out;
    std::string error;
    CHECK(runScript(session, "open " + path + "; info; text", out, &error));
    CHECK(contains(out.str(), "encrypted RC4 with a 40-bit key; opened without a password\n"));
    CHECK(contains(out.str(), std::string("title     ") + kTitle + "\n"));
    CHECK(contains(out.str(), "Locked page 1\n"));
    std::remove(path.c_str());
}
