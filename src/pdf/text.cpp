#include "pdf/text.h"

#include <algorithm>
#include <cmath>

#include "base/utf8.h"

namespace minipdf::pdf {

std::string runText(const TextRun& run) {
    std::string out;
    for (const Glyph& g : run.glyphs) appendUtf8(out, g.unicode ? g.unicode : 0xFFFD);
    return out;
}

std::string extractText(const DisplayList& list) {
    std::string out;
    bool havePrevious = false;
    double endX = 0, endY = 0;    // where the previous glyph's advance ended
    double prevUx = 1, prevUy = 0;  // its baseline direction
    double prevEm = 0;

    for (const TextRun& run : list.runs) {
        const double em = std::hypot(run.c, run.d);       // glyph height on the page
        const double along = std::hypot(run.a, run.b);    // one em along the baseline
        if (!(em > 0) || !(along > 0)) continue;
        const double ux = run.a / along, uy = run.b / along;

        for (const Glyph& g : run.glyphs) {
            const bool isSpace = g.unicode == ' ' || g.unicode == 0xA0;
            if (havePrevious) {
                const double dx = (g.x - endX) * ux + (g.y - endY) * uy;    // along the baseline
                const double dy = -(g.x - endX) * uy + (g.y - endY) * ux;   // across it
                const double size = std::max(em, prevEm);
                const bool sameDirection = ux * prevUx + uy * prevUy > 0.95;
                const bool atLineStart = out.empty() || out.back() == '\n';
                if (!sameDirection || std::fabs(dy) > 0.6 * size || dx < -0.5 * size) {
                    while (!out.empty() && out.back() == ' ') out.pop_back();
                    if (!out.empty() && out.back() != '\n') out += '\n';
                } else if (dx > 0.2 * em && !isSpace && !atLineStart && out.back() != ' ') {
                    out += ' ';
                }
            }
            if (isSpace) {
                if (!out.empty() && out.back() != ' ' && out.back() != '\n') out += ' ';
            } else {
                appendUtf8(out, g.unicode ? g.unicode : 0xFFFD);
            }
            endX = g.x + g.width / 1000.0 * run.a;
            endY = g.y + g.width / 1000.0 * run.b;
            prevUx = ux;
            prevUy = uy;
            prevEm = em;
            havePrevious = true;
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\n')) out.pop_back();
    if (!out.empty()) out += '\n';
    return out;
}

}  // namespace minipdf::pdf
