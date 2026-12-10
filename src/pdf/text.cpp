#include "pdf/text.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <type_traits>
#include <vector>

#include "base/utf8.h"

namespace minipdf::pdf {

namespace {

// A gap this much wider than the letter gaps around it, in ems, is a space
// between words.
const double kWordGap = 0.2;

void appendGlyphText(std::string& out, const TextRun& run, const Glyph& g) {
    static const std::string none;
    const std::string& text = run.font ? run.font->textOf(g.code, g.codeBytes) : none;
    if (!text.empty()) out += text;
    else appendUtf8(out, g.unicode ? g.unicode : 0xFFFD);
}

// One glyph of the page. A page of text has thousands, and they are gone
// through, and moved, several times over, so an item is plain data and has
// no storage of its own: the text of a glyph is the font's, which the
// display list keeps for as long as it is there, or else one character.
struct Item {
    const char* fontText = nullptr;  // what the font says the code stands for, when it says
    char character[4] = {};          // else the glyph's character as UTF-8
    uint32_t textLength = 0;
    std::string_view text() const { return {fontText ? fontText : character, textLength}; }
    // False when a damaged matrix has left it with numbers that cannot be
    // sorted or are too large to work with.
    bool sound = true;
    bool space = false;      // a space character of the file's own
    bool lineStart = false;  // the page moved to another line before it
    bool afterGlyph = false; // on the same line as the item before it
    double gap = 0;          // from where the item before ended to this one, in ems
    size_t run = 0;          // the text-showing operator it came from
    size_t glyph = 0;        // which of its glyphs
    double startX = 0, startY = 0;  // where the text position was for it, on the page
    double endX = 0, endY = 0;      // where its advance ended
    double em = 0;                  // the height of its type on the page
    double ux = 1, uy = 0;          // the direction its line runs in
};
static_assert(std::is_trivially_copyable_v<Item>);

// Says of an item whether it starts a line or goes on the line of the item
// before it, and how far from that one it is: a line ends where the text
// turns another way, moves to another baseline, or goes back along its own.
void setAfter(Item& item, const Item* before) {
    if (!before) {
        item.lineStart = true;
        item.afterGlyph = false;
        return;
    }
    const double dx = (item.startX - before->endX) * item.ux + (item.startY - before->endY) * item.uy;    // along the line
    const double dy = -(item.startX - before->endX) * item.uy + (item.startY - before->endY) * item.ux;   // across it
    const double size = std::max(item.em, before->em);
    const bool sameDirection = item.ux * before->ux + item.uy * before->uy > 0.95;
    item.lineStart = !sameDirection || std::fabs(dy) > 0.6 * size || dx < -0.5 * size;
    item.afterGlyph = !item.lineStart;
    item.gap = dx / item.em;
}

// The letter gap of a stretch of text: what lies between most of its letters
// when it is letter-spaced by moving each letter (the numbers of a TJ array,
// or an operator per letter), so that only wider gaps count as spaces
// between words. 0 for text set normally, and for a stretch too short or too
// uneven to tell.
double letterGap(const std::vector<Item>& items, size_t begin, size_t end) {
    std::vector<double> gaps;
    for (size_t i = begin + 1; i < end; ++i) {
        if (!items[i].space && !items[i - 1].space && std::isfinite(items[i].gap)) gaps.push_back(items[i].gap);
    }
    if (gaps.size() < 5) return 0;
    std::vector<double> sorted = gaps;
    std::nth_element(sorted.begin(), sorted.begin() + static_cast<long>(sorted.size() / 2), sorted.end());
    const double median = sorted[sorted.size() / 2];
    if (!(median > 0.05) || median > 1.0) return 0;
    size_t alike = 0;
    for (double gap : gaps) alike += std::fabs(gap - median) <= std::max(0.08, 0.2 * median) ? 1 : 0;
    return alike * 5 >= gaps.size() * 3 ? median : 0;
}

// Lines that the page draws in pieces out of their order: the letters of a
// word from the last to the first, the second half of a line before the
// first, or a word set later into the room that was left for it. A line of
// `items` is what was drawn in one go (up to the next lineStart). Lines that
// lie on one baseline and reach each other are put together here, with their
// pieces in the order they stand in along the line, at the place of the one
// that was drawn first, so that the text reads as the page shows it.
//
// A piece is a stretch with no gap in it that another piece could stand in.
// A piece that says what the piece under it says (text drawn twice a hair
// apart, to make it bold or give it a shadow) is left out. Pieces that lie
// over each other and say different things (a word and the line of
// underscores under it) are not sorted into each other: those lines stay as
// they were drawn. So does everything on a page that draws its lines in one
// go each, which is nearly every page.
void mendLines(std::vector<Item>& items) {
    // Two lines are on one baseline when they run the same way to within
    // this angle and lie this near across it, in ems of the smaller type;
    // they reach each other when no more than this lies between them along
    // it, in ems of the larger.
    const double kSameAngle = 0.02, kSameBaseline = 0.3, kReach = 0.8;
    // Pieces may lie this far over each other, in ems, before they count as
    // text over text; and this near, to be the same text drawn twice.
    const double kOverlap = 0.3, kTwice = 0.25;

    struct Line {
        size_t begin = 0, end = 0;  // its items
        double angle = 0, size = 0;
        double across = 0, from = 0, to = 0;  // in the directions of its cluster
        int mended = -1;            // the entry of `mendings` it went into
        // False when a damaged matrix has left it with numbers that cannot
        // be sorted or are too large to work with: it stays as it is.
        bool sound = true;
    };
    std::vector<Line> lines;
    for (size_t begin = 0; begin < items.size();) {
        Line line;
        line.begin = begin;
        line.end = begin + 1;
        while (line.end < items.size() && !items[line.end].lineStart) ++line.end;
        line.angle = std::atan2(items[begin].uy, items[begin].ux);
        for (size_t i = line.begin; i < line.end; ++i) {
            const Item& item = items[i];
            line.size = std::max(line.size, item.em);
            if (!item.sound) line.sound = false;
        }
        lines.push_back(line);
        begin = line.end;
    }
    if (lines.size() < 2) return;

    struct Piece {
        size_t first = 0, count = 0;  // its items
        double from = 0, to = 0;      // along the line
        double across = 0;            // where its baseline is
        std::string text;
    };
    std::vector<std::vector<Piece>> mendings;

    // Tries the lines of one baseline that reach each other, given by their
    // numbers in `lines`.
    auto mend = [&](std::vector<size_t> group, double cx, double cy) {
        std::sort(group.begin(), group.end());
        std::vector<Piece> pieces;
        for (size_t l : group) {
            for (size_t i = lines[l].begin; i < lines[l].end; ++i) {
                const Item& item = items[i];
                const double from = item.startX * cx + item.startY * cy, to = item.endX * cx + item.endY * cy;
                if (i == lines[l].begin || (item.afterGlyph && item.gap > kWordGap)) {
                    pieces.push_back({i, 0, from, std::max(from, to), -item.startX * cy + item.startY * cx, std::string()});
                }
                Piece& piece = pieces.back();
                ++piece.count;
                piece.to = std::max({piece.to, from, to});
                piece.text += item.text();
            }
        }
        std::stable_sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) { return a.from < b.from; });
        std::vector<Piece> kept;
        double reach = 0;
        for (Piece& piece : pieces) {
            const double em = items[piece.first].em;
            if (!kept.empty()) {
                const Piece& under = kept.back();
                if (piece.text == under.text && std::fabs(piece.from - under.from) <= kTwice * em &&
                    std::fabs(piece.to - under.to) <= kTwice * em && std::fabs(piece.across - under.across) <= kTwice * em) {
                    continue;
                }
                if (piece.from < reach - kOverlap * em) return;
            }
            reach = kept.empty() ? piece.to : std::max(reach, piece.to);
            kept.push_back(std::move(piece));
        }
        for (size_t l : group) lines[l].mended = static_cast<int>(mendings.size());
        mendings.push_back(std::move(kept));
    };

