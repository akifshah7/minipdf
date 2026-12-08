#include "deflate.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <queue>
#include <vector>

#include "base/inflate.h"

namespace pdfwriter {

namespace {

const int kMinMatch = 3, kMaxMatch = 258;
const int kWindow = 32768;
const int kHashBits = 15;
const int kMaxChain = 64;           // earlier positions tried for each match
const size_t kBlockTokens = 32768;  // literals and matches in one block

const uint16_t kLengthBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                  31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const uint8_t kLengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const uint16_t kDistBase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
const uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

int lengthSymbol(int length) {
    int s = 28;
    while (kLengthBase[s] > length) --s;
    return s;
}

int distanceSymbol(int distance) {
    int s = 29;
    while (kDistBase[s] > distance) --s;
    return s;
}

// A literal byte, or a copy of `length` bytes from `distance` back.
struct Token {
    uint16_t length = 0;    // 0 for a literal
    uint16_t distance = 0;  // or the literal byte
};

class BitWriter {
public:
    explicit BitWriter(std::string& out) : out_(out) {}
    void put(uint32_t value, int bits) {
        buffer_ |= static_cast<uint64_t>(value) << count_;
        count_ += bits;
        while (count_ >= 8) {
            out_ += static_cast<char>(buffer_ & 0xFF);
            buffer_ >>= 8;
            count_ -= 8;
        }
    }
    void toByte() {
        if (count_ > 0) put(0, 8 - count_);
    }

private:
    std::string& out_;
    uint64_t buffer_ = 0;
    int count_ = 0;
};

// A Huffman code for writing: each symbol's length and its bits, already in
// the order the stream wants them.
struct Code {
    std::vector<uint8_t> length;
    std::vector<uint16_t> bits;
};

// Code lengths for the given symbol counts, none longer than `maxBits`, using
// every bit pattern (which decoders insist on).
std::vector<uint8_t> codeLengths(std::vector<uint32_t> counts, int maxBits) {
    const size_t n = counts.size();
    // A code needs two symbols to have anything to tell apart.
    size_t used = 0;
    for (uint32_t c : counts) used += c > 0 ? 1 : 0;
    for (size_t s = 0; used < 2 && s < n; ++s) {
        if (counts[s] == 0) {
            counts[s] = 1;
            ++used;
        }
    }

    // The plain Huffman construction: join the two rarest until one is left.
    struct Node {
        uint64_t weight;
        int index;
    };
    auto rarer = [](const Node& a, const Node& b) { return a.weight != b.weight ? a.weight > b.weight : a.index > b.index; };
    std::priority_queue<Node, std::vector<Node>, decltype(rarer)> queue(rarer);
    std::vector<int> parent(2 * n, -1);
    for (size_t s = 0; s < n; ++s) {
        if (counts[s] > 0) queue.push({counts[s], static_cast<int>(s)});
    }
    int next = static_cast<int>(n);
    while (queue.size() > 1) {
        const Node a = queue.top();
        queue.pop();
        const Node b = queue.top();
        queue.pop();
        parent[static_cast<size_t>(a.index)] = parent[static_cast<size_t>(b.index)] = next;
        queue.push({a.weight + b.weight, next++});
    }
    std::vector<uint8_t> length(n, 0);
    for (size_t s = 0; s < n; ++s) {
        if (counts[s] == 0) continue;
        int depth = 0;
        for (int at = static_cast<int>(s); parent[static_cast<size_t>(at)] >= 0; at = parent[static_cast<size_t>(at)]) ++depth;
        length[s] = static_cast<uint8_t>(std::min(depth, maxBits));
    }

    // Cutting long codes down to maxBits claims more bit patterns than there
    // are. `claimed` counts them in units of the longest code; lengthen the
    // rarest symbols until the code fits, then hand back what is left over.
    const int64_t all = int64_t(1) << maxBits;
    int64_t claimed = 0;
    for (size_t s = 0; s < n; ++s) {
        if (length[s]) claimed += int64_t(1) << (maxBits - length[s]);
    }
    std::vector<size_t> byCount;
    for (size_t s = 0; s < n; ++s) {
        if (length[s]) byCount.push_back(s);
    }
    std::sort(byCount.begin(), byCount.end(), [&](size_t a, size_t b) { return counts[a] < counts[b]; });
    while (claimed > all) {
        // The rarest symbol among those with the longest code that can still grow.
        size_t pick = n;
        for (size_t s : byCount) {
            if (length[s] < maxBits && (pick == n || length[s] > length[pick])) pick = s;
        }
        claimed -= int64_t(1) << (maxBits - length[pick] - 1);
        ++length[pick];
    }
    while (claimed < all) {
        // The most common symbol whose code can be shortened without claiming too much.
        size_t pick = n;
        for (auto it = byCount.rbegin(); it != byCount.rend(); ++it) {
            const int64_t gain = int64_t(1) << (maxBits - length[*it]);
            if (length[*it] > 1 && gain <= all - claimed && (pick == n || length[*it] > length[pick])) pick = *it;
        }
        claimed += int64_t(1) << (maxBits - length[pick]);
        --length[pick];
    }
    return length;
}

Code makeCode(const std::vector<uint8_t>& length) {
    Code code;
    code.length = length;
    code.bits.assign(length.size(), 0);
    uint32_t count[16] = {0}, next[16] = {0};
    for (uint8_t l : length) ++count[l];
    count[0] = 0;
    uint32_t c = 0;
    for (int bits = 1; bits <= 15; ++bits) {
        c = (c + count[bits - 1]) << 1;
        next[bits] = c;
    }
    for (size_t s = 0; s < length.size(); ++s) {
        const int l = length[s];
        if (l == 0) continue;
        const uint32_t value = next[l]++;
        // Codes go into the stream first bit first, everything else last bit first.
        uint32_t reversed = 0;
        for (int b = 0; b < l; ++b) reversed |= ((value >> b) & 1) << (l - 1 - b);
        code.bits[s] = static_cast<uint16_t>(reversed);
    }
    return code;
}

const Code& fixedLiterals() {
    static const Code code = [] {
        std::vector<uint8_t> length(288);
        for (int i = 0; i < 288; ++i) length[static_cast<size_t>(i)] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        return makeCode(length);
    }();
    return code;
}

const Code& fixedDistances() {
    static const Code code = makeCode(std::vector<uint8_t>(30, 5));
    return code;
}

// Finds the copies: for each position, the longest stretch that already
// occurred within the last 32768 bytes.
std::vector<Token> findMatches(const uint8_t* data, size_t size) {
    std::vector<Token> tokens;
    tokens.reserve(size / 2 + 16);
    std::vector<int64_t> head(size_t(1) << kHashBits, -1);
    std::vector<int64_t> previous(kWindow, -1);
    auto hash = [&](size_t at) {
        const uint32_t v = (static_cast<uint32_t>(data[at]) << 16) | (static_cast<uint32_t>(data[at + 1]) << 8) | data[at + 2];
        return (v * 2654435761u) >> (32 - kHashBits);
    };
    auto insert = [&](size_t at) {
        if (at + kMinMatch > size) return;
        const uint32_t h = hash(at);
        previous[at % kWindow] = head[h];
        head[h] = static_cast<int64_t>(at);
    };
    auto longest = [&](size_t at, int& distance) {
        int best = 0;
        if (at + kMinMatch > size) return 0;
        const int limit = static_cast<int>(std::min<size_t>(kMaxMatch, size - at));
        int64_t candidate = head[hash(at)];
        for (int tries = 0; tries < kMaxChain && candidate >= 0 && at - static_cast<size_t>(candidate) <= kWindow; ++tries) {
            const uint8_t* a = data + at;
            const uint8_t* b = data + candidate;
            int length = 0;
            while (length < limit && a[length] == b[length]) ++length;
            if (length > best) {
                best = length;
                distance = static_cast<int>(at - static_cast<size_t>(candidate));
                if (length == limit) break;
            }
            const int64_t before = previous[static_cast<size_t>(candidate) % kWindow];
            if (before >= candidate) break;  // the slot has been reused by a newer position
            candidate = before;
        }
        return best >= kMinMatch ? best : 0;
    };

    size_t at = 0;
    while (at < size) {
        int distance = 0;
        int length = longest(at, distance);
        if (length > 0 && length < kMaxMatch && at + 1 < size) {
            // A longer copy starting one byte later is worth a literal now.
            insert(at);
            int laterDistance = 0;
            const int later = longest(at + 1, laterDistance);
            if (later > length) {
                tokens.push_back({0, data[at]});
                ++at;
                continue;
            }
            tokens.push_back({static_cast<uint16_t>(length), static_cast<uint16_t>(distance)});
            for (size_t i = at + 1; i < at + static_cast<size_t>(length); ++i) insert(i);
            at += static_cast<size_t>(length);
            continue;
        }
        if (length > 0) {
            tokens.push_back({static_cast<uint16_t>(length), static_cast<uint16_t>(distance)});
            for (size_t i = at; i < at + static_cast<size_t>(length); ++i) insert(i);
            at += static_cast<size_t>(length);
        } else {
            tokens.push_back({0, data[at]});
            insert(at);
            ++at;
        }
    }
    return tokens;
}

// The code lengths of a dynamic block's two codes, as the run-length symbols
// the block's header uses: 0-15 a length, 16 the last one 3-6 more times,
// 17 and 18 runs of zeros.
struct LengthRun {
    uint8_t symbol;
    uint8_t extra;
};

std::vector<LengthRun> runLengths(const std::vector<uint8_t>& lengths) {
    std::vector<LengthRun> out;
    for (size_t i = 0; i < lengths.size();) {
        size_t run = 1;
        while (i + run < lengths.size() && lengths[i + run] == lengths[i]) ++run;
        size_t left = run;
        if (lengths[i] == 0) {
            while (left >= 11) {
                const size_t n = std::min<size_t>(left, 138);
                out.push_back({18, static_cast<uint8_t>(n - 11)});
                left -= n;
            }
            if (left >= 3) {
                out.push_back({17, static_cast<uint8_t>(left - 3)});
                left = 0;
            }
        } else {
            out.push_back({lengths[i], 0});
            --left;
            while (left >= 3) {
                const size_t n = std::min<size_t>(left, 6);
                out.push_back({16, static_cast<uint8_t>(n - 3)});
                left -= n;
            }
        }
        for (; left > 0; --left) out.push_back({lengths[i], 0});
        i += run;
    }
    return out;
}

const uint8_t kLengthOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

uint64_t tokenBits(const Token* tokens, size_t count, const Code& literals, const Code& distances) {
    uint64_t bits = literals.length[256];
    for (size_t i = 0; i < count; ++i) {
        const Token& t = tokens[i];
        if (t.length == 0) {
            bits += literals.length[t.distance];
        } else {
            const int ls = lengthSymbol(t.length), ds = distanceSymbol(t.distance);
            bits += literals.length[static_cast<size_t>(257 + ls)] + kLengthExtra[ls] + distances.length[static_cast<size_t>(ds)] + kDistExtra[ds];
        }
    }
    return bits;
}

void writeTokens(BitWriter& w, const Token* tokens, size_t count, const Code& literals, const Code& distances) {
    for (size_t i = 0; i < count; ++i) {
        const Token& t = tokens[i];
        if (t.length == 0) {
            w.put(literals.bits[t.distance], literals.length[t.distance]);
            continue;
        }
        const int ls = lengthSymbol(t.length), ds = distanceSymbol(t.distance);
        w.put(literals.bits[static_cast<size_t>(257 + ls)], literals.length[static_cast<size_t>(257 + ls)]);
        w.put(static_cast<uint32_t>(t.length - kLengthBase[ls]), kLengthExtra[ls]);
        w.put(distances.bits[static_cast<size_t>(ds)], distances.length[static_cast<size_t>(ds)]);
        w.put(static_cast<uint32_t>(t.distance - kDistBase[ds]), kDistExtra[ds]);
    }
    w.put(literals.bits[256], literals.length[256]);
}

}  // namespace

std::string deflate(const std::string& input, DeflateBlocks blocks) {
    const uint8_t* data = reinterpret_cast<const uint8_t*>(input.data());
    const size_t size = input.size();
    std::string out;
    out += static_cast<char>(0x78);  // deflate, 32K window
    out += static_cast<char>(0x9C);  // makes the two bytes a multiple of 31
    BitWriter w(out);

    const std::vector<Token> tokens = blocks == DeflateBlocks::Stored ? std::vector<Token>() : findMatches(data, size);
    size_t tokenAt = 0, byteAt = 0;
    do {
        // One block: a stretch of tokens and the bytes they stand for.
        size_t count, bytes = 0;
        if (blocks == DeflateBlocks::Stored) {
            count = 0;
            bytes = std::min<size_t>(size - byteAt, 65535);
        } else {
            count = std::min(tokens.size() - tokenAt, kBlockTokens);
            for (size_t i = 0; i < count; ++i) bytes += tokens[tokenAt + i].length ? tokens[tokenAt + i].length : 1;
        }
        const Token* first = tokens.data() + tokenAt;
        const bool last = byteAt + bytes == size;

        // The block's own codes, from how often each symbol occurs in it.
        std::vector<uint32_t> literalCounts(286, 0), distanceCounts(30, 0);
        literalCounts[256] = 1;
        for (size_t i = 0; i < count; ++i) {
            if (first[i].length == 0) {
                ++literalCounts[first[i].distance];
            } else {
                ++literalCounts[static_cast<size_t>(257 + lengthSymbol(first[i].length))];
                ++distanceCounts[static_cast<size_t>(distanceSymbol(first[i].distance))];
            }
        }
        const Code literals = makeCode(codeLengths(literalCounts, 15));
        const Code distances = makeCode(codeLengths(distanceCounts, 15));
        size_t literalCount = 286, distanceCount = 30;
        while (literalCount > 257 && literals.length[literalCount - 1] == 0) --literalCount;
        while (distanceCount > 1 && distances.length[distanceCount - 1] == 0) --distanceCount;
        std::vector<uint8_t> both(literals.length.begin(), literals.length.begin() + static_cast<long>(literalCount));
        both.insert(both.end(), distances.length.begin(), distances.length.begin() + static_cast<long>(distanceCount));
        const std::vector<LengthRun> runs = runLengths(both);
        std::vector<uint32_t> runCounts(19, 0);
        for (const LengthRun& r : runs) ++runCounts[r.symbol];
        const Code lengthCode = makeCode(codeLengths(runCounts, 7));
        size_t lengthCodeCount = 19;
        while (lengthCodeCount > 4 && lengthCode.length[kLengthOrder[lengthCodeCount - 1]] == 0) --lengthCodeCount;

        uint64_t dynamicBits = 3 + 14 + 3 * lengthCodeCount + tokenBits(first, count, literals, distances);
        for (const LengthRun& r : runs) {
            dynamicBits += lengthCode.length[r.symbol] + (r.symbol == 16 ? 2 : r.symbol == 17 ? 3 : r.symbol == 18 ? 7 : 0);
        }
        const uint64_t fixedBits = 3 + tokenBits(first, count, fixedLiterals(), fixedDistances());
        const uint64_t storedBits = (bytes + 5 * (bytes / 65535 + 1)) * 8;

        DeflateBlocks kind = blocks;
        if (kind == DeflateBlocks::Best) {
            kind = storedBits <= fixedBits && storedBits <= dynamicBits ? DeflateBlocks::Stored
                 : fixedBits <= dynamicBits ? DeflateBlocks::Fixed : DeflateBlocks::Dynamic;
        }

        if (kind == DeflateBlocks::Stored) {
            // A stored block holds at most 65535 bytes.
            size_t left = bytes, at = byteAt;
            do {
                const size_t n = std::min<size_t>(left, 65535);
                w.put(last && n == left ? 1 : 0, 1);
                w.put(0, 2);
                w.toByte();
                w.put(static_cast<uint32_t>(n), 16);
                w.put(static_cast<uint32_t>(n ^ 0xFFFF), 16);
                out.append(input, at, n);
                at += n;
                left -= n;
            } while (left > 0);
        } else if (kind == DeflateBlocks::Fixed) {
            w.put(last ? 1 : 0, 1);
            w.put(1, 2);
            writeTokens(w, first, count, fixedLiterals(), fixedDistances());
        } else {
            w.put(last ? 1 : 0, 1);
            w.put(2, 2);
            w.put(static_cast<uint32_t>(literalCount - 257), 5);
            w.put(static_cast<uint32_t>(distanceCount - 1), 5);
            w.put(static_cast<uint32_t>(lengthCodeCount - 4), 4);
            for (size_t i = 0; i < lengthCodeCount; ++i) w.put(lengthCode.length[kLengthOrder[i]], 3);
            for (const LengthRun& r : runs) {
                w.put(lengthCode.bits[r.symbol], lengthCode.length[r.symbol]);
                if (r.symbol == 16) w.put(r.extra, 2);
                else if (r.symbol == 17) w.put(r.extra, 3);
                else if (r.symbol == 18) w.put(r.extra, 7);
            }
            writeTokens(w, first, count, literals, distances);
        }
        tokenAt += count;
        byteAt += bytes;
    } while (byteAt < size);
    w.toByte();

    const uint32_t check = minipdf::adler32(data, size);
    for (int shift = 24; shift >= 0; shift -= 8) out += static_cast<char>(check >> shift);
    return out;
}

}  // namespace pdfwriter
