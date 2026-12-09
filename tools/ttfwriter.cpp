#include "ttfwriter.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ttfwriter {

namespace {

// Big-endian numbers, as every table has them.
struct Bytes {
    std::string s;
    void u8(unsigned v) { s += static_cast<char>(v & 0xFF); }
    void u16(unsigned v) {
        u8(v >> 8);
        u8(v);
    }
    void i16(int v) { u16(static_cast<unsigned>(v) & 0xFFFF); }
    void u32(uint32_t v) {
        u16(v >> 16);
        u16(v & 0xFFFF);
    }
    void pad(size_t multiple) {
        while (s.size() % multiple != 0) s += '\0';
    }
};

// A factor as the format stores it: in steps of 1/16384.
int fraction(double v) { return static_cast<int>(std::lround(std::clamp(v, -2.0, 32767 / 16384.0) * 16384)); }
double stored(double v) { return fraction(v) / 16384.0; }

const int kMaxDepth = 20;   // a test font may name a glyph as a part of itself

void place(const Font& font, int index, int depth, std::vector<std::vector<PlacedPoint>>& out) {
    if (index < 0 || static_cast<size_t>(index) >= font.glyphs.size() || depth > kMaxDepth) return;
    const Glyph& glyph = font.glyphs[static_cast<size_t>(index)];
    if (glyph.components.empty()) {
        for (const Contour& contour : glyph.contours) {
            std::vector<PlacedPoint> points;
            for (const Pt& p : contour) points.push_back({static_cast<double>(p.x), static_cast<double>(p.y), p.on});
            out.push_back(std::move(points));
        }
        return;
    }
    for (const Component& c : glyph.components) {
        std::vector<std::vector<PlacedPoint>> part;
        place(font, c.glyph, depth + 1, part);
        double xx = 1, yx = 0, xy = 0, yy = 1;
        if (c.transform == Component::Transform::Scale) {
            xx = yy = stored(c.xx);
        } else if (c.transform == Component::Transform::TwoScales) {
            xx = stored(c.xx);
            yy = stored(c.yy);
        } else if (c.transform == Component::Transform::Matrix) {
            xx = stored(c.xx);
            yx = stored(c.yx);
            xy = stored(c.xy);
            yy = stored(c.yy);
        }
        for (auto& contour : part) {
            for (PlacedPoint& p : contour) p = {xx * p.x + xy * p.y, yx * p.x + yy * p.y, p.on};
        }
        double dx = c.dx, dy = c.dy;
        if (c.match) {
            // Point numbers count through all contours.
            auto pointOf = [](const std::vector<std::vector<PlacedPoint>>& contours, int number, PlacedPoint& found) {
                for (const auto& contour : contours) {
                    if (number < static_cast<int>(contour.size())) {
                        found = contour[static_cast<size_t>(number)];
                        return true;
                    }
                    number -= static_cast<int>(contour.size());
                }
                return false;
            };
            PlacedPoint parent, child;
            if (!pointOf(out, c.dx, parent) || !pointOf(part, c.dy, child)) continue;
            dx = parent.x - child.x;
            dy = parent.y - child.y;
        } else if (c.scaledOffset) {
            dx = std::round(dx * std::hypot(xx, xy));
            dy = std::round(dy * std::hypot(yy, yx));
        }
        for (auto& contour : part) {
            for (PlacedPoint& p : contour) {
                p.x += dx;
                p.y += dy;
            }
            out.push_back(std::move(contour));
        }
    }
}

int depthOf(const Font& font, int index, int depth) {
    if (index < 0 || static_cast<size_t>(index) >= font.glyphs.size() || depth > kMaxDepth) return 0;
    int deepest = 0;
    for (const Component& c : font.glyphs[static_cast<size_t>(index)].components) {
        deepest = std::max(deepest, 1 + depthOf(font, c.glyph, depth + 1));
    }
    return deepest;
}

struct Box {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    int points = 0, contours = 0;
};

Box boxOf(const Font& font, int index) {
    Box box;
    bool first = true;
    for (const auto& contour : placed(font, index)) {
        ++box.contours;
        for (const PlacedPoint& p : contour) {
            ++box.points;
            const int x0 = static_cast<int>(std::floor(p.x)), x1 = static_cast<int>(std::ceil(p.x));
            const int y0 = static_cast<int>(std::floor(p.y)), y1 = static_cast<int>(std::ceil(p.y));
            if (first) box = {x0, y0, x1, y1, box.points, box.contours};
            box.x0 = std::min(box.x0, x0);
            box.y0 = std::min(box.y0, y0);
            box.x1 = std::max(box.x1, x1);
            box.y1 = std::max(box.y1, y1);
            first = false;
        }
    }
    return box;
}

// The points of a glyph without parts: the last point of each contour, the
// instructions, a flag for each point, the x steps and the y steps.
void writePoints(Bytes& out, const Glyph& glyph, bool compact) {
    int last = -1;
    for (const Contour& contour : glyph.contours) {
        last += static_cast<int>(contour.size());
        out.u16(static_cast<unsigned>(last));
    }
    out.u16(static_cast<unsigned>(glyph.instructions.size()));
    out.s += glyph.instructions;

    std::vector<uint8_t> flags;
    Bytes xs, ys;
    int x = 0, y = 0;
    for (const Contour& contour : glyph.contours) {
        for (const Pt& p : contour) {
            uint8_t flag = p.on ? 0x01 : 0x00;
            const int dx = p.x - x, dy = p.y - y;
            x = p.x;
            y = p.y;
            if (!compact) {
                xs.i16(dx);
                ys.i16(dy);
            } else {
                if (dx == 0) {
                    flag |= 0x10;
                } else if (dx >= -255 && dx <= 255) {
                    flag |= 0x02 | (dx > 0 ? 0x10 : 0);
                    xs.u8(static_cast<unsigned>(std::abs(dx)));
                } else {
                    xs.i16(dx);
                }
                if (dy == 0) {
                    flag |= 0x20;
                } else if (dy >= -255 && dy <= 255) {
                    flag |= 0x04 | (dy > 0 ? 0x20 : 0);
                    ys.u8(static_cast<unsigned>(std::abs(dy)));
                } else {
                    ys.i16(dy);
                }
            }
            flags.push_back(flag);
        }
    }
    for (size_t i = 0; i < flags.size();) {
        size_t run = 1;
        while (compact && i + run < flags.size() && flags[i + run] == flags[i] && run < 256) ++run;
        if (run > 1) {
            out.u8(flags[i] | 0x08);
            out.u8(static_cast<unsigned>(run - 1));
        } else {
            out.u8(flags[i]);
        }
        i += run;
    }
    out.s += xs.s;
    out.s += ys.s;
}

void writeParts(Bytes& out, const Glyph& glyph) {
    for (size_t i = 0; i < glyph.components.size(); ++i) {
        const Component& c = glyph.components[i];
        const bool small = c.match ? (c.dx >= 0 && c.dx <= 255 && c.dy >= 0 && c.dy <= 255)
                                   : (c.dx >= -128 && c.dx <= 127 && c.dy >= -128 && c.dy <= 127);
        const bool words = c.words || !small;
        unsigned flags = 0;
        if (words) flags |= 0x0001;
        if (!c.match) flags |= 0x0002;
        if (c.transform == Component::Transform::Scale) flags |= 0x0008;
        if (c.transform == Component::Transform::TwoScales) flags |= 0x0040;
        if (c.transform == Component::Transform::Matrix) flags |= 0x0080;
        if (i + 1 < glyph.components.size()) flags |= 0x0020;
        if (c.scaledOffset) flags |= 0x0800;
        out.u16(flags);
        out.u16(static_cast<unsigned>(c.glyph));
        if (words) {
            out.i16(c.dx);
            out.i16(c.dy);
        } else {
            out.u8(static_cast<unsigned>(c.dx));
            out.u8(static_cast<unsigned>(c.dy));
        }
        if (c.transform == Component::Transform::Scale) {
            out.i16(fraction(c.xx));
        } else if (c.transform == Component::Transform::TwoScales) {
            out.i16(fraction(c.xx));
            out.i16(fraction(c.yy));
        } else if (c.transform == Component::Transform::Matrix) {
            out.i16(fraction(c.xx));
            out.i16(fraction(c.yx));
            out.i16(fraction(c.xy));
            out.i16(fraction(c.yy));
        }
    }
}

std::string codeMap(const CodeMap& map) {
    Bytes out;
    if (map.format == 0) {
        // A byte for each of 256 codes.
        out.u16(0);
        out.u16(262);
        out.u16(0);
        for (uint32_t code = 0; code < 256; ++code) {
            const auto found = map.glyphs.find(code);
            out.u8(found != map.glyphs.end() ? static_cast<unsigned>(found->second) : 0);
        }
    } else if (map.format == 6) {
        // Two bytes for each code from the first to the last.
        const uint32_t first = map.glyphs.empty() ? 0 : map.glyphs.begin()->first;
        const uint32_t count = map.glyphs.empty() ? 0 : map.glyphs.rbegin()->first - first + 1;
        out.u16(6);
        out.u16(10 + 2 * count);
        out.u16(0);
        out.u16(first);
        out.u16(count);
        for (uint32_t code = first; code < first + count; ++code) {
            const auto found = map.glyphs.find(code);
            out.u16(found != map.glyphs.end() ? static_cast<unsigned>(found->second) : 0);
        }
    } else if (map.format == 12) {
        // Stretches of codes whose glyphs follow each other.
        struct Group {
            uint32_t first, last;
            int glyph;
        };
        std::vector<Group> groups;
        for (const auto& [code, glyph] : map.glyphs) {
            if (!groups.empty() && code == groups.back().last + 1 &&
                glyph == groups.back().glyph + static_cast<int>(code - groups.back().first)) {
                groups.back().last = code;
            } else {
                groups.push_back({code, code, glyph});
            }
        }
        out.u16(12);
        out.u16(0);
        out.u32(static_cast<uint32_t>(16 + 12 * groups.size()));
        out.u32(0);
        out.u32(static_cast<uint32_t>(groups.size()));
        for (const Group& g : groups) {
            out.u32(g.first);
            out.u32(g.last);
            out.u32(static_cast<uint32_t>(g.glyph));
        }
    } else {
        // Format 4: stretches of codes. Where the glyphs of a stretch follow
        // each other, the stretch gives the number to add to a code; where
        // they do not, it points into a list of glyphs after the stretches.
        struct Segment {
            uint32_t first, last;
            std::vector<int> glyphs;
            bool inOrder = true;
        };
        std::vector<Segment> segments;
        for (const auto& [code, glyph] : map.glyphs) {
            if (code >= 0xFFFF) continue;
            if (!segments.empty() && code == segments.back().last + 1) {
                Segment& s = segments.back();
                if (glyph != s.glyphs.back() + 1) s.inOrder = false;
                s.last = code;
                s.glyphs.push_back(glyph);
            } else {
                segments.push_back({code, code, {glyph}, true});
            }
        }
        segments.push_back({0xFFFF, 0xFFFF, {0}, true});   // the stretch that ends every such table
        const size_t count = segments.size();
        unsigned searchRange = 2, selector = 0;
        while (searchRange * 2 <= 2 * count) {
            searchRange *= 2;
            ++selector;
        }
        Bytes ends, starts, deltas, ranges, list;
        size_t listed = 0;
        for (size_t i = 0; i < count; ++i) {
            const Segment& s = segments[i];
            ends.u16(s.last);
            starts.u16(s.first);
            if (s.inOrder) {
                deltas.u16(static_cast<unsigned>(s.glyphs[0] - static_cast<int>(s.first)) & 0xFFFF);
                ranges.u16(0);
            } else {
                // The offset counts from the place it is written at.
                deltas.u16(0);
                ranges.u16(static_cast<unsigned>(2 * (count - i) + 2 * listed));
                for (int glyph : s.glyphs) list.u16(static_cast<unsigned>(glyph));
                listed += s.glyphs.size();
            }
        }
        out.u16(4);
        out.u16(static_cast<unsigned>(16 + 8 * count + list.s.size()));
        out.u16(0);
        out.u16(static_cast<unsigned>(2 * count));
        out.u16(searchRange);
        out.u16(selector);
        out.u16(static_cast<unsigned>(2 * count) - searchRange);
        out.s += ends.s;
        out.u16(0);
        out.s += starts.s + deltas.s + ranges.s + list.s;
    }
    return out.s;
}

uint32_t checksum(const std::string& data) {
    uint32_t sum = 0;
    for (size_t i = 0; i < data.size(); ++i) {
        sum += static_cast<uint32_t>(static_cast<uint8_t>(data[i])) << (8 * (3 - i % 4));
    }
    return sum;
}

}  // namespace