    // Lines that run the same way, then of those the ones on one baseline,
    // then of those the ones that reach each other: each time sorted, and
    // cut where two neighbours are too far apart.
    std::vector<size_t> byAngle;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].sound) byAngle.push_back(i);
    }
    std::sort(byAngle.begin(), byAngle.end(), [&](size_t a, size_t b) { return lines[a].angle < lines[b].angle; });
    for (size_t a0 = 0; a0 < byAngle.size();) {
        size_t a1 = a0 + 1;
        while (a1 < byAngle.size() && lines[byAngle[a1]].angle - lines[byAngle[a1 - 1]].angle <= kSameAngle) ++a1;
        if (a1 - a0 >= 2) {
            const double cx = items[lines[byAngle[a0]].begin].ux, cy = items[lines[byAngle[a0]].begin].uy;
            std::vector<size_t> byBaseline(byAngle.begin() + static_cast<long>(a0), byAngle.begin() + static_cast<long>(a1));
            for (size_t l : byBaseline) {
                Line& line = lines[l];
                line.across = -items[line.begin].startX * cy + items[line.begin].startY * cx;
                line.from = line.to = items[line.begin].startX * cx + items[line.begin].startY * cy;
                for (size_t i = line.begin; i < line.end; ++i) {
                    const double from = items[i].startX * cx + items[i].startY * cy, to = items[i].endX * cx + items[i].endY * cy;
                    line.from = std::min({line.from, from, to});
                    line.to = std::max({line.to, from, to});
                }
            }
            std::sort(byBaseline.begin(), byBaseline.end(), [&](size_t a, size_t b) { return lines[a].across < lines[b].across; });
            for (size_t b0 = 0; b0 < byBaseline.size();) {
                size_t b1 = b0 + 1;
                // Measured from the first of them, so that lines set closer
                // than their type is high are not all taken for one.
                while (b1 < byBaseline.size() &&
                       lines[byBaseline[b1]].across - lines[byBaseline[b0]].across <=
                           kSameBaseline * std::min(lines[byBaseline[b1]].size, lines[byBaseline[b0]].size)) {
                    ++b1;
                }
                if (b1 - b0 >= 2) {
                    std::vector<size_t> along(byBaseline.begin() + static_cast<long>(b0), byBaseline.begin() + static_cast<long>(b1));
                    std::sort(along.begin(), along.end(), [&](size_t a, size_t b) { return lines[a].from < lines[b].from; });
                    for (size_t g0 = 0; g0 < along.size();) {
                        size_t g1 = g0 + 1;
                        double reach = lines[along[g0]].to, size = lines[along[g0]].size;
                        while (g1 < along.size() &&
                               lines[along[g1]].from <= reach + kReach * std::max(size, lines[along[g1]].size)) {
                            reach = std::max(reach, lines[along[g1]].to);
                            size = std::max(size, lines[along[g1]].size);
                            ++g1;
                        }
                        if (g1 - g0 >= 2) {
                            mend(std::vector<size_t>(along.begin() + static_cast<long>(g0), along.begin() + static_cast<long>(g1)), cx, cy);
                        }
                        g0 = g1;
                    }
                }
                b0 = b1;
            }
        }
        a0 = a1;
    }
    if (mendings.empty()) return;

    // The items again, with each mended line where the first of its lines
    // was, its pieces in their order along it, and the gap before each piece
    // what now lies between it and the piece before.
    std::vector<Item> mended;
    mended.reserve(items.size());
    std::vector<bool> placed(mendings.size(), false);
    for (const Line& line : lines) {
        if (line.mended < 0) {
            for (size_t i = line.begin; i < line.end; ++i) mended.push_back(std::move(items[i]));
            continue;
        }
        const size_t m = static_cast<size_t>(line.mended);
        if (placed[m]) continue;
        placed[m] = true;
        bool first = true;
        double endX = 0, endY = 0;  // where the item before ended
        for (const Piece& piece : mendings[m]) {
            for (size_t i = piece.first; i < piece.first + piece.count; ++i) {
                Item item = std::move(items[i]);
                if (i == piece.first) {
                    item.lineStart = first;
                    item.afterGlyph = !first;
                    if (!first) item.gap = ((item.startX - endX) * item.ux + (item.startY - endY) * item.uy) / item.em;
                }
                first = false;
                endX = item.endX;
                endY = item.endY;
                mended.push_back(std::move(item));
            }
        }
    }
    items = std::move(mended);
}

