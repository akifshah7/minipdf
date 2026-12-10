#include "render/renderer.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "font/metrics.h"
#include "render/flatten.h"
#include "render/raster.h"
#include "render/stroke.h"

namespace minipdf {

namespace {

// Glyphs up to this size are kept in the glyph cache. Larger ones are rare
// and big, so they are drawn straight onto the page, clipped to it.
const double kMaxCachedEmPx = 256;

// The coverage of something to paint: `w` values a row for the pixels from
// (x, y) on.
struct Coverage {
    int x = 0, y = 0, w = 0, h = 0;
    const uint8_t* data = nullptr;
};

// Gives the coverage of glyphs at their place on a pixmap.
class GlyphPainter {
public:
    GlyphPainter(GlyphCache& cache, int width, int height) : cache_(cache), width_(width), height_(height) {}

    // The glyph with its origin at `origin`; `program` is the font program
    // of a key that names a glyph of one. The coverage stays good until
    // the next call with the same `slot` (0 or 1). Empty when the glyph
    // cannot touch the pixmap or has no shape.
    Coverage glyph(GlyphKey key, Point origin, const font::TrueType* program = nullptr, int slot = 0) {
        const double emPx = std::max(std::hypot(key.a, key.b), std::hypot(key.c, key.d));
        if (!std::isfinite(emPx) || emPx <= 0 || !std::isfinite(origin.x) || !std::isfinite(origin.y)) return {};
        // Far beyond any pixmap; and it keeps the position inside an int.
        if (std::fabs(origin.x) > 1e7 || std::fabs(origin.y) > 1e7) return {};
        if (key.program == 0) {
            // Skip glyphs that cannot touch the pixmap. Two ems covers any
            // glyph of the built-in font. (A program may put a glyph's
            // points anywhere, so for those the glyph itself is looked at.)
            const double reach = 2 * emPx + 2 + std::fabs(key.grow);
            if (origin.x < -reach || origin.y < -reach || origin.x > width_ + reach || origin.y > height_ + reach) return {};
        }
        if (emPx > kMaxCachedEmPx) return direct(key, origin, program, slot);

        // Round the origin to a quarter pixel; the fraction is part of the key.
        const int steps = GlyphCache::kSubPositions;
        double fx = std::floor(origin.x), fy = std::floor(origin.y);
        int subX = static_cast<int>((origin.x - fx) * steps + 0.5);
        int subY = static_cast<int>((origin.y - fy) * steps + 0.5);
        if (subX == steps) {
            subX = 0;
            fx += 1;
        }
        if (subY == steps) {
            subY = 0;
            fy += 1;
        }
        key.subX = static_cast<uint8_t>(subX);
        key.subY = static_cast<uint8_t>(subY);
        const GlyphBitmap& bitmap = cache_.get(key, program);
        if (bitmap.tooLarge) return direct(key, origin, program, slot);
        if (bitmap.w == 0) return {};
        return {static_cast<int>(fx) + bitmap.left, static_cast<int>(fy) + bitmap.top, bitmap.w, bitmap.h,
                bitmap.coverage.data()};
    }

