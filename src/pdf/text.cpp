#include "pdf/text.h"

#include <algorithm>
#include <cmath>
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

struct Item {
    std::string text;
    bool space = false;      // a space character of the file's own
    bool lineStart = false;  // the page moved to another line before it
    bool afterGlyph = false; // on the same line as the item before it
    double gap = 0;          // from where the item before ended to this one, in ems
    size_t run = 0;          // the text-showing operator it came from
};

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

}  // namespace

std::string runText(const TextRun& run) {
    std::string out;
    for (const Glyph& g : run.glyphs) appendGlyphText(out, run, g);
    return out;
}

std::string extractText(const DisplayList& list) {
    // First the glyphs in drawing order, each with how far it is from the one
    // before; then, line by line, where the gaps are spaces.
    std::vector<Item> items;
    bool havePrevious = false;
    double endX = 0, endY = 0;      // where the previous glyph's advance ended
    double prevUx = 1, prevUy = 0;  // the direction its line runs in
    double prevEm = 0;

    for (const TextRun& run : list.runs) {
        const double em = std::hypot(run.c, run.d);       // glyph height on the page
        const double across = std::hypot(run.a, run.b);   // one em along the baseline
        if (!(em > 0) || !(across > 0)) continue;
        // The way the line runs: along the baseline, or in vertical writing
        // down the y axis of the text, where a column is what a line is.
        const double ux = run.vertical ? -run.c / em : run.a / across, uy = run.vertical ? -run.d / em : run.b / across;

        for (const Glyph& g : run.glyphs) {
            Item item;
            appendGlyphText(item.text, run, g);
            item.space = item.text == " " || item.text == "\xC2\xA0";
            item.run = static_cast<size_t>(&run - list.runs.data());
            // Where the text position was for this glyph: its origin, or in
            // vertical writing the point on it that the font names.
            const double startX = g.x + (g.vx * run.a + g.vy * run.c) / 1000.0;
            const double startY = g.y + (g.vx * run.b + g.vy * run.d) / 1000.0;
            if (havePrevious) {
                const double dx = (startX - endX) * ux + (startY - endY) * uy;    // along the line
                const double dy = -(startX - endX) * uy + (startY - endY) * ux;   // across it
                const double size = std::max(em, prevEm);
                const bool sameDirection = ux * prevUx + uy * prevUy > 0.95;
                item.lineStart = !sameDirection || std::fabs(dy) > 0.6 * size || dx < -0.5 * size;
                item.afterGlyph = !item.lineStart;
                item.gap = dx / em;
            } else {
                item.lineStart = true;
            }
            items.push_back(std::move(item));
            // Character and word spacing belong to the glyph's advance: they
            // spread the letters out and are not gaps between words.
            if (run.vertical) {
                const double advance = (g.advance + g.spacing) / 1000.0;
                endX = startX + advance * run.c;
                endY = startY + advance * run.d;
            } else {
                const double advance = (g.width + g.spacing) / 1000.0;
                endX = startX + advance * run.a;
                endY = startY + advance * run.b;
            }
            prevUx = ux;
            prevUy = uy;
            prevEm = em;
            havePrevious = true;
        }
    }

    std::string out;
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
            const double gap = letterGap(items, from, to);
            for (size_t i = from; i < to && gap > 0; ++i) usual[i - begin] = gap;
            from = to;
        }

        while (!out.empty() && out.back() == ' ') out.pop_back();
        if (!out.empty() && out.back() != '\n') out += '\n';
        for (size_t i = begin; i < end; ++i) {
            const Item& item = items[i];
            const bool atLineStart = out.empty() || out.back() == '\n';
            if (item.space) {
                if (!atLineStart && out.back() != ' ') out += ' ';
                continue;
            }
            // The first glyph of an operator is as far from the text before
            // it as the page put it; letter spacing is not part of that gap.
            const bool sameRun = i > begin && items[i - 1].run == item.run;
            const double letters = sameRun || lineGap > 0 ? usual[i - begin] : 0;
            if (item.afterGlyph && item.gap - letters > kWordGap && !atLineStart && out.back() != ' ') out += ' ';
            out += item.text;
        }
        begin = end;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\n')) out.pop_back();
    if (!out.empty()) out += '\n';
    return out;
}

}  // namespace minipdf::pdf