// ---- Reading order ----
//
// The lines of a page in the order they are read in, where that is not the
// order they are drawn in: a page of running text drawn from the bottom up,
// or with its footer first, and above all text in columns, which a file may
// draw line by line across the columns, or the right column before the left.
//
// The page is taken apart from the outside in. Where a band of white runs
// down through the text, wide enough to stand between two columns and with
// running text on at least one side of it, what is left of the band is read
// before what is right of it, and each side is taken apart again. Lines that
// run across such a band (a title, a figure's caption, a page number) cut
// the page into parts above and below them, which are read from the top
// down, the parts with columns each column by column: both columns above a
// figure that lies across them, the figure, both columns under it. What is
// left when no band is found is one column: read from the top down if it is
// running text, or has one piece of text to a row, and otherwise left in
// the order it was drawn in, since that is the best guide there is to a
// table, a chart or a row of labels.
//
// Running text is known by its lines being full: a line counts as full when
// the first word of the line under it would not have fitted on it, as
// measured against the right edge of the text it stands in. A column of
// labels or figures has no full lines, so a band of white next to it is no
// reason to read it apart from what the labels are for.

// A stretch of a line with no gap in it as wide as the room between columns.
struct Segment {
    size_t first = 0, count = 0;  // its items
    double from = 0, to = 0;      // along the lines
    double base = 0;              // its baseline across them: the greater, the earlier it is read
    double size = 0;              // the height of its type
    int words = 0;
    double firstWord = 0;         // how long its first word is
    // What it takes up across the lines, from below the baseline to the
    // height of a capital: two that share enough of it stand in one row.
    double low() const { return base - 0.2 * size; }
    double high() const { return base + 0.7 * size; }
};

class ReadingOrder {
public:
    std::vector<Segment> segments;  // in drawing order
    double em = 0;                  // the usual height of type among them

    // The segments, by number, in the order they are read in.
    std::vector<size_t> order() {
        std::vector<size_t> all(segments.size()), out;
        for (size_t i = 0; i < all.size(); ++i) all[i] = i;
        rowOf_.assign(segments.size(), 0);
        budget_ = 200 * static_cast<long>(segments.size()) + 10000;
        order(all, 0, out);
        return out;
    }

private:
    // A band of white is this wide at least, in ems, to stand between
    // columns; a line is at most this far under the one before it, in ems of
    // its type, to go on from it; so many gaps are tried in one part of a
    // page, and parts are taken apart so many deep.
    static constexpr double kGutter = 1.0, kFurthestLine = 2.5;
    static constexpr int kTries = 12, kDeepest = 48;

    std::vector<int> rowOf_;  // of the part of the page being looked at
    // What is left of the work a page may cost: a page made to be slow is
    // left in drawing order where it runs out.
    long budget_ = 0;

    // The rows of a part of the page from the top down, each from left to
    // right. Segments are in one row when they share more than half of the
    // height of the smaller of them, so that a raised figure is in the row
    // of its line and not in one above it.
    std::vector<std::vector<size_t>> rowsOf(std::vector<size_t> ids) {
        std::stable_sort(ids.begin(), ids.end(), [&](size_t a, size_t b) { return segments[a].base > segments[b].base; });
        std::vector<std::vector<size_t>> rows;
        for (size_t id : ids) {
            const Segment& s = segments[id];
            bool joins = false;
            if (!rows.empty()) {
                const std::vector<size_t>& row = rows.back();
                for (size_t k = row.size(); k > 0 && row.size() - k < 32 && !joins; --k) {
                    const Segment& other = segments[row[k - 1]];
                    const double shared = std::min(s.high(), other.high()) - std::max(s.low(), other.low());
                    joins = shared > 0.45 * std::min(s.size, other.size);
                }
            }
            if (!joins) rows.emplace_back();
            rows.back().push_back(id);
        }
        for (size_t r = 0; r < rows.size(); ++r) {
            std::sort(rows[r].begin(), rows[r].end(), [&](size_t a, size_t b) {
                return segments[a].from != segments[b].from ? segments[a].from < segments[b].from : a < b;
            });
            for (size_t id : rows[r]) rowOf_[id] = static_cast<int>(r);
        }
        return rows;
    }

    // The right edge of text: the furthest that two of its lines reach, so
    // that one line that sticks out does not make all the others short.
    double rightEdge(const std::vector<size_t>& ids) const {
        std::vector<double> ends;
        for (size_t id : ids) ends.push_back(segments[id].to);
        std::sort(ends.begin(), ends.end(), std::greater<double>());
        for (size_t k = 0; k + 1 < ends.size(); ++k) {
            if (ends[k] - ends[k + 1] <= 0.5 * em) return ends[k];
        }
        return ends.front();
    }

    // Whether these segments are running text. A line is full when the first
    // word of the line under it would not have fitted on it. In text set
    // flush on both sides the full lines end at the right edge to a hair,
    // which hardly anything else does: there three such lines, and a third
    // of all, are enough. Text set ragged has nothing so plain, and the
    // sentences of a table can be full lines by chance, so there it takes
    // five, and half of all.
    bool runningText(std::vector<size_t> ids) {
        if (ids.size() < 4) return false;
        budget_ -= static_cast<long>(ids.size());
        const double edge = rightEdge(ids);
        std::stable_sort(ids.begin(), ids.end(), [&](size_t a, size_t b) { return segments[a].base > segments[b].base; });
        size_t full = 0, flush = 0;
        for (size_t k = 0; k < ids.size(); ++k) {
            const Segment& line = segments[ids[k]];
            if (line.words < 3) continue;
            // The line under it: the nearest below that lies under it.
            for (size_t l = k + 1; l < ids.size(); ++l) {
                const Segment& under = segments[ids[l]];
                const double down = line.base - under.base;
                if (down > kFurthestLine * line.size) break;
                if (down < 0.5 * line.size || under.from >= line.to || under.to <= line.from) continue;
                if (line.to + 0.25 * line.size + under.firstWord > edge - 0.25 * line.size) ++full;
                if (line.to > edge - 0.15 * line.size) ++flush;
                break;
            }
        }
        return (flush >= 3 && 3 * flush >= ids.size()) || (full >= 5 && 2 * full >= ids.size());
    }

    // Whether these segments stand on the baselines of those, as labels
    // stand next to what they name and the cells of a table next to each
    // other: three in four of them, or half where there are only a few and
    // one heading among them would tip it.
    bool onTheLinesOf(const std::vector<size_t>& these, const std::vector<size_t>& those) {
        std::vector<std::pair<double, double>> lines;   // baseline and type size
        for (size_t id : those) lines.push_back({segments[id].base, segments[id].size});
        std::sort(lines.begin(), lines.end());
        size_t onALine = 0;
        for (size_t id : these) {
            const Segment& s = segments[id];
            const auto above = std::lower_bound(lines.begin(), lines.end(), std::make_pair(s.base, 0.0));
            bool found = above != lines.end() && above->first - s.base <= 0.3 * std::min(s.size, above->second);
            if (!found && above != lines.begin()) {
                const auto below = above - 1;
                found = s.base - below->first <= 0.3 * std::min(s.size, below->second);
            }
            onALine += found ? 1 : 0;
        }
        return these.size() < 8 ? 2 * onALine >= these.size() : 4 * onALine >= 3 * these.size();
    }