    // The outline of the glyph, `lineWidth` pixels wide. For the built-in
    // font: what the shape drawn with a pen half a line width thicker
    // covers and the shape drawn with one as much thinner does not. For a
    // program's glyph: a line drawn along its outline.
    Coverage outline(GlyphKey key, Point origin, double lineWidth, const font::TrueType* program = nullptr) {
        // In steps of an eighth of a pixel, so that the cache sees few widths.
        // A line wider than the type is tall fills the glyph in and its
        // surroundings whatever its width, so it is drawn no wider: a file
        // can ask for any width, and the outline's pixels have to be held.
        const double emPx = std::max(std::hypot(key.a, key.b), std::hypot(key.c, key.d));
        if (!std::isfinite(lineWidth) || !std::isfinite(emPx)) return {};
        const double width = std::min(lineWidth, std::max(1.0, emPx));
        const float half = static_cast<float>(std::max(1.0, std::round(width * 4)) / 8);
        key.grow = half;
        const Coverage outer = glyph(key, origin, program, 0);
        if (outer.w == 0 || key.program != 0) return outer;
        key.grow = -half;
        const Coverage inner = glyph(key, origin, nullptr, 1);
        outline_.assign(outer.data, outer.data + static_cast<size_t>(outer.w) * outer.h);
        for (int row = std::max(inner.y, outer.y); row < std::min(inner.y + inner.h, outer.y + outer.h); ++row) {
            for (int col = std::max(inner.x, outer.x); col < std::min(inner.x + inner.w, outer.x + outer.w); ++col) {
                uint8_t& value = outline_[static_cast<size_t>(row - outer.y) * outer.w + (col - outer.x)];
                const uint8_t inside = inner.data[static_cast<size_t>(row - inner.y) * inner.w + (col - inner.x)];
                value = static_cast<uint8_t>(value > inside ? value - inside : 0);
            }
        }
        return {outer.x, outer.y, outer.w, outer.h, outline_.data()};
    }

private:
    // The glyph drawn for this place only, and only the part on the pixmap.
    Coverage direct(const GlyphKey& key, Point origin, const font::TrueType* program, int slot) {
        direct_.clear();
        direct_.setBand(0, height_);
        GlyphCache::addOutline(direct_, key, program, origin.x, origin.y);
        if (direct_.empty()) return {};
        int x0, y0, x1, y1;
        direct_.bounds(x0, y0, x1, y1);
        x0 = std::max(x0, 0);
        y0 = std::max(y0, 0);
        x1 = std::min(x1, width_);
        y1 = std::min(y1, height_);
        if (x1 <= x0 || y1 <= y0) return {};
        std::vector<uint8_t>& buffer = large_[slot];
        buffer.assign(static_cast<size_t>(x1 - x0) * static_cast<size_t>(y1 - y0), 0);
        direct_.begin(x0, y0, x1, y1);
        int y, x, n;
        const uint8_t* coverage;
        while (direct_.nextRow(y, x, coverage, n)) {
            std::copy(coverage, coverage + n, buffer.data() + static_cast<size_t>(y - y0) * (x1 - x0) + (x - x0));
        }
        return {x0, y0, x1 - x0, y1 - y0, buffer.data()};
    }