std::vector<std::vector<PlacedPoint>> placed(const Font& font, int glyph) {
    std::vector<std::vector<PlacedPoint>> out;
    place(font, glyph, 0, out);
    return out;
}

std::string write(const Font& font) {
    const size_t count = font.glyphs.size();
    std::map<std::string, std::string> tables;

    // glyf and loca: the glyphs one after another, and where each starts.
    Bytes glyf, loca;
    Box all;
    int maxPoints = 0, maxContours = 0, maxPartPoints = 0, maxPartContours = 0, maxParts = 0, maxDepth = 0;
    int widest = 0, minLeft = 0, minRight = 0, maxExtent = 0;
    std::vector<Box> boxes;
    for (size_t g = 0; g < count; ++g) {
        const Glyph& glyph = font.glyphs[g];
        const Box box = boxOf(font, static_cast<int>(g));
        boxes.push_back(box);
        if (font.longOffsets) loca.u32(static_cast<uint32_t>(glyf.s.size()));
        else loca.u16(static_cast<unsigned>(glyf.s.size() / 2));
        const bool composite = !glyph.components.empty();
        if (composite || !glyph.contours.empty()) {
            glyf.i16(composite ? -1 : static_cast<int>(glyph.contours.size()));
            glyf.i16(box.x0);
            glyf.i16(box.y0);
            glyf.i16(box.x1);
            glyf.i16(box.y1);
            if (composite) writeParts(glyf, glyph);
            else writePoints(glyf, glyph, font.compactPoints);
            glyf.pad(font.longOffsets ? 4 : 2);
        }
        if (composite) {
            maxPartPoints = std::max(maxPartPoints, box.points);
            maxPartContours = std::max(maxPartContours, box.contours);
            maxParts = std::max(maxParts, static_cast<int>(glyph.components.size()));
            maxDepth = std::max(maxDepth, depthOf(font, static_cast<int>(g), 0));
        } else {
            maxPoints = std::max(maxPoints, box.points);
            maxContours = std::max(maxContours, box.contours);
        }
        if (box.points > 0) {
            if (all.points == 0) all = box;
            all.x0 = std::min(all.x0, box.x0);
            all.y0 = std::min(all.y0, box.y0);
            all.x1 = std::max(all.x1, box.x1);
            all.y1 = std::max(all.y1, box.y1);
            minLeft = std::min(minLeft, box.x0);
            minRight = std::min(minRight, glyph.advance - box.x1);
            maxExtent = std::max(maxExtent, box.x1);
        }
        widest = std::max(widest, glyph.advance);
    }
    if (font.longOffsets) loca.u32(static_cast<uint32_t>(glyf.s.size()));
    else loca.u16(static_cast<unsigned>(glyf.s.size() / 2));
    tables["glyf"] = glyf.s;
    tables["loca"] = loca.s;

    Bytes head;
    head.u32(0x00010000);
    head.u32(0x00010000);          // the font's own version
    head.u32(0);                   // the checksum adjustment, filled in at the end
    head.u32(0x5F0F3CF5);
    head.u16(0x0003);
    head.u16(static_cast<unsigned>(font.unitsPerEm));
    for (int i = 0; i < 4; ++i) head.u32(0);   // created and modified
    head.i16(all.x0);
    head.i16(all.y0);
    head.i16(all.x1);
    head.i16(all.y1);
    head.u16(0);                   // style
    head.u16(8);                   // smallest readable size
    head.i16(2);
    head.i16(font.longOffsets ? 1 : 0);
    head.i16(0);
    tables["head"] = head.s;

    Bytes maxp;
    maxp.u32(0x00010000);
    maxp.u16(static_cast<unsigned>(count));
    maxp.u16(static_cast<unsigned>(maxPoints));
    maxp.u16(static_cast<unsigned>(maxContours));
    maxp.u16(static_cast<unsigned>(maxPartPoints));
    maxp.u16(static_cast<unsigned>(maxPartContours));
    maxp.u16(2);                   // zones
    for (int i = 0; i < 6; ++i) maxp.u16(0);   // what instructions need
    maxp.u16(static_cast<unsigned>(maxParts));
    maxp.u16(static_cast<unsigned>(maxDepth));
    tables["maxp"] = maxp.s;

    const size_t advances = font.advances > 0 ? std::min<size_t>(static_cast<size_t>(font.advances), count) : count;
    Bytes hhea;
    hhea.u32(0x00010000);
    hhea.i16(font.ascent);
    hhea.i16(font.descent);
    hhea.i16(0);
    hhea.u16(static_cast<unsigned>(widest));
    hhea.i16(minLeft);
    hhea.i16(minRight);
    hhea.i16(maxExtent);
    hhea.i16(1);                   // the caret is upright
    hhea.i16(0);
    for (int i = 0; i < 6; ++i) hhea.i16(0);
    hhea.u16(static_cast<unsigned>(advances));
    tables["hhea"] = hhea.s;

    Bytes hmtx;
    for (size_t g = 0; g < count; ++g) {
        if (g < advances) hmtx.u16(static_cast<unsigned>(font.glyphs[g].advance));
        hmtx.i16(boxes[g].x0);
    }
    tables["hmtx"] = hmtx.s;

    if (!font.codeMaps.empty()) {
        Bytes cmap;
        cmap.u16(0);
        cmap.u16(static_cast<unsigned>(font.codeMaps.size()));
        std::string maps;
        for (const CodeMap& map : font.codeMaps) {
            cmap.u16(static_cast<unsigned>(map.platform));
            cmap.u16(static_cast<unsigned>(map.encoding));
            cmap.u32(static_cast<uint32_t>(4 + 8 * font.codeMaps.size() + maps.size()));
            maps += codeMap(map);
            while (maps.size() % 2 != 0) maps += '\0';
        }
        tables["cmap"] = cmap.s + maps;
    }

    Bytes post;
    post.u32(font.postFormat == 1 ? 0x00010000 : font.postFormat == 2 ? 0x00020000 : 0x00030000);
    post.u32(0);                   // upright
    post.i16(-100);                // underline
    post.i16(50);
    post.u32(0);                   // not fixed-pitch
    for (int i = 0; i < 4; ++i) post.u32(0);
    if (font.postFormat == 2) {
        post.u16(static_cast<unsigned>(count));
        std::string names;
        unsigned own = 0;
        for (const Glyph& glyph : font.glyphs) {
            if (glyph.standardName >= 0) {
                post.u16(static_cast<unsigned>(glyph.standardName));
            } else {
                post.u16(258 + own++);
                const std::string name = glyph.name.substr(0, 255);
                names += static_cast<char>(name.size());
                names += name;
            }
        }
        post.s += names;
    }
    tables["post"] = post.s;

    // The names, for the Macintosh in one byte a character and for Windows
    // in two.
    const std::string full = font.family + (font.style == "Regular" ? "" : " " + font.style);
    std::string postScript = font.family + "-" + font.style;
    postScript.erase(std::remove(postScript.begin(), postScript.end(), ' '), postScript.end());
    const std::pair<int, std::string> strings[] = {{1, font.family}, {2, font.style}, {3, full + " (test font)"},
                                                   {4, full},        {5, "Version 1.0"}, {6, postScript}};
    Bytes name;
    std::string storage;
    name.u16(0);
    name.u16(2 * std::size(strings));
    name.u16(static_cast<unsigned>(6 + 12 * 2 * std::size(strings)));
    for (int windows = 0; windows < 2; ++windows) {
        for (const auto& [id, text] : strings) {
            std::string bytes;
            for (char c : text) {
                if (windows) bytes += '\0';
                bytes += c;
            }
            name.u16(windows ? 3 : 1);
            name.u16(windows ? 1 : 0);
            name.u16(windows ? 0x0409 : 0);
            name.u16(static_cast<unsigned>(id));
            name.u16(static_cast<unsigned>(bytes.size()));
            name.u16(static_cast<unsigned>(storage.size()));
            storage += bytes;
        }
    }
    tables["name"] = name.s + storage;

    for (const std::string& tag : font.leaveOut) tables.erase(tag);

    // The file: a list of the tables in the order of their names, then the
    // tables, each filled up to a multiple of four bytes.
    Bytes file;
    unsigned searchRange = 16, selector = 0;
    while (searchRange * 2 <= 16 * tables.size()) {
        searchRange *= 2;
        ++selector;
    }
    file.u32(0x00010000);
    file.u16(static_cast<unsigned>(tables.size()));
    file.u16(searchRange);
    file.u16(selector);
    file.u16(static_cast<unsigned>(16 * tables.size()) - searchRange);
    size_t offset = 12 + 16 * tables.size();
    size_t headAt = 0;
    std::string body;
    for (const auto& [tag, data] : tables) {
        file.s += tag;
        file.u32(checksum(data));
        file.u32(static_cast<uint32_t>(offset + body.size()));
        file.u32(static_cast<uint32_t>(data.size()));
        if (tag == "head") headAt = offset + body.size();
        body += data;
        while (body.size() % 4 != 0) body += '\0';
    }
    file.s += body;
    if (headAt != 0) {
        // The number that makes the whole file add up to a fixed sum.
        const uint32_t adjustment = 0xB1B0AFBAu - checksum(file.s);
        for (int i = 0; i < 4; ++i) file.s[headAt + 8 + static_cast<size_t>(i)] = static_cast<char>(adjustment >> (8 * (3 - i)));
    }
    return file.s;
}

bool findTable(const std::string& font, const std::string& tag, size_t& offset, size_t& length) {
    auto u32 = [&](size_t at) {
        uint32_t v = 0;
        for (size_t i = 0; i < 4; ++i) v = (v << 8) | static_cast<uint8_t>(font[at + i]);
        return v;
    };
    if (font.size() < 12) return false;
    const size_t count = (static_cast<uint8_t>(font[4]) << 8) | static_cast<uint8_t>(font[5]);
    for (size_t i = 0; i < count && 12 + 16 * (i + 1) <= font.size(); ++i) {
        const size_t record = 12 + 16 * i;
        if (font.compare(record, 4, tag) != 0) continue;
        offset = u32(record + 8);
        length = u32(record + 12);
        return true;
    }
    return false;
}

}  // namespace ttfwriter