    // Whether the text on the two sides of a band of white is two columns.
    // Running text on one side is enough, since a column of text may stand
    // next to a table or a figure, or be the few last lines of an article.
    // But what stands left of running text, is not running text itself and
    // stands line for line next to it is a column of labels (the numbers of
    // a list, the terms of a glossary, line numbers in a margin), which are
    // read with what they stand next to and not before it.
    // A piece by itself next to text (a page number beside a running head)
    // is no column: each side has to be more than one line high.
    bool columns(const std::vector<size_t>& left, const std::vector<size_t>& right) {
        budget_ -= static_cast<long>(left.size() + right.size());
        auto severalLines = [&](const std::vector<size_t>& ids) {
            double low = segments[ids.front()].base, high = low;
            for (size_t id : ids) {
                low = std::min(low, segments[id].base);
                high = std::max(high, segments[id].base);
            }
            return high - low >= 0.5 * em;
        };
        if (!severalLines(left) || !severalLines(right)) return false;
        if (runningText(left)) return true;
        return runningText(right) && !onTheLinesOf(left, right);
    }

    // Where the lines of a column start, the type they are set in and the
    // right edge they reach.
    struct Column {
        double start = 0, size = 0, edge = 0;
        bool any = false;
    };
    Column columnOf(const std::vector<size_t>& ids) {
        Column column;
        if (ids.empty()) return column;
        budget_ -= static_cast<long>(ids.size());
        std::vector<double> starts, sizes;
        for (size_t id : ids) {
            starts.push_back(segments[id].from);
            sizes.push_back(segments[id].size);
        }
        const long middle = static_cast<long>(ids.size() / 2);
        std::nth_element(starts.begin(), starts.begin() + middle, starts.end());
        std::nth_element(sizes.begin(), sizes.begin() + middle, sizes.end());
        column.start = starts[ids.size() / 2];
        column.size = sizes[ids.size() / 2];
        column.edge = rightEdge(ids);
        column.any = true;
        return column;
    }

    // Whether a segment may be a line of the column: it starts where the
    // column's lines start or a little in from there, as the first line of a
    // paragraph does, ends within the column and, where `type` is asked for,
    // is set in its type or a heading's.
    static bool inColumn(const Segment& s, const Column& column, bool type = true) {
        if (!column.any || (type && (s.size < 0.9 * column.size || s.size > 1.25 * column.size))) return false;
        return s.from >= column.start - 0.3 * column.size && s.from <= column.start + 2.5 * column.size &&
               s.to <= column.edge + 0.3 * column.size;
    }

    // Whether a few lines that are not seen to be a column by themselves are
    // lines of this column, which stands above or below them past something
    // that lies across the page: each may be a line of it and has its row to
    // itself. `full` is set when one of them is a full line of the column,
    // or ends flush at its right edge.
    bool linesOfColumn(const std::vector<size_t>& lines, const Column& column, bool& full) {
        if (lines.empty()) return true;
        budget_ -= static_cast<long>(lines.size());
        std::vector<size_t> down = lines;
        std::stable_sort(down.begin(), down.end(), [&](size_t a, size_t b) { return segments[a].base > segments[b].base; });
        std::vector<int> rows;
        for (size_t k = 0; k < down.size(); ++k) {
            const Segment& s = segments[down[k]];
            if (!inColumn(s, column)) return false;
            rows.push_back(rowOf_[down[k]]);
            if (k + 1 < down.size()) {
                full = full || s.to + 0.5 * s.size + segments[down[k + 1]].firstWord > column.edge;
            } else {
                full = full || s.to > column.edge - 0.15 * s.size;
            }
        }
        std::sort(rows.begin(), rows.end());
        return std::adjacent_find(rows.begin(), rows.end()) == rows.end();
    }

    // How many segments lie over each stretch along the lines, from where
    // the first of them starts to where the last ends.
    struct Stretch {
        double from, to;
        int cover;
    };
    std::vector<Stretch> stretchesOf(const std::vector<size_t>& ids) const {
        std::vector<std::pair<double, int>> ends;
        for (size_t id : ids) {
            ends.push_back({segments[id].from, 1});
            ends.push_back({segments[id].to, -1});
        }
        std::sort(ends.begin(), ends.end());
        std::vector<Stretch> stretches;
        int cover = 0;
        for (size_t k = 0; k < ends.size(); ++k) {
            if (k > 0 && ends[k].first > ends[k - 1].first) stretches.push_back({ends[k - 1].first, ends[k].first, cover});
            cover += ends[k].second;
        }
        return stretches;
    }

    void order(const std::vector<size_t>& ids, int depth, std::vector<size_t>& out) {
        if (ids.empty()) return;
        budget_ -= static_cast<long>(ids.size());
        if (budget_ > 0 && depth < kDeepest) {
            const std::vector<Stretch> stretches = stretchesOf(ids);
            // Whether a band of white was found with several lines on each
            // side that could not be told to be columns.
            bool doubt = false;
            if (ids.size() >= 5 && takeApart(ids, stretches, depth, out, doubt)) return;

            // One column, or nothing that says. A band of white that was
            // not taken for the room between columns has a table on its two
            // sides, or labels and what they name, or text that gives no
            // sign of being columns (short blocks, a script written without
            // spaces): those are best left as they were drawn, which is
            // mostly right, where sorting them by height would shuffle two
            // columns into each other. Without such a band, the part is read
            // from the top down where it is running text or has, in nearly
            // every row, one piece of text. Pieces that are all in one row
            // are read from left to right.
            bool band = doubt;
            for (const Stretch& s : stretches) band = band || (s.cover == 0 && s.to - s.from >= kGutter * em);
            const std::vector<std::vector<size_t>> rows = rowsOf(ids);
            size_t alone = 0;
            for (const std::vector<size_t>& row : rows) alone += row.size() == 1 ? 1 : 0;
            if (rows.size() == 1 || (!band && (5 * alone >= 4 * rows.size() || runningText(ids)))) {
                for (const std::vector<size_t>& row : rows) out.insert(out.end(), row.begin(), row.end());
                return;
            }
        }
        out.insert(out.end(), ids.begin(), ids.end());
    }