    GlyphCache& cache_;
    int width_, height_;
    Rasterizer direct_;
    std::vector<uint8_t> large_[2], outline_;
};

// Paints coverage in a colour, through a clipping mask when there is one:
// a value for each pixel of the pixmap.
void paint(Pixmap& dst, const Coverage& c, uint32_t color, const std::vector<uint8_t>* mask, std::vector<uint8_t>& scratch) {
    if (c.w == 0) return;
    if (!mask) {
        dst.blendMask(c.x, c.y, c.w, c.h, c.data, color);
        return;
    }
    const int x0 = std::max(c.x, 0), x1 = std::min(c.x + c.w, dst.w);
    if (x1 <= x0) return;
    scratch.resize(static_cast<size_t>(x1 - x0));
    for (int y = std::max(c.y, 0); y < std::min(c.y + c.h, dst.h); ++y) {
        const uint8_t* row = c.data + static_cast<size_t>(y - c.y) * c.w + (x0 - c.x);
        const uint8_t* clip = mask->data() + static_cast<size_t>(y) * dst.w + x0;
        for (int i = 0; i < x1 - x0; ++i) scratch[static_cast<size_t>(i)] = static_cast<uint8_t>((row[i] * clip[i] + 127) / 255);
        dst.blendRow(y, x0, scratch.data(), x1 - x0, color);
    }
}

GlyphKey keyFor(const pdf::TextRun& run, const Matrix& toDevice) {
    const Matrix em = Matrix{run.a, run.b, run.c, run.d, 0, 0}.then(Matrix{toDevice.a, toDevice.b, toDevice.c, toDevice.d, 0, 0});
    GlyphKey key;
    key.style = run.font->style;
    key.a = static_cast<float>(em.a);
    key.b = static_cast<float>(em.b);
    key.c = static_cast<float>(em.c);
    key.d = static_cast<float>(em.d);
    return key;
}

// Names the shape of one glyph of a run in a key made by keyFor: the glyph
// of the font's program where it is drawn from that (`program` is then set),
// else the character in the built-in font, or its box for a character that
// has none. False for a glyph with nothing to draw.
bool chooseShape(const pdf::TextRun& run, const pdf::Glyph& g, GlyphKey& key, const font::TrueType*& program) {
    program = g.glyph >= 0 ? run.font->program.get() : nullptr;
    if (program) {
        key.program = program->id();
        key.glyph = static_cast<uint32_t>(g.glyph);
        key.unicode = 0;
        key.advance = 0;
        key.style = {};
        return true;
    }
    if (g.unicode == ' ' || g.unicode == 0xA0) return false;
    key.program = 0;
    key.glyph = 0;
    key.unicode = font::builtinHasGlyph(g.unicode) ? g.unicode : 0;
    key.advance = g.width;
    key.style = run.font->style;
    return true;
}

// The clipping shapes of a display list as masks, each made when it is first
// needed and dropped after its last use.
class ClipMasks {
public:
    ClipMasks(const pdf::DisplayList& list, const Matrix& toDevice, const Pixmap& dst, GlyphPainter& painter)
        : list_(list), toDevice_(toDevice), w_(dst.w), h_(dst.h), painter_(painter) {
        const size_t count = list.clips.size();
        const size_t never = list.order.size();
        // A shape is needed by what is painted clipped to it, and by each
        // shape made within it until that one's own mask exists.
        std::vector<size_t> first(count, never);
        until_.assign(count, 0);
        for (size_t at = 0; at < list.order.size(); ++at) {
            const int clip = clipOf(list, list.order[at]);
            if (clip < 0 || static_cast<size_t>(clip) >= count) continue;
            first[static_cast<size_t>(clip)] = std::min(first[static_cast<size_t>(clip)], at);
            until_[static_cast<size_t>(clip)] = at;
        }
        for (size_t c = count; c-- > 0;) {
            const int parent = list.clips[c].parent;
            if (parent < 0 || static_cast<size_t>(parent) >= c || first[c] == never) continue;
            first[static_cast<size_t>(parent)] = std::min(first[static_cast<size_t>(parent)], first[c]);
            until_[static_cast<size_t>(parent)] = std::max(until_[static_cast<size_t>(parent)], first[c]);
        }
        masks_.resize(count);
    }

    // The mask for the clip of the item at a place in the paint order, or
    // null when it is not clipped.
    const std::vector<uint8_t>* at(size_t place) {
        // Masks that nothing from here on needs give their memory back.
        for (size_t c = 0; c < masks_.size(); ++c) {
            if (!masks_[c].empty() && until_[c] < place) std::vector<uint8_t>().swap(masks_[c]);
        }
        const int clip = clipOf(list_, list_.order[place]);
        if (clip < 0 || static_cast<size_t>(clip) >= masks_.size()) return nullptr;
        return &mask(static_cast<size_t>(clip));
    }

private:
    static int clipOf(const pdf::DisplayList& list, const pdf::DisplayList::Item& item) {
        if (item.kind == pdf::DisplayList::Item::Run) return item.index < list.runs.size() ? list.runs[item.index].clip : -1;
        return item.index < list.shapes.size() ? list.shapes[item.index].clip : -1;
    }

