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
        if (item.kind == pdf::DisplayList::Item::Image) return item.index < list.images.size() ? list.images[item.index].clip : -1;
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

// What stands for the rows of an image that its data does not have, where
// the data is damaged or cut short: a grey, so that the picture is seen to
// be incomplete where it would otherwise look finished, or not be there.
const uint8_t kMissingRows = 0xD0;

// An image on a pixmap: the matrix from the image's own pixels (across and
// down from its top-left corner) to those of the pixmap, and the pixels of
// the pixmap it can reach.
struct ImagePlace {
    Matrix m;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

// False when the image reaches no pixel of the pixmap, which is found out
// before its data is unpacked: a tile draws only the pictures that lie in it.
bool placeImage(const pdf::PlacedImage& placed, const Matrix& toDevice, const Pixmap& dst, ImagePlace& place) {
    const pdf::Image& image = *placed.image;
    const double w = image.width, h = image.height;
    if (w < 1 || h < 1 || dst.w < 1 || dst.h < 1) return false;
    const Matrix unit = placed.matrix.then(toDevice);
    const Matrix m{unit.a / w, unit.b / w, -unit.c / h, -unit.d / h, unit.c + unit.e, unit.d + unit.f};
    const double det = m.a * m.d - m.b * m.c;
    for (double v : {m.a, m.b, m.c, m.d, m.e, m.f, det}) {
        if (!std::isfinite(v)) return false;
    }
    // Squeezed flat by its matrix, it covers nothing.
    if (!(std::fabs(det) > 1e-12)) return false;
    double minX = 0, minY = 0, maxX = 0, maxY = 0;
    const Point corners[4] = {m.apply({0, 0}), m.apply({w, 0}), m.apply({0, h}), m.apply({w, h})};
    for (int i = 0; i < 4; ++i) {
        minX = i ? std::min(minX, corners[i].x) : corners[i].x;
        maxX = i ? std::max(maxX, corners[i].x) : corners[i].x;
        minY = i ? std::min(minY, corners[i].y) : corners[i].y;
        maxY = i ? std::max(maxY, corners[i].y) : corners[i].y;
    }
    place.m = m;
    place.x0 = static_cast<int>(std::clamp(std::floor(minX), 0.0, static_cast<double>(dst.w)));
    place.x1 = static_cast<int>(std::clamp(std::ceil(maxX), 0.0, static_cast<double>(dst.w)));
    place.y0 = static_cast<int>(std::clamp(std::floor(minY), 0.0, static_cast<double>(dst.h)));
    place.y1 = static_cast<int>(std::clamp(std::ceil(maxY), 0.0, static_cast<double>(dst.h)));
    return place.x1 > place.x0 && place.y1 > place.y0;
}

// One pixel of an image onto the pixmap, through the clip when there is one.
inline void putImagePixel(uint32_t& out, const uint8_t* colour, int cover) {
    if (cover == 255) {
        out = 0xFF000000u | (static_cast<uint32_t>(colour[0]) << 16) | (static_cast<uint32_t>(colour[1]) << 8) | colour[2];
        return;
    }
    const uint32_t old = out;
    uint32_t mixed = 0xFF000000u;
    for (int c = 0; c < 3; ++c) {
        const int shift = 16 - 8 * c;
        const int before = static_cast<int>((old >> shift) & 0xFF);
        mixed |= static_cast<uint32_t>((colour[c] * cover + before * (255 - cover) + 127) / 255) << shift;
    }
    out = mixed;
}

// The same as the general way below for an image that stands upright on
// the pixmap and is shown smaller than it is, which is what the pictures
// of most pages are: what a column of the pixmap covers of the image
// across is the same in every row, and what a row covers down it the same
// in every column, so both are worked out once and each row of the image
// is gone through once.
void paintUprightImage(const pdf::ImagePixels& image, const ImagePlace& place, Pixmap& dst, const std::vector<uint8_t>* mask) {
    const int w = image.width, h = image.height, n = image.components;
    const Matrix& m = place.m;
    const double ux = 1 / m.a, vy = 1 / m.d;
    const double spanU = std::fabs(ux), spanV = std::fabs(vy);
    const bool manyAcross = spanU > 1, manyDown = spanV > 1;
    const uint8_t* data = image.data.data();
    const size_t stride = static_cast<size_t>(w) * static_cast<size_t>(n);

    struct Column {
        int i0 = 0, count = 0;       // the pixels of the image under it
        float first = 0, last = 0;   // the parts of the first and the last of them that are
        float width = 0;             // all of it together
    };
    std::vector<Column> columns(static_cast<size_t>(place.x1 - place.x0));
    int from = place.x1, to = place.x0;   // the columns whose middles lie in the image
    for (int x = place.x0; x < place.x1; ++x) {
        const double u = ux * (x + 0.5 - m.e);
        if (!(u >= 0 && u < w)) continue;
        from = std::min(from, x);
        to = x + 1;
        const double u0 = manyAcross ? std::max(0.0, u - spanU / 2) : static_cast<int>(u);
        const double u1 = manyAcross ? std::min(static_cast<double>(w), u + spanU / 2) : u0 + 1;
        Column& column = columns[static_cast<size_t>(x - place.x0)];
        column.i0 = static_cast<int>(u0);
        const int i1 = std::min(w, static_cast<int>(u1) + (static_cast<int>(u1) < u1 ? 1 : 0));
        column.count = i1 - column.i0;
        column.first = static_cast<float>(std::min(column.i0 + 1.0, u1) - u0);
        column.last = static_cast<float>(u1 - (i1 - 1));
        column.width = static_cast<float>(u1 - u0);
    }
    if (to <= from) return;

    std::vector<float> sums(static_cast<size_t>(to - from) * static_cast<size_t>(n));
    for (int y = place.y0; y < place.y1; ++y) {
        const double v = vy * (y + 0.5 - m.f);
        if (!(v >= 0 && v < h)) continue;
        const double v0 = manyDown ? std::max(0.0, v - spanV / 2) : static_cast<int>(v);
        const double v1 = manyDown ? std::min(static_cast<double>(h), v + spanV / 2) : v0 + 1;
        const int j0 = static_cast<int>(v0), j1 = std::min(h, static_cast<int>(v1) + (static_cast<int>(v1) < v1 ? 1 : 0));
        std::fill(sums.begin(), sums.end(), 0.0f);
        for (int j = j0; j < j1; ++j) {
            const float down = static_cast<float>(std::min(j + 1.0, v1) - std::max(static_cast<double>(j), v0));
            const uint8_t* row = j < image.rows ? data + static_cast<size_t>(j) * stride : nullptr;
            float* sum = sums.data();
            for (int x = from; x < to; ++x, sum += n) {
                const Column& column = columns[static_cast<size_t>(x - place.x0)];
                if (!row) {
                    for (int c = 0; c < n; ++c) sum[c] += down * column.width * kMissingRows;
                    continue;
                }
                const uint8_t* p = row + static_cast<size_t>(column.i0) * static_cast<size_t>(n);
                float across[3] = {column.first * p[0], n == 3 ? column.first * p[1] : 0, n == 3 ? column.first * p[2] : 0};
                if (column.count >= 2) {
                    unsigned whole[3] = {0, 0, 0};
                    const uint8_t* end = p + static_cast<size_t>(column.count - 1) * static_cast<size_t>(n);
                    if (n == 3) {
                        for (const uint8_t* q = p + 3; q < end; q += 3) {
                            whole[0] += q[0];
                            whole[1] += q[1];
                            whole[2] += q[2];
                        }
                    } else {
                        for (const uint8_t* q = p + 1; q < end; ++q) whole[0] += *q;
                    }
                    for (int c = 0; c < n; ++c) across[c] += static_cast<float>(whole[c]) + column.last * end[c];
                }
                for (int c = 0; c < n; ++c) sum[c] += down * across[c];
            }
        }
        uint32_t* out = dst.px.data() + static_cast<size_t>(y) * static_cast<size_t>(dst.w);
        const uint8_t* clip = mask ? mask->data() + static_cast<size_t>(y) * static_cast<size_t>(dst.w) : nullptr;
        const float height = static_cast<float>(v1 - v0);
        const float* sum = sums.data();
        for (int x = from; x < to; ++x, sum += n) {
            if (clip && clip[x] == 0) continue;
            const float total = columns[static_cast<size_t>(x - place.x0)].width * height;
            if (!(total > 0)) continue;
            uint8_t colour[3];
            for (int c = 0; c < 3; ++c) colour[c] = static_cast<uint8_t>(sum[n == 3 ? c : 0] / total + 0.5f);
            putImagePixel(out[x], colour, clip ? clip[x] : 255);
        }
    }
}

// Paints an image. A pixel of the pixmap is painted when its middle lies in
// the image, and painted whole: edges are not smoothed, so that the strips
// and tiles a picture is often cut into meet without a line between them.
//
// Its colour is that of the image's pixel under its middle while a pixel of
// the image is as large as one of the pixmap or larger, which keeps a
// picture that is zoomed into sharp. Where the image has more pixels than
// the pixmap, it is the mean of the pixels of the image that the pixel of
// the pixmap covers, each by the part of it that is covered, which keeps a
// picture that is shown smaller than it is smooth. For an image that is
// turned, what a pixel covers is taken as the upright box around it.
void paintImage(const pdf::ImagePixels& image, const ImagePlace& place, Pixmap& dst, const std::vector<uint8_t>* mask) {
    const int w = image.width, h = image.height, n = image.components;
    const Matrix& m = place.m;
    const double det = m.a * m.d - m.b * m.c;
    // Back from the pixmap to the image: u across it and v down it.
    const double ux = m.d / det, uy = -m.c / det, vx = -m.b / det, vy = m.a / det;
    const double spanU = std::fabs(ux) + std::fabs(uy), spanV = std::fabs(vx) + std::fabs(vy);
    const bool manyAcross = spanU > 1, manyDown = spanV > 1;
    if (m.b == 0 && m.c == 0 && (manyAcross || manyDown)) {
        paintUprightImage(image, place, dst, mask);
        return;
    }
    const uint8_t* data = image.data.data();
    const size_t stride = static_cast<size_t>(w) * static_cast<size_t>(n);

    for (int y = place.y0; y < place.y1; ++y) {
        uint32_t* out = dst.px.data() + static_cast<size_t>(y) * static_cast<size_t>(dst.w);
        const uint8_t* clip = mask ? mask->data() + static_cast<size_t>(y) * static_cast<size_t>(dst.w) : nullptr;
        const double dy = y + 0.5 - m.f;
        for (int x = place.x0; x < place.x1; ++x) {
            if (clip && clip[x] == 0) continue;
            const double dx = x + 0.5 - m.e;
            const double u = ux * dx + uy * dy, v = vx * dx + vy * dy;
            if (!(u >= 0 && u < w && v >= 0 && v < h)) continue;

            uint8_t colour[3];
            if (!manyAcross && !manyDown) {
                const int i = static_cast<int>(u), j = static_cast<int>(v);
                const uint8_t* p = j < image.rows ? data + static_cast<size_t>(j) * stride + static_cast<size_t>(i) * static_cast<size_t>(n) : nullptr;
                for (int c = 0; c < 3; ++c) colour[c] = p ? p[n == 3 ? c : 0] : kMissingRows;
            } else {
                // The box of image pixels under this one, with the parts of
                // the pixels along its edges that are inside it.
                // (None of these is below 0, so a cast rounds them down.)
                const double u0 = manyAcross ? std::max(0.0, u - spanU / 2) : static_cast<int>(u);
                const double u1 = manyAcross ? std::min(static_cast<double>(w), u + spanU / 2) : u0 + 1;
                const double v0 = manyDown ? std::max(0.0, v - spanV / 2) : static_cast<int>(v);
                const double v1 = manyDown ? std::min(static_cast<double>(h), v + spanV / 2) : v0 + 1;
                const int i0 = static_cast<int>(u0), i1 = std::min(w, static_cast<int>(u1) + (static_cast<int>(u1) < u1 ? 1 : 0));
                const int j0 = static_cast<int>(v0), j1 = std::min(h, static_cast<int>(v1) + (static_cast<int>(v1) < v1 ? 1 : 0));
                const double total = (u1 - u0) * (v1 - v0);
                double sum[3] = {0, 0, 0};
                for (int j = j0; j < j1; ++j) {
                    const double down = std::min(j + 1.0, v1) - std::max(static_cast<double>(j), v0);
                    if (j >= image.rows) {
                        for (int c = 0; c < n; ++c) sum[c] += down * (u1 - u0) * kMissingRows;
                        continue;
                    }
                    // The first pixel of the row by the part of it inside
                    // the box, those between it and the last whole, which
                    // is where the time goes, and the last by its part.
                    const uint8_t* p = data + static_cast<size_t>(j) * stride + static_cast<size_t>(i0) * static_cast<size_t>(n);
                    const double first = std::min(i0 + 1.0, u1) - u0;
                    double across[3] = {first * p[0], n == 3 ? first * p[1] : 0, n == 3 ? first * p[2] : 0};
                    if (i1 - i0 >= 2) {
                        unsigned whole[3] = {0, 0, 0};
                        const uint8_t* end = p + static_cast<size_t>(i1 - 1 - i0) * static_cast<size_t>(n);
                        if (n == 3) {
                            for (const uint8_t* q = p + 3; q < end; q += 3) {
                                whole[0] += q[0];
                                whole[1] += q[1];
                                whole[2] += q[2];
                            }
                        } else {
                            for (const uint8_t* q = p + 1; q < end; ++q) whole[0] += *q;
                        }
                        const double last = u1 - (i1 - 1);
                        for (int c = 0; c < n; ++c) across[c] += whole[c] + last * end[c];
                    }
                    for (int c = 0; c < n; ++c) sum[c] += down * across[c];
                }
                if (!(total > 0)) continue;
                for (int c = 0; c < 3; ++c) colour[c] = static_cast<uint8_t>(sum[n == 3 ? c : 0] / total + 0.5);
            }

            putImagePixel(out[x], colour, clip ? clip[x] : 255);
        }
    }
}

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

void drawDisplayList(const pdf::DisplayList& list, const Matrix& toDevice, Pixmap& dst, GlyphCache& cache,
                     ImageCache* images) {
    ImageCache ownImages;
    if (!images) images = &ownImages;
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
        if (item.kind == pdf::DisplayList::Item::Image) {
            if (item.index >= list.images.size() || !list.images[item.index].image) continue;
            const pdf::PlacedImage& placed = list.images[item.index];
            ImagePlace place;
            if (!placeImage(placed, toDevice, dst, place)) continue;
            paintImage(*images->get(*placed.image), place, dst, clips.at(at));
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