    // Looks for a band of white between columns in a part of the page and,
    // when there is one, puts the part in order by it. The bands with the
    // fewest lines across them are tried first, the wider before the
    // narrower.
    bool takeApart(const std::vector<size_t>& ids, const std::vector<Stretch>& stretches, int depth, std::vector<size_t>& out,
                   bool& doubt) {
        std::vector<int> covers;
        for (const Stretch& s : stretches) covers.push_back(s.cover);
        std::sort(covers.begin(), covers.end());
        covers.erase(std::unique(covers.begin(), covers.end()), covers.end());
        // A band has text on both its sides: something ends before it and
        // something starts after it.
        double firstEnd = segments[ids.front()].to, lastStart = segments[ids.front()].from;
        for (size_t id : ids) {
            firstEnd = std::min(firstEnd, segments[id].to);
            lastStart = std::max(lastStart, segments[id].from);
        }

        std::vector<std::vector<size_t>> rows;
        int tries = 0;
        for (int most : covers) {
            if (static_cast<size_t>(most) + 4 > ids.size()) break;
            // The gaps that no more than `most` segments lie over, and that
            // the gaps with fewer did not have already.
            std::vector<std::pair<double, double>> gaps;
            for (size_t k = 0; k < stretches.size();) {
                if (stretches[k].cover > most) {
                    ++k;
                    continue;
                }
                size_t end = k;
                bool isNew = false;
                for (; end < stretches.size() && stretches[end].cover <= most; ++end) isNew = isNew || stretches[end].cover == most;
                if (isNew && stretches[end - 1].to - stretches[k].from >= kGutter * em && firstEnd <= stretches[k].from + 1e-6 &&
                    lastStart >= stretches[end - 1].to - 1e-6) {
                    gaps.push_back({stretches[k].from, stretches[end - 1].to});
                }
                k = end;
            }
            std::stable_sort(gaps.begin(), gaps.end(), [](const std::pair<double, double>& a, const std::pair<double, double>& b) {
                return a.second - a.first > b.second - b.first;
            });
            for (const std::pair<double, double>& gap : gaps) {
                if (++tries > kTries || budget_ <= 0) return false;
                budget_ -= static_cast<long>(ids.size());
                if (takeApartAt(ids, gap.first, gap.second, rows, depth, out, doubt)) return true;
            }
        }
        return false;
    }