    const std::vector<uint8_t>& mask(size_t index) {
        std::vector<uint8_t>& mask = masks_[index];
        if (!mask.empty()) return mask;
        mask.assign(static_cast<size_t>(w_) * static_cast<size_t>(h_), 0);
        const pdf::ClipShape& shape = list_.clips[index];
        for (const pdf::TextRun& run : shape.runs) {
            if (!run.font) continue;
            GlyphKey key = keyFor(run, toDevice_);
            for (const pdf::Glyph& g : run.glyphs) {
                const font::TrueType* program = nullptr;
                if (!chooseShape(run, g, key, program)) continue;
                const Coverage c = painter_.glyph(key, toDevice_.apply({g.x, g.y}), program);
                for (int y = std::max(c.y, 0); y < std::min(c.y + c.h, h_); ++y) {
                    for (int x = std::max(c.x, 0); x < std::min(c.x + c.w, w_); ++x) {
                        uint8_t& value = mask[static_cast<size_t>(y) * w_ + x];
                        value = std::max(value, c.data[static_cast<size_t>(y - c.y) * c.w + (x - c.x)]);
                    }
                }
            }
        }
        // Within the shape that was in force before. A parent always comes
        // earlier in the list, so this ends.
        if (shape.parent >= 0 && static_cast<size_t>(shape.parent) < index) {
            const std::vector<uint8_t>& outer = this->mask(static_cast<size_t>(shape.parent));
            for (size_t i = 0; i < mask.size(); ++i) mask[i] = static_cast<uint8_t>((mask[i] * outer[i] + 127) / 255);
        }
        return mask;
    }

    const pdf::DisplayList& list_;
    const Matrix toDevice_;
    int w_, h_;
    GlyphPainter& painter_;
    std::vector<std::vector<uint8_t>> masks_;
    std::vector<size_t> until_;  // the last place in the paint order that needs each mask
};

// The rasterizer takes no point further out than ten million pixels. A
// polygon that reaches beyond this many is cut down to the square of that
// size around the origin first, which no pixmap comes near.
const double kFar = 1e6;

// Cuts a polygon down to the square from -kFar to kFar each way. What is
// cut off is replaced by pieces along the sides of the square, so every
// point inside it is wound around as often as before, which keeps it
// inside or outside by either fill rule.
void clipToFar(std::vector<Point>& polygon, std::vector<Point>& scratch) {
    for (int side = 0; side < 4; ++side) {
        const double limit = side % 2 == 0 ? -kFar : kFar;
        const bool across = side < 2;  // a side that bounds x
        auto inside = [&](const Point& p) {
            const double v = across ? p.x : p.y;
            return side % 2 == 0 ? v >= limit : v <= limit;
        };
        auto crossing = [&](const Point& a, const Point& b) {
            if (across) return Point{limit, a.y + (limit - a.x) / (b.x - a.x) * (b.y - a.y)};
            return Point{a.x + (limit - a.y) / (b.y - a.y) * (b.x - a.x), limit};
        };
        scratch.clear();
        for (size_t i = 0; i < polygon.size(); ++i) {
            const Point& a = polygon[i];
            const Point& b = polygon[(i + 1) % polygon.size()];
            if (inside(a)) {
                scratch.push_back(a);
                if (!inside(b)) scratch.push_back(crossing(a, b));
            } else if (inside(b)) {
                scratch.push_back(crossing(a, b));
            }
        }
        polygon.swap(scratch);
    }
}

// Whether a polygon is made of numbers, and whether it reaches beyond kFar.
bool sound(const Point* points, size_t count, bool& far) {
    far = false;
    for (size_t i = 0; i < count; ++i) {
        if (!std::isfinite(points[i].x) || !std::isfinite(points[i].y)) return false;
        far = far || std::fabs(points[i].x) > kFar || std::fabs(points[i].y) > kFar;
    }
    return true;
}

// Paints the shapes of a page: fills, and lines along paths.
class ShapePainter {
public:
    // Paints the shapes at the places `from` up to `to` of the paint order,
    // which follow one another there in one colour and under one clip.
    //
    // Painted one after the other, two of them that meet along an edge
    // inside a pixel would each cover part of that pixel and leave some of
    // the paper showing: a pale line between two bars of one colour. Since
    // they have one colour, the order they are painted in does not matter,
    // and those that share a pixel are painted as one: the rasterizer
    // sweeps them together and covers what is inside any of them, each
    // place once. Shapes that share no pixel are painted by themselves as
    // before, which gives the same pixels and costs less.
    void paintRun(const pdf::DisplayList& list, size_t from, size_t to, const Matrix& toDevice, Pixmap& dst,
                  const std::vector<uint8_t>* mask, std::vector<uint8_t>& scratch) {
        run_.clear();
        for (size_t at = from; at < to; ++at) {
            const pdf::Shape& shape = list.shapes[list.order[at].index];
            Member member{&shape, 0, 0, 0, 0, static_cast<int>(run_.size())};
            if (pixelBox(shape, toDevice, member)) run_.push_back(member);
        }
        if (run_.empty()) return;
        if (run_.size() > 1) groupByPixels();
        // The members of a group one after the other, the groups in the
        // order of their first members.
        std::stable_sort(run_.begin(), run_.end(), [](const Member& a, const Member& b) { return a.group < b.group; });
        const uint32_t color = run_.front().shape->color.rgb();
        for (size_t i = 0; i < run_.size();) {
            size_t end = i + 1;
            int x0 = run_[i].x0, y0 = run_[i].y0, x1 = run_[i].x1, y1 = run_[i].y1;
            for (; end < run_.size() && run_[end].group == run_[i].group; ++end) {
                x0 = std::min(x0, run_[end].x0);
                y0 = std::min(y0, run_[end].y0);
                x1 = std::max(x1, run_[end].x1);
                y1 = std::max(y1, run_[end].y1);
            }
            const size_t begin = i;
            i = end;
            if (x1 <= 0 || y1 <= 0 || x0 >= dst.w || y0 >= dst.h) continue;   // nowhere on this picture
            raster_.clear();
            raster_.setBand(0, dst.h);
            for (size_t k = begin; k < end; ++k) {
                const pdf::Shape& shape = *run_[k].shape;
                // The pieces of a line overlap and all wind one way, so the
                // non-zero rule fills each place they cover once.
                if (end - begin > 1) raster_.nextShape(shape.evenOdd && !shape.stroked);
                if (shape.stroked) addLine(shape, toDevice);
                else addFill(shape, toDevice);
            }
            if (raster_.empty()) continue;
            const pdf::Shape& first = *run_[begin].shape;
            raster_.begin(0, 0, dst.w, dst.h, first.evenOdd && !first.stroked);
            int y, x, n;
            const uint8_t* coverage;
            while (raster_.nextRow(y, x, coverage, n)) paint(dst, {x, y, n, 1, coverage}, color, mask, scratch);
        }
    }

private:
    // A shape of a run with the pixels it can reach, x1 and y1 exclusive,
    // and the group it is painted in.
    struct Member {
        const pdf::Shape* shape;
        int x0, y0, x1, y1;
        int group;
    };

