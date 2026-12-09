#include "font/truetype.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

#include "font/glyphnames.h"

namespace minipdf::font {

namespace {

#include "font/macglyphs_data.inc"

// A glyph may be put together from glyphs that are put together from
// glyphs. Fonts go two or three deep; a font that goes round in a circle
// would never end.
const int kMaxDepth = 16;
// How many parts one glyph may have in all, and how many points. The font
// format counts both in 16 bits, so a sound font stays below these.
const int kMaxComponents = 4096;
const size_t kMaxPoints = 1u << 17;

// Big-endian numbers anywhere in a piece of the font; 0 beyond its end.
uint8_t u8At(std::string_view d, size_t pos) { return pos < d.size() ? static_cast<uint8_t>(d[pos]) : 0; }
uint16_t u16At(std::string_view d, size_t pos) {
    if (pos > d.size() || d.size() - pos < 2) return 0;
    return static_cast<uint16_t>((static_cast<uint8_t>(d[pos]) << 8) | static_cast<uint8_t>(d[pos + 1]));
}
int16_t i16At(std::string_view d, size_t pos) { return static_cast<int16_t>(u16At(d, pos)); }
uint32_t u32At(std::string_view d, size_t pos) {
    if (pos > d.size() || d.size() - pos < 4) return 0;
    return (static_cast<uint32_t>(u16At(d, pos)) << 16) | u16At(d, pos + 2);
}

// The same, one after another. Reading beyond the end gives 0 and is
// remembered, so that a caller can read a whole structure and ask once.
class Reader {
public:
    explicit Reader(std::string_view data) : data_(data) {}
    bool ok() const { return ok_; }
    uint8_t u8() { return need(1) ? u8At(data_, (pos_ += 1) - 1) : 0; }
    int8_t i8() { return static_cast<int8_t>(u8()); }
    uint16_t u16() { return need(2) ? u16At(data_, (pos_ += 2) - 2) : 0; }
    int16_t i16() { return static_cast<int16_t>(u16()); }
    void skip(size_t n) {
        if (need(n)) pos_ += n;
    }

private:
    bool need(size_t n) {
        if (data_.size() - pos_ < n) ok_ = false;
        return ok_;
    }
    std::string_view data_;
    size_t pos_ = 0;
    bool ok_ = true;
};

bool fail(std::string* why, const std::string& reason) {
    if (why) *why = reason;
    return false;
}

std::string tagText(std::string_view four) {
    std::string out(four);
    for (char& c : out) {
        if (c < 32 || c > 126) c = '?';
    }
    return out;
}

Point between(Point a, Point b) { return {(a.x + b.x) / 2, (a.y + b.y) / 2}; }

// One contour as the outline has it. A point on the curve ends a straight
// piece or a curve; a point off it is the control point of a curve, and
// between two of those in a row there is a point on the curve that the font
// leaves out, half way from one to the other.
void addContour(Outline& outline, const Point* at, const uint8_t* onCurve, int count) {
    // One point alone has no shape: fonts use such contours as marks to
    // fit parts together by.
    if (count < 2) return;
    int first = 0;
    while (first < count && !onCurve[first]) ++first;
    const bool noneOn = first == count;
    if (noneOn) first = 0;
    const Point start = noneOn ? between(at[count - 1], at[0]) : at[first];
    outline.moveTo(start);
    Point control;
    bool haveControl = false;
    // With no point on the curve, the walk starts between the last and the
    // first point and takes every point; else it starts at a point on the
    // curve and takes the others in turn.
    for (int k = noneOn ? 0 : 1; k < count; ++k) {
        const int i = (first + k) % count;
        if (onCurve[i]) {
            if (haveControl) outline.quadTo(control, at[i]);
            else outline.lineTo(at[i]);
            haveControl = false;
        } else {
            if (haveControl) outline.quadTo(control, between(control, at[i]));
            control = at[i];
            haveControl = true;
        }
    }
    // Back to the start: a curve when a control point is left over; a
    // straight piece is what closing the contour draws.
    if (haveControl) outline.quadTo(control, start);
    outline.close();
}

}  // namespace

std::shared_ptr<const TrueType> TrueType::read(std::string data, std::string* why) {
    std::shared_ptr<TrueType> font(new TrueType());
    font->data_ = std::move(data);
    if (!font->open(why)) return nullptr;
    static std::atomic<uint32_t> last{0};
    do {
        font->id_ = ++last;
    } while (font->id_ == 0);
    return font;
}

const TrueType::Table* TrueType::table(std::string_view tag) const {
    for (const Table& t : tables_) {
        if (t.tag == tag) return &t;
    }
    return nullptr;
}

std::string_view TrueType::tableData(std::string_view tag) const {
    const Table* t = table(tag);
    return t && t->present > 0 ? std::string_view(data_).substr(t->offset, t->present) : std::string_view();
}

bool TrueType::open(std::string* why) {
    const std::string_view data = data_;
    if (data.size() < 12) return fail(why, "it is too short to be a font (" + std::to_string(data.size()) + " bytes)");

    // A collection holds several fonts that share tables: each has its own
    // directory, and the offsets in it count from the start of the file.
    size_t directory = 0;
    if (data.substr(0, 4) == "ttcf") {
        const uint32_t fonts = u32At(data, 8);
        directory = u32At(data, 12);
        if (fonts == 0 || directory > data.size() || data.size() - directory < 12) {
            return fail(why, "it is a font collection with no font in it");
        }
        if (fonts > 1) {
            problems_.push_back("it is a collection of " + std::to_string(fonts) + " fonts: the first is used");
        }
    }
    const uint32_t kind = u32At(data, directory);
    const bool openType = data.substr(directory, 4) == "OTTO";
    if (kind != 0x00010000 && data.substr(directory, 4) != "true" && !openType) {
        return fail(why, "it does not start as a TrueType font does");
    }

    const int listed = u16At(data, directory + 4);
    for (int i = 0; i < listed; ++i) {
        const size_t record = directory + 12 + 16 * static_cast<size_t>(i);
        if (data.size() - record < 16 || record > data.size()) {
            problems_.push_back("its list of tables is cut short: " + std::to_string(i) + " of " + std::to_string(listed) +
                                " are there");
            break;
        }
        Table t;
        t.tag = data.substr(record, 4);
        t.checksum = u32At(data, record + 4);
        t.offset = u32At(data, record + 8);
        t.length = u32At(data, record + 12);
        if (table(t.tag)) continue;   // listed twice: the first one counts
        t.present = t.offset >= data.size() ? 0 : static_cast<uint32_t>(std::min<size_t>(t.length, data.size() - t.offset));
        if (t.present < t.length) {
            problems_.push_back("its table '" + tagText(t.tag) + "' is cut short: " + std::to_string(t.present) + " of " +
                                std::to_string(t.length) + " bytes are there");
        }
        tables_.push_back(std::move(t));
    }
    if (tables_.empty()) return fail(why, "it has no tables");

    // The outlines are in glyf, and loca says where in glyf each glyph is.
    if (!table("glyf")) {
        if (table("CFF ") || table("CFF2")) return fail(why, "its outlines are in the CFF format, which is not read yet");
        return fail(why, "it has no glyf table, which holds the outlines");
    }
    if (!table("loca")) return fail(why, "it has no loca table, which says where each glyph is");
    const std::string_view head = tableData("head");
    if (head.size() < 54) return fail(why, table("head") ? "its head table is cut short" : "it has no head table");
    unitsPerEm_ = u16At(head, 18);
    if (unitsPerEm_ == 0) return fail(why, "its head table gives the em a size of 0");
    box_ = {static_cast<double>(i16At(head, 36)), static_cast<double>(i16At(head, 38)),
            static_cast<double>(i16At(head, 40)), static_cast<double>(i16At(head, 42))};
    const int locaFormat = i16At(head, 50);
    longOffsets_ = locaFormat != 0;
    if (locaFormat != 0 && locaFormat != 1) {
        problems_.push_back("its head table names a loca format " + std::to_string(locaFormat) +
                            ", which does not exist: the table is read as the long format");
    }

    const size_t places = tableData("loca").size() / (longOffsets_ ? 4 : 2);
    if (places < 2) return fail(why, "its loca table has no glyph in it");
    const std::string_view maxp = tableData("maxp");
    if (maxp.size() >= 6) {
        glyphCount_ = u16At(maxp, 4);
    } else {
        glyphCount_ = static_cast<int>(std::min<size_t>(places - 1, 65535));
        problems_.push_back(std::string(table("maxp") ? "its maxp table is cut short" : "it has no maxp table") +
                            ": the number of glyphs is taken from the loca table");
    }
    if (static_cast<size_t>(glyphCount_) + 1 > places) {
        problems_.push_back("its loca table has the places of only " + std::to_string(places - 1) + " of its " +
                            std::to_string(glyphCount_) + " glyphs");
        glyphCount_ = static_cast<int>(places - 1);
    }
    if (glyphCount_ == 0) return fail(why, "it has no glyphs");

    const std::string_view hhea = tableData("hhea");
    if (hhea.size() >= 36) {
        ascent_ = i16At(hhea, 4);
        descent_ = i16At(hhea, 6);
        advances_ = static_cast<int>(std::min<size_t>(u16At(hhea, 34), tableData("hmtx").size() / 4));
    }
    if (advances_ == 0) problems_.push_back("it has no usable hhea and hmtx tables: its glyphs have no widths of their own");

    readCodeMaps();
    readGlyphNames();
    return true;
}

int TrueType::advance(int glyph) const {
    if (advances_ == 0 || glyph < 0 || glyph >= glyphCount_) return 0;
    // The glyphs after the last one with an advance of its own have that one's.
    return u16At(tableData("hmtx"), 4 * static_cast<size_t>(std::min(glyph, advances_ - 1)));
}

int TrueType::leftSideBearing(int glyph) const {
    if (advances_ == 0 || glyph < 0 || glyph >= glyphCount_) return 0;
    const std::string_view hmtx = tableData("hmtx");
    if (glyph < advances_) return i16At(hmtx, 4 * static_cast<size_t>(glyph) + 2);
    return i16At(hmtx, 4 * static_cast<size_t>(advances_) + 2 * static_cast<size_t>(glyph - advances_));
}

bool TrueType::glyphData(int index, std::string_view& data, std::string* why) const {
    data = {};
    if (index < 0 || index >= glyphCount_) {
        return fail(why, "the font has no such glyph (it has " + std::to_string(glyphCount_) + ")");
    }
    const std::string_view loca = tableData("loca"), glyf = tableData("glyf");
    const size_t i = static_cast<size_t>(index);
    const size_t from = longOffsets_ ? u32At(loca, 4 * i) : 2 * static_cast<size_t>(u16At(loca, 2 * i));
    const size_t to = longOffsets_ ? u32At(loca, 4 * i + 4) : 2 * static_cast<size_t>(u16At(loca, 2 * i + 2));
    if (to < from) return fail(why, "the loca table has its end before its start");
    if (to == from) return true;   // a glyph without a shape
    if (from >= glyf.size()) return fail(why, "the loca table puts it beyond the end of the glyf table");
    // An end beyond the table is let pass: whether the glyph is all there
    // shows when it is read.
    data = glyf.substr(from, std::min(to, glyf.size()) - from);
    return true;
}

bool TrueType::readPoints(int index, int depth, Budget& budget, Points& out, Glyph* top, std::string* why) const {
    std::string_view data;
    if (!glyphData(index, data, why)) return false;
    if (data.empty()) return true;
    if (data.size() < 10) return fail(why, "its data is cut short");
    const int contours = i16At(data, 0);
    if (top) {
        top->box = {static_cast<double>(i16At(data, 2)), static_cast<double>(i16At(data, 4)),
                    static_cast<double>(i16At(data, 6)), static_cast<double>(i16At(data, 8))};
    }
    // A negative number of contours marks a glyph put together from others.
    if (contours >= 0) return readSimple(data.substr(10), contours, out, why);
    return readComposite(data.substr(10), depth, budget, out, top, why);
}

bool TrueType::readSimple(std::string_view data, int contours, Points& out, std::string* why) const {
    if (contours == 0) return true;
    Reader r(data);
    const size_t base = out.at.size();
    int last = -1;
    for (int i = 0; i < contours; ++i) {
        const int end = r.u16();
        if (!r.ok()) return fail(why, "its data is cut short");
        if (end <= last) return fail(why, "the ends of its contours are not in order");
        out.contourEnds.push_back(static_cast<int>(base) + end);
        last = end;
    }
    const size_t count = static_cast<size_t>(last) + 1;
    if (base + count > kMaxPoints) {
        return fail(why, "it has more points than a glyph can have (" + std::to_string(kMaxPoints) + " at most)");
    }
    r.skip(r.u16());   // the instructions that fit the glyph to a pixel grid

    // A flag for each point. Bit 3 says the next byte is how many more
    // points have the same flag.
    std::vector<uint8_t> flags(count);
    for (size_t i = 0; i < count;) {
        const uint8_t flag = r.u8();
        flags[i++] = flag;
        if (flag & 0x08) {
            const size_t repeat = r.u8();
            if (repeat > count - i) return fail(why, "its flags go on after its last point");
            std::fill_n(flags.begin() + static_cast<std::ptrdiff_t>(i), repeat, flag);
            i += repeat;
        }
        if (!r.ok()) return fail(why, "its data is cut short");
    }
    // Then all the x coordinates and all the y coordinates, each as the
    // step from the point before: a byte with its sign in the flag, two
    // bytes, or nothing when the step is zero.
    out.at.resize(base + count);
    for (int axis = 0; axis < 2; ++axis) {
        const uint8_t isByte = axis == 0 ? 0x02 : 0x04, sameOrPositive = axis == 0 ? 0x10 : 0x20;
        int value = 0;
        for (size_t i = 0; i < count; ++i) {
            if (flags[i] & isByte) {
                const int step = r.u8();
                value += (flags[i] & sameOrPositive) ? step : -step;
            } else if (!(flags[i] & sameOrPositive)) {
                value += r.i16();
            }
            (axis == 0 ? out.at[base + i].x : out.at[base + i].y) = value;
        }
    }
    if (!r.ok()) {
        out.at.resize(base);
        return fail(why, "its data is cut short");
    }
    for (size_t i = 0; i < count; ++i) out.onCurve.push_back(flags[i] & 0x01);
    return true;
}

bool TrueType::readComposite(std::string_view data, int depth, Budget& budget, Points& out, Glyph* top,
                             std::string* why) const {
    // The bits of a part's flags.
    const int kWords = 0x0001, kOffsets = 0x0002, kScale = 0x0008, kMore = 0x0020, kTwoScales = 0x0040, kMatrix = 0x0080,
              kScaledOffset = 0x0800, kUnscaledOffset = 0x1000;
    Reader r(data);
    for (;;) {
        const int flags = r.u16();
        const int part = r.u16();
        // Two numbers: how far the part is moved, or a point of the glyph
        // so far and a point of the part that are to lie on each other.
        int first, second;
        if (flags & kOffsets) {
            first = (flags & kWords) ? r.i16() : r.i8();
            second = (flags & kWords) ? r.i16() : r.i8();
        } else {
            first = (flags & kWords) ? r.u16() : r.u8();
            second = (flags & kWords) ? r.u16() : r.u8();
        }
        // x' = xx x + xy y, y' = yx x + yy y, as fractions of 16384.
        double xx = 1, yx = 0, xy = 0, yy = 1;
        if (flags & kScale) {
            xx = yy = r.i16() / 16384.0;
        } else if (flags & kTwoScales) {
            xx = r.i16() / 16384.0;
            yy = r.i16() / 16384.0;
        } else if (flags & kMatrix) {
            xx = r.i16() / 16384.0;
            yx = r.i16() / 16384.0;
            xy = r.i16() / 16384.0;
            yy = r.i16() / 16384.0;
        }
        if (!r.ok()) return fail(why, "its list of parts is cut short");
        if (++budget.components > kMaxComponents) {
            return fail(why, "it is put together from more than " + std::to_string(kMaxComponents) + " parts");
        }
        if (depth >= kMaxDepth) {
            return fail(why, "its parts are made of parts more than " + std::to_string(kMaxDepth) + " deep");
        }
        if (top) top->components.push_back(part);
        if (part >= glyphCount_) {
            return fail(why, "it names glyph " + std::to_string(part) + " as a part, and the font has only " +
                                 std::to_string(glyphCount_) + (glyphCount_ == 1 ? " glyph" : " glyphs"));
        }

        Points piece;
        std::string inner;
        if (!readPoints(part, depth + 1, budget, piece, nullptr, &inner)) {
            return fail(why, "its part, glyph " + std::to_string(part) + ", cannot be read: " + inner);
        }
        for (Point& p : piece.at) p = {xx * p.x + xy * p.y, yx * p.x + yy * p.y};
        double dx, dy;
        if (flags & kOffsets) {
            dx = first;
            dy = second;
            // Apple's fonts scale the offset with the part, Microsoft's do
            // not, and a flag says which is meant. Scaled, it is rounded
            // to whole units again, as FreeType has it.
            if ((flags & kScaledOffset) && !(flags & kUnscaledOffset)) {
                dx = std::round(dx * std::hypot(xx, xy));
                dy = std::round(dy * std::hypot(yy, yx));
            }
        } else {
            if (static_cast<size_t>(first) >= out.at.size() || static_cast<size_t>(second) >= piece.at.size()) {
                return fail(why, "its part, glyph " + std::to_string(part) + ", is fitted to a point that is not there");
            }
            dx = out.at[static_cast<size_t>(first)].x - piece.at[static_cast<size_t>(second)].x;
            dy = out.at[static_cast<size_t>(first)].y - piece.at[static_cast<size_t>(second)].y;
        }
        if (out.at.size() + piece.at.size() > kMaxPoints) {
            return fail(why, "it has more points than a glyph can have (" + std::to_string(kMaxPoints) + " at most)");
        }
        const int base = static_cast<int>(out.at.size());
        for (const Point& p : piece.at) out.at.push_back({p.x + dx, p.y + dy});
        out.onCurve.insert(out.onCurve.end(), piece.onCurve.begin(), piece.onCurve.end());
        for (int end : piece.contourEnds) out.contourEnds.push_back(base + end);

        if (!(flags & kMore)) return true;
    }
}

bool TrueType::glyph(int index, Glyph& out, std::string* why) const {
    out = Glyph();
    Points points;
    Budget budget;
    if (!readPoints(index, 0, budget, points, &out, why)) {
        out = Glyph();
        return false;
    }
    out.points = static_cast<int>(points.at.size());
    out.contours = static_cast<int>(points.contourEnds.size());
    int start = 0;
    for (int end : points.contourEnds) {
        addContour(out.outline, points.at.data() + start, points.onCurve.data() + start, end + 1 - start);
        start = end + 1;
    }
    return true;
}

void TrueType::readCodeMaps() {
    const std::string_view cmap = tableData("cmap");
    if (cmap.size() < 4) return;
    const int listed = u16At(cmap, 2);
    for (int i = 0; i < listed; ++i) {
        const size_t record = 4 + 8 * static_cast<size_t>(i);
        if (cmap.size() - 4 < 8 * (static_cast<size_t>(i) + 1)) {
            problems_.push_back("its cmap table is cut short: " + std::to_string(i) + " of its " + std::to_string(listed) +
                                " code maps are listed");
            break;
        }
        CodeMap map;
        map.platform = u16At(cmap, record);
        map.encoding = u16At(cmap, record + 2);
        map.offset = u32At(cmap, record + 4);
        if (map.offset <= cmap.size() && cmap.size() - map.offset >= 2) {
            const size_t room = cmap.size() - map.offset;
            map.format = u16At(cmap, map.offset);
            // The part of each format that says where the rest is.
            map.readable = (map.format == 0 && room >= 262) || (map.format == 4 && room >= 16) ||
                           (map.format == 6 && room >= 10) || (map.format == 12 && room >= 16);
        }
        codeMaps_.push_back(map);
    }
}

const TrueType::CodeMap* TrueType::findCodeMap(int platform, int encoding) const {
    for (const CodeMap& map : codeMaps_) {
        if (map.platform == platform && map.encoding == encoding && map.readable) return &map;
    }
    return nullptr;
}

int TrueType::glyphFor(int platform, int encoding, uint32_t code) const {
    const CodeMap* map = findCodeMap(platform, encoding);
    if (!map) return 0;
    const std::string_view d = tableData("cmap").substr(map->offset);
    uint32_t glyph = 0;
    if (map->format == 0) {
        // A glyph for each of 256 codes.
        if (code < 256) glyph = u8At(d, 6 + code);
    } else if (map->format == 6) {
        // A glyph for each code of one stretch.
        const uint32_t first = u16At(d, 6), count = u16At(d, 8);
        if (code >= first && code - first < count) glyph = u16At(d, 10 + 2 * static_cast<size_t>(code - first));
    } else if (map->format == 4) {
        // Stretches of 16-bit codes, sorted by their last code. A stretch
        // either adds a number to the code, or points into a list of glyphs.
        if (code > 0xFFFF) return 0;
        const size_t segments = std::min<size_t>(u16At(d, 6) / 2, (d.size() - 16) / 8);
        const size_t ends = 14, starts = 16 + 2 * segments, deltas = starts + 2 * segments, ranges = deltas + 2 * segments;
        size_t lo = 0, hi = segments;
        while (lo < hi) {
            const size_t mid = (lo + hi) / 2;
            if (u16At(d, ends + 2 * mid) < code) lo = mid + 1;
            else hi = mid;
        }
        if (lo == segments) return 0;
        const uint32_t start = u16At(d, starts + 2 * lo);
        if (start > code) return 0;
        const uint32_t delta = u16At(d, deltas + 2 * lo), range = u16At(d, ranges + 2 * lo);
        if (range == 0) {
            glyph = (code + delta) & 0xFFFF;
        } else {
            // The offset counts from where it is itself written.
            glyph = u16At(d, ranges + 2 * lo + range + 2 * static_cast<size_t>(code - start));
            if (glyph != 0) glyph = (glyph + delta) & 0xFFFF;
        }
    } else if (map->format == 12) {
        // Stretches of 32-bit codes, each with the glyph of its first code.
        const size_t groups = std::min<size_t>(u32At(d, 12), (d.size() - 16) / 12);
        size_t lo = 0, hi = groups;
        while (lo < hi) {
            const size_t mid = (lo + hi) / 2;
            if (u32At(d, 16 + 12 * mid + 4) < code) lo = mid + 1;
            else hi = mid;
        }
        if (lo == groups) return 0;
        const uint32_t start = u32At(d, 16 + 12 * lo);
        if (start > code) return 0;
        const uint64_t found = static_cast<uint64_t>(u32At(d, 16 + 12 * lo + 8)) + (code - start);
        glyph = found < 65536 ? static_cast<uint32_t>(found) : 0;
    }
    return glyph < static_cast<uint32_t>(glyphCount_) ? static_cast<int>(glyph) : 0;
}

void TrueType::readGlyphNames() {
    const std::string_view post = tableData("post");
    if (post.size() < 32) return;
    const uint32_t version = u32At(post, 0);
    const size_t standard = std::size(kMacGlyphNames);
    if (version == 0x00010000) {
        // The glyphs are the 258 of the first Macintosh fonts, in that order.
        for (size_t g = 0; g < standard && g < static_cast<size_t>(glyphCount_); ++g) names_.push_back(kMacGlyphNames[g]);
    } else if (version == 0x00020000) {
        // A number for each glyph: one of those 258 names, or beyond them
        // one of the names that follow, each written after its length.
        const size_t count = std::min<size_t>(u16At(post, 32), static_cast<size_t>(glyphCount_));
        std::vector<std::string_view> own;
        for (size_t pos = 34 + 2 * static_cast<size_t>(u16At(post, 32)); pos < post.size();) {
            const size_t length = u8At(post, pos);
            if (post.size() - pos - 1 < length) break;
            own.push_back(post.substr(pos + 1, length));
            pos += 1 + length;
        }
        for (size_t g = 0; g < count; ++g) {
            const size_t number = u16At(post, 34 + 2 * g);
            if (number < standard) names_.push_back(kMacGlyphNames[number]);
            else if (number - standard < own.size()) names_.push_back(own[number - standard]);
            else names_.push_back({});
        }
    }
    for (size_t g = 0; g < names_.size(); ++g) {
        if (!names_[g].empty()) byName_.emplace(names_[g], static_cast<int>(g));
    }
}

std::string_view TrueType::glyphName(int glyph) const {
    return glyph >= 0 && static_cast<size_t>(glyph) < names_.size() ? names_[static_cast<size_t>(glyph)] : std::string_view();
}

int TrueType::glyphByName(std::string_view name) const {
    const auto found = byName_.find(name);
    if (found != byName_.end()) return found->second;
    // The same glyph goes by several names (mu and mu1, Delta and
    // increment), and the standard names are kept here as Ghostscript
    // spells them: a name that stands for the same character will do.
    const char32_t character = glyphUnicode(name);
    if (character == 0) return 0;
    std::call_once(charactersMade_, [this] {
        for (size_t g = 0; g < names_.size(); ++g) {
            // "a.sc" stands for the character of "a" but is another glyph.
            if (names_[g].empty() || names_[g].find('.') != std::string_view::npos) continue;
            const char32_t c = glyphUnicode(names_[g]);
            if (c != 0) byCharacter_.emplace(c, static_cast<int>(g));
        }
    });
    const auto same = byCharacter_.find(character);
    return same != byCharacter_.end() ? same->second : 0;
}

}  // namespace minipdf::font