    // Tries one band of white, from `from` to `to` along the lines. Lines
    // may lie across it: the rows they are in cut the part into parts above
    // and below them, and each stretch of rows without such a line is judged
    // by itself. One that is columns is read column by column, and one of
    // them at least has to be; the others are put in order on their own.
    //
    // A row at the very top or bottom of the columns that stands apart from
    // them is a running head or foot, or a line of footnotes: it is read
    // before the columns or after them, not as the first line of one column
    // and the first of the next.
    bool takeApartAt(const std::vector<size_t>& ids, double from, double to, std::vector<std::vector<size_t>>& rows, int depth,
                     std::vector<size_t>& out, bool& doubt) {
        const double slack = 1e-6;
        const double kApart = 2.0;   // so many times the usual distance between rows
        bool anyLeft = false, anyRight = false;
        for (size_t id : ids) {
            anyLeft = anyLeft || segments[id].to <= from + slack;
            anyRight = anyRight || segments[id].from >= to - slack;
        }
        if (!anyLeft || !anyRight) return false;

        if (rows.empty()) rows = rowsOf(ids);
        std::vector<char> crossed(rows.size(), 0);
        std::vector<double> base(rows.size(), 0);
        for (size_t r = 0; r < rows.size(); ++r) {
            base[r] = segments[rows[r].front()].base;
            for (size_t id : rows[r]) {
                base[r] = std::max(base[r], segments[id].base);
                if (segments[id].to > from + slack && segments[id].from < to - slack) crossed[r] = 1;
            }
        }
        // The last line of a caption or an abstract is often too short to
        // reach across the band. It is a line of what lies across all the
        // same, not the first line of the column under it: a line alone in
        // its row, straight under a line that lies across, in the same type
        // and starting where that starts or left of it by no more than the
        // first line of a paragraph is set in.
        for (size_t r = 1; r < rows.size(); ++r) {
            if (crossed[r] || !crossed[r - 1] || rows[r].size() != 1) continue;
            const Segment& s = segments[rows[r].front()];
            for (size_t id : rows[r - 1]) {
                const Segment& above = segments[id];
                if (above.to > from + slack && above.from < to - slack && std::fabs(above.size - s.size) <= 0.02 * s.size &&
                    above.base - s.base <= 1.6 * s.size && s.from <= above.from + 0.3 * s.size &&
                    s.from >= above.from - 2.5 * s.size && s.to <= above.to + 0.3 * s.size) {
                    crossed[r] = 1;
                }
            }
        }

        struct Part {
            std::vector<size_t> all, left, right;
            size_t top = 0, bottom = 0;   // its rows
            bool columns = false, row = false;
        };
        std::vector<Part> parts;
        auto addRows = [&](size_t r0, size_t r1) {   // each a part of its own, read from left to right
            for (size_t r = r0; r < r1; ++r) {
                Part part;
                part.all = rows[r];
                part.row = true;
                parts.push_back(std::move(part));
            }
        };
        // The part made of the rows from `top` to before `bottom`, with its
        // two sides where no line of it lies across the band.
        auto partOf = [&](size_t top, size_t bottom, bool sides) {
            Part part;
            part.top = top;
            part.bottom = bottom;
            for (size_t r = top; r < bottom; ++r) part.all.insert(part.all.end(), rows[r].begin(), rows[r].end());
            std::sort(part.all.begin(), part.all.end());
            for (size_t id : part.all) {
                if (sides) (segments[id].to <= from + slack ? part.left : part.right).push_back(id);
            }
            return part;
        };
        bool any = false;
        for (size_t r0 = 0; r0 < rows.size();) {
            size_t r1 = r0;
            while (r1 < rows.size() && crossed[r1] == crossed[r0]) ++r1;
            size_t top = r0, bottom = r1;
            double usual = 0;
            if (!crossed[r0] && r1 - r0 >= 6) {
                // The usual distance from one row to the next, among the
                // distances that are a line apart at least.
                std::vector<double> steps;
                for (size_t r = r0; r + 1 < r1; ++r) {
                    if (base[r] - base[r + 1] >= 0.6 * em) steps.push_back(base[r] - base[r + 1]);
                }
                if (steps.size() >= 4) {
                    std::nth_element(steps.begin(), steps.begin() + static_cast<long>(steps.size() / 2), steps.end());
                    usual = steps[steps.size() / 2];
                    for (int k = 0; k < 2 && bottom - top >= 5 && base[top] - base[top + 1] > kApart * usual; ++k) ++top;
                    for (int k = 0; k < 2 && bottom - top >= 5 && base[bottom - 2] - base[bottom - 1] > kApart * usual; ++k) --bottom;
                }
            }
            Part part = partOf(top, bottom, !crossed[r0]);
            if (!crossed[r0]) {
                part.columns = !part.left.empty() && !part.right.empty() && columns(part.left, part.right);
                any = any || part.columns;
            }
            if (part.columns && usual > 0) {
                // More rows than those two may stand apart at the top or the
                // bottom of the columns: the labels in a figure that lies
                // across them, above its caption. Rows that stand apart
                // together are no rows of the columns when half of them
                // cannot be lines of the columns, by where they start and
                // end or by being two to a row on one side. Their type does
                // not tell: footnotes are set smaller than the text and are
                // lines of their column. Such rows are read one after the
                // other, each from left to right.
                const Column sides[2] = {columnOf(part.left), columnOf(part.right)};
                auto outside = [&](size_t first, size_t end) {
                    size_t count = 0;
                    for (size_t r = first; r < end; ++r) {
                        int onSide[2] = {0, 0};
                        bool out = false;
                        for (size_t id : rows[r]) {
                            const int side = segments[id].to <= from + slack ? 0 : 1;
                            out = out || ++onSide[side] > 1 || !inColumn(segments[id], sides[side], false);
                        }
                        count += out ? 1 : 0;
                    }
                    return 2 * count >= end - first;
                };
                for (;;) {
                    size_t cut = bottom;
                    for (size_t r = bottom - 1; r > top && cut == bottom; --r) {
                        if (base[r - 1] - base[r] > kApart * usual) cut = r;
                    }
                    if (cut == bottom || cut - top < 5 || !outside(cut, bottom)) break;
                    bottom = cut;
                }
                for (;;) {
                    size_t cut = top;
                    for (size_t r = top + 1; r < bottom && cut == top; ++r) {
                        if (base[r - 1] - base[r] > kApart * usual) cut = r;
                    }
                    if (cut == top || bottom - cut < 5 || !outside(top, cut)) break;
                    top = cut;
                }
                if (top != part.top || bottom != part.bottom) {
                    part = partOf(top, bottom, true);
                    part.columns = true;
                }
            }
            if (!crossed[r0] && !part.columns) {
                // Several lines on each side, and neither side a narrow
                // strip of numbers or marks: that may be columns after all.
                // (The rows of this stretch are numbered from `top`; three
                // of them on each side are several lines.)
                std::vector<char> hasLeft(bottom - top, 0), hasRight(bottom - top, 0);
                for (size_t id : part.left) hasLeft[static_cast<size_t>(rowOf_[id]) - top] = 1;
                for (size_t id : part.right) hasRight[static_cast<size_t>(rowOf_[id]) - top] = 1;
                auto wide = [&](const std::vector<size_t>& side) {
                    double low = segments[side.front()].from, high = segments[side.front()].to;
                    for (size_t id : side) {
                        low = std::min(low, segments[id].from);
                        high = std::max(high, segments[id].to);
                    }
                    return high - low;
                };
                if (std::count(hasLeft.begin(), hasLeft.end(), 1) >= 3 && std::count(hasRight.begin(), hasRight.end(), 1) >= 3) {
                    const double all = wide(part.all);
                    if (wide(part.left) >= 0.2 * all && wide(part.right) >= 0.2 * all) doubt = true;
                }
            }
            addRows(r0, top);
            parts.push_back(std::move(part));
            addRows(bottom, r1);
            r0 = r1;
        }
        if (!any) return false;

        // A few lines above or below something that lies across the page are
        // too few to be seen to be columns by themselves. They are, where
        // they are lines of the columns nearest to them. What stands far
        // from them in the same stretch of rows (the labels in a figure) is
        // then a part of its own.
        std::vector<size_t> seen;
        for (size_t p = 0; p < parts.size(); ++p) {
            if (parts[p].columns) seen.push_back(p);
        }
        std::vector<Part> fitted;
        for (size_t p = 0; p < parts.size(); ++p) {
            Part& part = parts[p];
            if (part.columns || (part.left.empty() && part.right.empty())) {
                fitted.push_back(part);   // (not moved: the columns are looked at again)
                continue;
            }
            size_t nearest = seen.front();
            for (size_t s : seen) {
                if ((s > p ? s - p : p - s) < (nearest > p ? nearest - p : p - nearest)) nearest = s;
            }
            const Column left = columnOf(parts[nearest].left), right = columnOf(parts[nearest].right);
            auto goesOn = [&](const Part& lines) {
                bool full = false;
                return linesOfColumn(lines.left, left, full) && linesOfColumn(lines.right, right, full) && full;
            };
            part.columns = goesOn(part);
            std::vector<Part> groups;
            bool some = false;
            for (size_t r = part.top; r < part.bottom && !part.columns; ++r) {
                if (r == part.top || base[r - 1] - base[r] > kFurthestLine * em) groups.emplace_back();
                for (size_t id : rows[r]) {
                    groups.back().all.push_back(id);
                    (segments[id].to <= from + slack ? groups.back().left : groups.back().right).push_back(id);
                }
            }
            for (Part& group : groups) {
                for (std::vector<size_t>* ids : {&group.all, &group.left, &group.right}) std::sort(ids->begin(), ids->end());
                group.columns = groups.size() > 1 && goesOn(group);
                some = some || group.columns;
            }
            if (some) {
                for (Part& group : groups) fitted.push_back(std::move(group));
            } else {
                fitted.push_back(std::move(part));
            }
        }
        parts = std::move(fitted);

        // From the top down: what lies across the page as it is, and each
        // part between column by column. So the columns above a figure that
        // lies across them are read, both of them, before the figure and the
        // columns under it, whatever order the file draws them in.
        rows.clear();   // of no use to the caller once the part is taken apart
        for (const Part& part : parts) {
            if (part.row) {
                out.insert(out.end(), part.all.begin(), part.all.end());
            } else if (part.columns) {
                order(part.left, depth + 1, out);
                order(part.right, depth + 1, out);
            } else {
                order(part.all, depth + 1, out);
            }
        }
        return true;
    }
};