    // The box of pixels a shape can touch. For a fill it is the box around
    // the points of its path, which a curve stays within; for a line, the
    // box around the pieces the line is made of. False for a shape with
    // nothing to paint. It does not depend on which part of the page the
    // picture is, so a page drawn in tiles has the same groups in each.
    bool pixelBox(const pdf::Shape& shape, const Matrix& toDevice, Member& member) {
        measured_ = {kFar, kFar, -kFar, -kFar};
        if (shape.stroked) {
            measuring_ = true;
            addLine(shape, toDevice);
            measuring_ = false;
        } else {
            for (const Point& point : shape.path.points) {
                const Point p = toDevice.apply(point);
                if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
                    measured_ = {-kFar, -kFar, kFar, kFar};   // not a place: anywhere
                    break;
                }
                measure(p);
            }
        }
        if (measured_.x1 < measured_.x0) return false;
        auto pixel = [](double v) { return static_cast<int>(std::clamp(v, -kFar, kFar)); };
        member.x0 = pixel(std::floor(measured_.x0));
        member.y0 = pixel(std::floor(measured_.y0));
        member.x1 = pixel(std::ceil(measured_.x1));
        member.y1 = pixel(std::ceil(measured_.y1));
        return true;
    }

    void measure(const Point& p) {
        measured_.x0 = std::min(measured_.x0, p.x);
        measured_.y0 = std::min(measured_.y0, p.y);
        measured_.x1 = std::max(measured_.x1, p.x);
        measured_.y1 = std::max(measured_.y1, p.y);
    }