// Whether text starts with a character of Chinese, Japanese or Korean.
bool writtenWithoutSpaces(std::string_view text) {
    if (text.size() < 3) return false;
    const unsigned char a = static_cast<unsigned char>(text[0]), b = static_cast<unsigned char>(text[1]),
                        c = static_cast<unsigned char>(text[2]);
    if (a >= 0xF0) return a == 0xF0 && b >= 0xA0;   // U+20000 and beyond: the rarer ideographs
    if (a < 0xE2 || a > 0xEF) return false;
    const char32_t ch = (static_cast<char32_t>(a & 0x0F) << 12) | (static_cast<char32_t>(b & 0x3F) << 6) | (c & 0x3F);
    return (ch >= 0x2E80 && ch <= 0x9FFF) || (ch >= 0xAC00 && ch <= 0xD7AF) || (ch >= 0xF900 && ch <= 0xFAFF) ||
           (ch >= 0xFF00 && ch <= 0xFFEF);
}

// Puts the lines of the page in the order they are read in. Only the lines
// that run the way most of the page's text runs are ordered; text at other
// angles stays behind the line it was drawn after.
void putInReadingOrder(std::vector<Item>& items) {
    const double kSameAngle = 0.02;   // as for mending lines
    const double kColumnGap = 1.0;    // a gap this wide in a line, in ems, may be the room between columns
    const size_t kMost = 20000;       // more pieces than this are left as they are drawn

    struct Line {
        size_t begin = 0, end = 0;
        double angle = 0;
        bool sound = true, main = false;
    };
    std::vector<Line> lines;
    for (size_t begin = 0; begin < items.size();) {
        Line line;
        line.begin = begin;
        line.end = begin + 1;
        while (line.end < items.size() && !items[line.end].lineStart) ++line.end;
        line.angle = std::atan2(items[begin].uy, items[begin].ux);
        for (size_t i = line.begin; i < line.end; ++i) {
            if (!items[i].sound) line.sound = false;
        }
        lines.push_back(line);
        begin = line.end;
    }
    if (lines.size() < 2) return;

    // The way most of the text runs: the lines of one direction that have
    // the most glyphs between them.
    std::vector<size_t> byAngle;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].sound) byAngle.push_back(i);
    }
    std::sort(byAngle.begin(), byAngle.end(), [&](size_t a, size_t b) { return lines[a].angle < lines[b].angle; });
    size_t mainFrom = 0, mainTo = 0, mainGlyphs = 0;
    for (size_t a0 = 0; a0 < byAngle.size();) {
        size_t a1 = a0 + 1, glyphs = lines[byAngle[a0]].end - lines[byAngle[a0]].begin;
        for (; a1 < byAngle.size() && lines[byAngle[a1]].angle - lines[byAngle[a1 - 1]].angle <= kSameAngle; ++a1) {
            glyphs += lines[byAngle[a1]].end - lines[byAngle[a1]].begin;
        }
        if (glyphs > mainGlyphs) {
            mainFrom = a0;
            mainTo = a1;
            mainGlyphs = glyphs;
        }
        a0 = a1;
    }
    if (mainTo - mainFrom < 2) return;
    const double cx = items[lines[byAngle[mainFrom]].begin].ux, cy = items[lines[byAngle[mainFrom]].begin].uy;
    for (size_t k = mainFrom; k < mainTo; ++k) lines[byAngle[k]].main = true;

    // The page in drawing order as units: the segments of the lines that
    // are ordered, and the other lines whole.
    struct Unit {
        size_t first = 0, count = 0;
        bool segment = false;
    };
    std::vector<Unit> units;
    ReadingOrder page;
    for (const Line& line : lines) {
        if (!line.main) {
            units.push_back({line.begin, line.end - line.begin, false});
            continue;
        }
        bool inWord = false;
        double firstWordEnd = 0;
        for (size_t i = line.begin; i < line.end; ++i) {
            const Item& item = items[i];
            const double from = item.startX * cx + item.startY * cy, to = item.endX * cx + item.endY * cy;
            if (i == line.begin || (item.afterGlyph && item.gap >= kColumnGap)) {
                Segment segment;
                segment.first = i;
                segment.from = std::min(from, to);
                segment.to = std::max(from, to);
                segment.base = -item.startX * cy + item.startY * cx;
                page.segments.push_back(segment);
                units.push_back({i, 0, true});
                inWord = false;
                firstWordEnd = segment.from;
            }
            Segment& segment = page.segments.back();
            ++segment.count;
            ++units.back().count;
            segment.from = std::min({segment.from, from, to});
            segment.to = std::max({segment.to, from, to});
            segment.size = std::max(segment.size, item.em);
            if (item.space) {
                inWord = false;
            } else {
                // In the scripts that are written without spaces a line can
                // be broken after any character, so each is a word here.
                if (!inWord || (item.afterGlyph && item.gap > kWordGap && i != segment.first) || writtenWithoutSpaces(item.text())) {
                    ++segment.words;
                }
                inWord = true;
                if (segment.words == 1) firstWordEnd = std::max({firstWordEnd, from, to});
            }
            segment.firstWord = firstWordEnd - segment.from;
        }
    }
    if (page.segments.size() < 2 || page.segments.size() > kMost) return;
    std::vector<double> sizes;
    for (const Segment& segment : page.segments) sizes.push_back(segment.size);
    std::nth_element(sizes.begin(), sizes.begin() + static_cast<long>(sizes.size() / 2), sizes.end());
    page.em = sizes[sizes.size() / 2];

    const std::vector<size_t> order = page.order();
    bool asDrawn = order.size() == page.segments.size();
    for (size_t k = 0; asDrawn && k < order.size(); ++k) asDrawn = order[k] == k;
    if (asDrawn || order.size() != page.segments.size()) return;

    // The items again: each segment in its new place, and behind it the
    // lines of other directions that were drawn after it. Whether a segment
    // goes on the line of what is now before it is judged afresh.
    const size_t none = static_cast<size_t>(-1);
    std::vector<std::vector<size_t>> behind(page.segments.size());   // units, by the segment they follow
    std::vector<size_t> atStart, unitOf(page.segments.size());
    size_t segment = none;
    for (size_t u = 0; u < units.size(); ++u) {
        if (units[u].segment) {
            segment = segment == none ? 0 : segment + 1;
            unitOf[segment] = u;
        } else {
            (segment == none ? atStart : behind[segment]).push_back(u);
        }
    }
    std::vector<Item> ordered;
    ordered.reserve(items.size());
    auto place = [&](const Unit& unit) {
        for (size_t i = unit.first; i < unit.first + unit.count; ++i) {
            Item item = std::move(items[i]);
            if (i == unit.first && unit.segment) {
                // Read the item before it now, before the vector may move it.
                if (ordered.empty()) {
                    setAfter(item, nullptr);
                } else {
                    const Item before = ordered.back();
                    setAfter(item, &before);
                }
            }
            ordered.push_back(std::move(item));
        }
    };
    for (size_t u : atStart) place(units[u]);
    for (size_t s : order) {
        place(units[unitOf[s]]);
        for (size_t u : behind[s]) place(units[u]);
    }
    items = std::move(ordered);
}

}  // namespace

std::string runText(const TextRun& run) {
    std::string out;
    for (const Glyph& g : run.glyphs) appendGlyphText(out, run, g);
    return out;
}

std::string extractText(const DisplayList& list) {
    std::string out;
    for (char32_t c : pageText(list).text) appendUtf8(out, c);
    return out;
}

PageText pageText(const DisplayList& list) {
    // First the glyphs in drawing order, each with how far it is from the one
    // before; then the lines that were drawn in pieces put together, and the
    // lines put in the order they are read in; then, line by line, where the
    // gaps are spaces.
    std::vector<Item> items;
    size_t glyphs = 0;
    for (const TextRun& run : list.runs) glyphs += run.glyphs.size();
    items.reserve(glyphs);
    static const std::string none;

    for (const TextRun& run : list.runs) {
        const double em = std::hypot(run.c, run.d);       // glyph height on the page
        const double across = std::hypot(run.a, run.b);   // one em along the baseline
        if (!(em > 0) || !(across > 0)) continue;
        // The way the line runs: along the baseline, or in vertical writing
        // down the y axis of the text, where a column is what a line is.
        const double ux = run.vertical ? -run.c / em : run.a / across, uy = run.vertical ? -run.d / em : run.b / across;

        for (const Glyph& g : run.glyphs) {
            Item item;
            const std::string& fontText = run.font ? run.font->textOf(g.code, g.codeBytes) : none;
            if (!fontText.empty()) {
                item.fontText = fontText.data();
                item.textLength = static_cast<uint32_t>(fontText.size());
            } else {
                std::string character;
                appendUtf8(character, g.unicode ? g.unicode : 0xFFFD);
                character.copy(item.character, sizeof item.character);
                item.textLength = static_cast<uint32_t>(character.size());
            }
            item.space = item.text() == " " || item.text() == "\xC2\xA0";
            item.run = static_cast<size_t>(&run - list.runs.data());
            item.glyph = static_cast<size_t>(&g - run.glyphs.data());
            item.em = em;
            item.ux = ux;
            item.uy = uy;
            // Where the text position was for this glyph: its origin, or in
            // vertical writing the point on it that the font names.
            const double startX = g.x + (g.vx * run.a + g.vy * run.c) / 1000.0;
            const double startY = g.y + (g.vx * run.b + g.vy * run.d) / 1000.0;
            // Character and word spacing belong to the glyph's advance: they
            // spread the letters out and are not gaps between words.
            const double advance = (run.vertical ? g.advance + g.spacing : g.width + g.spacing) / 1000.0;
            item.startX = startX;
            item.startY = startY;
            item.endX = startX + advance * (run.vertical ? run.c : run.a);
            item.endY = startY + advance * (run.vertical ? run.d : run.b);
            for (double v : {item.startX, item.startY, item.endX, item.endY, item.em, item.ux, item.uy}) {
                if (!(std::fabs(v) < 1e12)) item.sound = false;
            }
            setAfter(item, items.empty() ? nullptr : &items.back());
            items.push_back(std::move(item));
        }
    }

    mendLines(items);
    putInReadingOrder(items);

    PageText page;
    std::u32string& out = page.text;
    const PageText::Source putIn;
    auto add = [&](char32_t c, PageText::Source from) {
        out += c;
        page.source.push_back(from);
    };
    auto dropLast = [&] {
        out.pop_back();
        page.source.pop_back();
    };
    for (size_t begin = 0; begin < items.size();) {
        size_t end = begin + 1;
        while (end < items.size() && !items[end].lineStart) ++end;
        // Letter spacing is judged within each operator, where a TJ array
        // does it, and failing that over the whole line, for text that is
        // placed letter by letter.
        const double lineGap = letterGap(items, begin, end);
        std::vector<double> usual(end - begin, lineGap);
        for (size_t from = begin; from < end;) {
            size_t to = from + 1;
            while (to < end && items[to].run == items[from].run) ++to;
            // A line that one operator drew has been judged already.
            const double gap = from == begin && to == end ? lineGap : letterGap(items, from, to);
            for (size_t i = from; i < to && gap > 0; ++i) usual[i - begin] = gap;
            from = to;
        }

        while (!out.empty() && out.back() == ' ') dropLast();
        if (!out.empty() && out.back() != '\n') add('\n', putIn);
        for (size_t i = begin; i < end; ++i) {
            const Item& item = items[i];
            const PageText::Source from{static_cast<int32_t>(item.run), static_cast<int32_t>(item.glyph)};
            const bool atLineStart = out.empty() || out.back() == '\n';
            if (item.space) {
                if (!atLineStart && out.back() != ' ') add(' ', from);
                continue;
            }
            // The first glyph of an operator is as far from the text before
            // it as the page put it; letter spacing is not part of that gap.
            const bool sameRun = i > begin && items[i - 1].run == item.run;
            const double letters = sameRun || lineGap > 0 ? usual[i - begin] : 0;
            if (item.afterGlyph && item.gap - letters > kWordGap && !atLineStart && out.back() != ' ') add(' ', putIn);
            for (char32_t c : decodeUtf8(item.text())) add(c, from);
        }
        begin = end;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\n')) dropLast();
    if (!out.empty()) add('\n', putIn);
    return page;
}

}  // namespace minipdf::pdf