    // Gives the members of the run that share a pixel, directly or through
    // others, one group. The boxes are gone through from left to right, or
    // from the top down where that keeps fewer of them side by side, each
    // against those that reach as far as it starts. A run laid out so that
    // this takes too long (thousands of shapes all across each other) is
    // one group, which is right as well, only slower to paint.
    void groupByPixels() {
        const size_t count = run_.size();
        parent_.resize(count);
        std::iota(parent_.begin(), parent_.end(), 0);
        auto find = [&](int i) {
            while (parent_[static_cast<size_t>(i)] != i) {
                parent_[static_cast<size_t>(i)] = parent_[static_cast<size_t>(parent_[static_cast<size_t>(i)])];
                i = parent_[static_cast<size_t>(i)];
            }
            return i;
        };
        double across = 0, down = 0;
        for (const Member& m : run_) {
            across += m.x1 - m.x0;
            down += m.y1 - m.y0;
        }
        const bool byRows = down < across;
        auto low = [&](const Member& m) { return byRows ? m.y0 : m.x0; };
        auto high = [&](const Member& m) { return byRows ? m.y1 : m.x1; };
        sorted_.resize(count);
        std::iota(sorted_.begin(), sorted_.end(), 0);
        std::sort(sorted_.begin(), sorted_.end(), [&](int a, int b) {
            const int la = low(run_[static_cast<size_t>(a)]), lb = low(run_[static_cast<size_t>(b)]);
            return la != lb ? la < lb : a < b;
        });
        active_.clear();
        size_t work = 0;
        bool gaveUp = false;
        for (const int index : sorted_) {
            const Member& m = run_[static_cast<size_t>(index)];
            size_t kept = 0;
            for (const int other : active_) {
                const Member& o = run_[static_cast<size_t>(other)];
                if (high(o) <= low(m)) continue;   // ends before this one starts, and before all that follow
                active_[kept++] = other;
                const bool shared = byRows ? o.x0 < m.x1 && m.x0 < o.x1 : o.y0 < m.y1 && m.y0 < o.y1;
                if (shared) parent_[static_cast<size_t>(find(other))] = find(index);
            }
            work += active_.size();
            active_.resize(kept);
            active_.push_back(index);
            if (work > kGroupingWork) {
                gaveUp = true;
                break;
            }
        }
        // A group is named by its first member, so the groups are in the
        // order the page paints them in.
        first_.assign(count, -1);
        for (size_t i = 0; i < count; ++i) {
            const int root = gaveUp ? 0 : find(static_cast<int>(i));
            if (first_[static_cast<size_t>(root)] < 0) first_[static_cast<size_t>(root)] = static_cast<int>(i);
            run_[i].group = first_[static_cast<size_t>(root)];
        }
    }

    // How many pairs of boxes are looked at before a run is taken as one group.
    static constexpr size_t kGroupingWork = 4000000;

    void addFill(const pdf::Shape& shape, const Matrix& toDevice) {
        for (std::vector<Point>& contour : flatten(shape.path, toDevice)) {
            bool far;
            if (!sound(contour.data(), contour.size(), far)) continue;
            if (far) clipToFar(contour, spare_);
            raster_.addPolygon(contour.data(), static_cast<int>(contour.size()));
        }
    }

    // The line is what a round pen of the line's width covers as it is
    // dragged along the path, in the units the content had: where the
    // matrix of that moment stretches them one way more than the other, the
    // pen is an ellipse on the page. So the path is taken to a space where
    // the pen is round again, the line is made there, and its pieces are
    // brought back. That space is the content's units scaled evenly to the
    // size of pixels, so that a length there is about as long in pixels.
    void addLine(const pdf::Shape& shape, const Matrix& toDevice) {
        const Matrix pen = Matrix{shape.a, shape.b, shape.c, shape.d, 0, 0}.then(
            Matrix{toDevice.a, toDevice.b, toDevice.c, toDevice.d, 0, 0});
        const double scale = std::sqrt(std::fabs(pen.a * pen.d - pen.b * pen.c));
        Matrix back;      // from that space to pixels: the identity for a hairline
        double radius = 0.5;
        if (shape.lineWidth > 0) {
            // A pen squeezed flat covers nothing.
            if (!(scale > 0) || !std::isfinite(scale)) return;
            back = {pen.a / scale, pen.b / scale, pen.c / scale, pen.d / scale, 0, 0};
            radius = shape.lineWidth * scale / 2;
        }
        if (!std::isfinite(radius)) return;
        const double det = back.a * back.d - back.b * back.c;   // 1 or -1
        const Matrix there{back.d / det, -back.b / det, -back.c / det, back.a / det, 0, 0};

        const StrokePiece piece = [&](Point* points, int count) {
            pieceBuffer_.assign(points, points + count);
            for (Point& p : pieceBuffer_) p = back.apply(p);
            bool far;
            if (!sound(pieceBuffer_.data(), pieceBuffer_.size(), far)) return;
            if (far) clipToFar(pieceBuffer_, spare_);
            if (measuring_) {
                for (const Point& p : pieceBuffer_) measure(p);
            } else {
                addStrokePiece(raster_, pieceBuffer_.data(), static_cast<int>(pieceBuffer_.size()));
            }
        };
        const Join join = shape.join == pdf::LineJoin::Round ? Join::Round
                          : shape.join == pdf::LineJoin::Bevel ? Join::Bevel : Join::Miter;
        std::vector<char> closed;
        std::vector<std::vector<Point>> contours = flatten(shape.path, toDevice, &closed);
        for (size_t i = 0; i < contours.size(); ++i) {
            std::vector<Point>& contour = contours[i];
            bool far;
            if (!sound(contour.data(), contour.size(), far)) continue;
            for (Point& p : contour) p = there.apply(p);
            strokeLine(piece, contour, closed[i] != 0, radius, join);
        }
    }

    Rasterizer raster_;
    std::vector<Point> spare_, pieceBuffer_;
    std::vector<Member> run_;
    std::vector<int> parent_, sorted_, active_, first_;
    // While set, a line's pieces are not added to the rasterizer but
    // measured: the box around them.
    bool measuring_ = false;
    Rect measured_;
};

}  // namespace

Matrix pageToDevice(const pdf::Document::Page& page, double scale, int* width, int* height) {
    const Rect& box = page.cropBox;
    const double s = scale * page.userUnit;
    if (width) *width = std::max(1, static_cast<int>(std::lround(page.shownWidth() * scale)));
    if (height) *height = std::max(1, static_cast<int>(std::lround(page.shownHeight() * scale)));
    // PDF y runs up and device y runs down, so the unrotated page is flipped.
    switch (page.rotate) {
        case 90: return {0, s, s, 0, -box.y0 * s, -box.x0 * s};
        case 180: return {-s, 0, 0, s, box.x1 * s, -box.y0 * s};
        case 270: return {0, -s, -s, 0, box.y1 * s, box.x1 * s};
        default: return {s, 0, 0, -s, -box.x0 * s, box.y1 * s};
    }
}

void drawDisplayList(const pdf::DisplayList& list, const Matrix& toDevice, Pixmap& dst, GlyphCache& cache) {
    GlyphPainter painter(cache, dst.w, dst.h);
    ShapePainter shapes;
    ClipMasks clips(list, toDevice, dst, painter);
    std::vector<uint8_t> scratch;
    const double deviceScale = std::sqrt(std::fabs(toDevice.a * toDevice.d - toDevice.b * toDevice.c));
    for (size_t at = 0; at < list.order.size(); ++at) {
        const pdf::DisplayList::Item& item = list.order[at];
        if (item.kind == pdf::DisplayList::Item::Shape) {
            if (item.index >= list.shapes.size()) continue;
            // With the shapes that follow it in the same colour and under
            // the same clip.
            const pdf::Shape& shape = list.shapes[item.index];
            size_t end = at + 1;
            for (; end < list.order.size(); ++end) {
                const pdf::DisplayList::Item& next = list.order[end];
                if (next.kind != pdf::DisplayList::Item::Shape || next.index >= list.shapes.size()) break;
                const pdf::Shape& other = list.shapes[next.index];
                if (other.color.rgb() != shape.color.rgb() || other.clip != shape.clip) break;
            }
            shapes.paintRun(list, at, end, toDevice, dst, clips.at(at), scratch);
            at = end - 1;
            continue;
        }
        if (item.index >= list.runs.size()) continue;
        const pdf::TextRun& run = list.runs[item.index];
        // Modes 3 and 7 paint nothing: invisible text, and text that only clips.
        if (!run.font || (!run.fills() && !run.outlines())) continue;
        const std::vector<uint8_t>* mask = clips.at(at);
        GlyphKey key = keyFor(run, toDevice);
        const uint32_t fill = run.color.rgb(), stroke = run.stroke.rgb();
        for (const pdf::Glyph& g : run.glyphs) {
            const font::TrueType* program = nullptr;
            if (!chooseShape(run, g, key, program)) continue;
            const Point origin = toDevice.apply({g.x, g.y});
            if (run.fills()) paint(dst, painter.glyph(key, origin, program), fill, mask, scratch);
            if (!run.outlines()) continue;
            // The box that stands for a missing shape is drawn whole.
            if (!program && key.unicode == 0) paint(dst, painter.glyph(key, origin), stroke, mask, scratch);
            else paint(dst, painter.outline(key, origin, run.lineWidth * deviceScale, program), stroke, mask, scratch);
        }
    }
}

namespace {

font::StandardFont labelFont(bool bold) {
    return bold ? font::StandardFont::HelveticaBold : font::StandardFont::Helvetica;
}

}  // namespace

double labelWidth(double sizePx, std::string_view text, bool bold) {
    double total = 0;
    for (char ch : text) total += font::standardWidth(labelFont(bold), static_cast<unsigned char>(ch));
    return total / 1000 * sizePx;
}

std::vector<std::string> wrapLabel(double sizePx, double maxWidth, std::string_view text, bool bold) {
    std::vector<std::string> lines;
    std::string line;
    size_t at = 0;
    while (at < text.size()) {
        if (text[at] == ' ') {
            ++at;
            continue;
        }
        size_t end = text.find(' ', at);
        if (end == std::string_view::npos) end = text.size();
        std::string word(text.substr(at, end - at));
        at = end;

        const std::string joined = line.empty() ? word : line + " " + word;
        if (labelWidth(sizePx, joined, bold) <= maxWidth) {
            line = joined;
            continue;
        }
        if (!line.empty()) lines.push_back(line);
        // A word wider than a line (a long file name) is cut where the line ends.
        while (word.size() > 1 && labelWidth(sizePx, word, bold) > maxWidth) {
            size_t fits = 1;
            while (fits < word.size() && labelWidth(sizePx, std::string_view(word).substr(0, fits + 1), bold) <= maxWidth) {
                ++fits;
            }
            lines.push_back(word.substr(0, fits));
            word.erase(0, fits);
        }
        line = word;
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
}

double drawLabel(Pixmap& dst, GlyphCache& cache, double x, double baseline, double sizePx, uint32_t color,
                 std::string_view text, bool bold) {
    GlyphPainter painter(cache, dst.w, dst.h);
    std::vector<uint8_t> scratch;
    GlyphKey key;
    key.style.bold = bold;
    key.a = static_cast<float>(sizePx);
    key.d = static_cast<float>(-sizePx);
    for (char ch : text) {
        const char32_t c = static_cast<unsigned char>(ch);
        const double advance = font::standardWidth(labelFont(bold), c);
        if (c != ' ') {
            key.unicode = font::builtinHasGlyph(c) ? c : 0;
            key.advance = static_cast<float>(advance);
            paint(dst, painter.glyph(key, {x, baseline}), color, nullptr, scratch);
        }
        x += advance / 1000 * sizePx;
    }
    return x;
}

}  // namespace minipdf
