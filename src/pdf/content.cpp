#include "pdf/content.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "base/geometry.h"
#include "pdf/document.h"
#include "pdf/error.h"
#include "pdf/lexer.h"
#include "pdf/parser.h"

namespace minipdf::pdf {

namespace {

const size_t kMaxOperands = 4096;
const size_t kMaxStateDepth = 256;
const size_t kMaxWarnings = 20;
// Each clipping shape costs a mask the size of the page when it is drawn.
const size_t kMaxTextClips = 64;
// How far from the origin a point of a path may lie, in page units: far
// beyond any page, and near enough that every zoom leaves it a number.
const double kMaxPathCoordinate = 1e9;

// Kinds of content that are read but not drawn yet, as `dump` names them.
const char* const kPatterned = "shapes filled with a pattern";
const char* const kPatternedLines = "lines drawn with a pattern";
// And what is drawn, but not as the file asks.
const char* const kDashed = "dashes of lines (the lines are drawn solid)";
const char* const kEnds = "round or square ends of lines (the ends are cut off where the path ends)";
const char* const kLimit = "limits for pointed corners other than ten line widths (ten is kept)";

// Operators are at most three characters; packing them into an integer lets
// the interpreter switch on them.
constexpr uint32_t op(const char* s) {
    uint32_t v = 0;
    for (int i = 0; s[i] != 0; ++i) v |= static_cast<uint32_t>(static_cast<unsigned char>(s[i])) << (8 * i);
    return v;
}

uint32_t pack(std::string_view s) {
    if (s.empty() || s.size() > 3) return 0;
    uint32_t v = 0;
    for (size_t i = 0; i < s.size(); ++i) v |= static_cast<uint32_t>(static_cast<unsigned char>(s[i])) << (8 * i);
    return v;
}

uint8_t toByte(double v) {
    if (!(v > 0)) return 0;
    if (v >= 1) return 255;
    return static_cast<uint8_t>(v * 255 + 0.5);
}

// The graphics state that q saves and Q restores. The text matrices are not
// part of it.
struct State {
    Matrix ctm;
    Color fill, stroke;
    // The fill colour is a pattern, which is not a colour that can be
    // painted with yet: `fill` is then still the colour before it.
    bool fillIsPattern = false, strokeIsPattern = false;
    double lineWidth = 1;
    LineJoin join = LineJoin::Miter;
    // Asked for by J, M and d, which are read but not followed yet: ends
    // other than the default ones (cut off where the line ends), another
    // limit for pointed corners than ten line widths, and dashes.
    bool otherEnds = false, otherLimit = false, dashed = false;
    int clip = -1;  // an entry of DisplayList::clips
    std::shared_ptr<const Font> font;
    std::string fontName;
    double size = 0;
    double charSpace = 0, wordSpace = 0, hScale = 1, leading = 0, rise = 0;
    int renderMode = 0;
};

class Interpreter {
public:
    Interpreter(Document& doc, const Document::Page& page, PageContent& out)
        : doc_(doc), resources_(page.resources), out_(out) {}

    void run(std::string_view content) {
        Lexer lexer(content);
        for (;;) {
            Token t = lexer.next();
            if (t.type == Tok::Eof) break;
            if (t.type != Tok::Keyword) {
                // A run of operands this long is not content; drop it rather than grow.
                if (operands_.size() >= kMaxOperands) operands_.clear();
                operands_.push_back(t);
                continue;
            }
            ++out_.operators;
            if (t.text == "BI") inlineImage(lexer);
            else execute(t.text);
            operands_.clear();
        }
        for (const auto& [name, count] : unmapped_) {
            // Drawn from the font's program they look as they should, and
            // only their text is missing: nothing to say next to the page.
            const bool drawn = out_.fonts[name]->drawnFromProgram();
            const std::string message = nameOf(name, *out_.fonts[name]) + ": " + std::to_string(count) +
                                        (count == 1 ? " character on this page is" : " characters on this page are") +
                                        " not in its /ToUnicode map: " +
                                        (drawn ? "their text cannot be read" : "shown as boxes, and their text cannot be read");
            warn(message);
            if (!drawn && out_.fontTrouble.empty()) out_.fontTrouble = message;
        }
        for (const auto& [name, skipped] : skipped_) {
            const std::string message = nameOf(name, *out_.fonts[name]) + ": " + std::to_string(skipped.count) +
                                        (skipped.count == 1 ? " code on this page is" : " codes on this page are") +
                                        " not in its CMap (the first is <" + skipped.first + ">); skipped";
            warn(message);
            if (out_.fontTrouble.empty()) out_.fontTrouble = message;
        }
    }

private:
    void warn(const std::string& message) {
        if (out_.warnings.size() < kMaxWarnings) out_.warnings.push_back(message);
        else if (out_.warnings.size() == kMaxWarnings) out_.warnings.push_back("(more warnings not listed)");
    }

    // The last `n` operands as numbers.
    bool numbers(double* v, size_t n, std::string_view name) {
        if (operands_.size() < n) {
            warn("operator " + std::string(name) + " has too few operands; skipped");
            return false;
        }
        const size_t first = operands_.size() - n;
        for (size_t i = 0; i < n; ++i) {
            const Token& t = operands_[first + i];
            if (!t.isNumber()) {
                warn("operator " + std::string(name) + " has an operand that is not a number; skipped");
                return false;
            }
            v[i] = t.r;
        }
        return true;
    }

    void execute(std::string_view name) {
        double v[6];
        Point p[4];
        switch (pack(name)) {
            // Graphics state.
            case op("q"):
                if (stack_.size() < kMaxStateDepth) stack_.push_back(s_);
                else ++unbalanced_;
                break;
            case op("Q"):
                if (unbalanced_ > 0) {
                    --unbalanced_;
                } else if (!stack_.empty()) {
                    s_ = std::move(stack_.back());
                    stack_.pop_back();
                }
                break;
            case op("cm"):
                if (numbers(v, 6, name)) s_.ctm = Matrix{v[0], v[1], v[2], v[3], v[4], v[5]}.then(s_.ctm);
                break;

            // Fill colour, and the stroke colour and line width that outlined
            // text is drawn with.
            case op("g"):
                if (numbers(v, 1, name)) setFill({toByte(v[0]), toByte(v[0]), toByte(v[0])});
                break;
            case op("rg"):
                if (numbers(v, 3, name)) setFill({toByte(v[0]), toByte(v[1]), toByte(v[2])});
                break;
            case op("k"):
                if (numbers(v, 4, name)) setFill(cmyk(v));
                break;
            case op("sc"): case op("scn"):
                s_.fillIsPattern = !operands_.empty() && operands_.back().type == Tok::Name;
                setFromComponents(s_.fill);
                break;
            case op("cs"):
                // In the Pattern colour space nothing is painted until a pattern is named.
                s_.fillIsPattern = !operands_.empty() && operands_.back().type == Tok::Name &&
                                   Lexer::nameOf(operands_.back()) == "Pattern";
                break;
            case op("G"):
                if (numbers(v, 1, name)) setStroke({toByte(v[0]), toByte(v[0]), toByte(v[0])});
                break;
            case op("RG"):
                if (numbers(v, 3, name)) setStroke({toByte(v[0]), toByte(v[1]), toByte(v[2])});
                break;
            case op("K"):
                if (numbers(v, 4, name)) setStroke(cmyk(v));
                break;
            case op("SC"): case op("SCN"):
                s_.strokeIsPattern = !operands_.empty() && operands_.back().type == Tok::Name;
                setFromComponents(s_.stroke);
                break;
            case op("CS"):
                s_.strokeIsPattern = !operands_.empty() && operands_.back().type == Tok::Name &&
                                     Lexer::nameOf(operands_.back()) == "Pattern";
                break;

            // The line that S draws and text is outlined with: its width,
            // and whether the file asks for more than is drawn yet.
            case op("w"):
                if (numbers(v, 1, name) && v[0] >= 0) s_.lineWidth = v[0];
                break;
            case op("J"):
                if (numbers(v, 1, name)) s_.otherEnds = v[0] != 0;
                break;
            case op("j"):
                if (numbers(v, 1, name)) {
                    if (v[0] == 0 || v[0] == 1 || v[0] == 2) s_.join = static_cast<LineJoin>(static_cast<int>(v[0]));
                    else warn("operator j asks for a kind of corner other than 0, 1 or 2; skipped");
                }
                break;
            case op("M"):
                if (numbers(v, 1, name)) s_.otherLimit = v[0] != 10;
                break;
            case op("d"):
                // [lengths] phase: dashed when any length is more than nothing.
                s_.dashed = false;
                for (size_t i = 0; i + 1 < operands_.size(); ++i) {
                    s_.dashed = s_.dashed || (operands_[i].isNumber() && operands_[i].r > 0);
                }
                break;

            // Text state.
            case op("BT"):
                tm_ = tlm_ = Matrix{};
                break;
            case op("ET"):
                endText();
                break;
            case op("Tf"):
                setFont(name);
                break;
            case op("Tc"):
                if (numbers(v, 1, name)) s_.charSpace = v[0];
                break;
            case op("Tw"):
                if (numbers(v, 1, name)) s_.wordSpace = v[0];
                break;
            case op("Tz"):
                if (numbers(v, 1, name)) s_.hScale = v[0] / 100;
                break;
            case op("TL"):
                if (numbers(v, 1, name)) s_.leading = v[0];
                break;
            case op("Ts"):
                if (numbers(v, 1, name)) s_.rise = v[0];
                break;
            case op("Tr"):
                if (numbers(v, 1, name)) s_.renderMode = static_cast<int>(std::clamp(v[0], 0.0, 7.0));
                break;

            // Text position.
            case op("Td"):
                if (numbers(v, 2, name)) moveLine(v[0], v[1]);
                break;
            case op("TD"):
                if (numbers(v, 2, name)) {
                    s_.leading = -v[1];
                    moveLine(v[0], v[1]);
                }
                break;
            case op("Tm"):
                if (numbers(v, 6, name)) tm_ = tlm_ = Matrix{v[0], v[1], v[2], v[3], v[4], v[5]};
                break;
            case op("T*"):
                moveLine(0, -s_.leading);
                break;

            // Text showing.
            case op("Tj"):
                showOperands(name);
                break;
            case op("TJ"):
                showOperands(name);
                break;
            case op("'"):
                moveLine(0, -s_.leading);
                showOperands(name);
                break;
            case op("\""):
                if (operands_.size() >= 3 && operands_[0].isNumber() && operands_[1].isNumber()) {
                    s_.wordSpace = operands_[0].r;
                    s_.charSpace = operands_[1].r;
                }
                moveLine(0, -s_.leading);
                showOperands(name);
                break;

            // Path building. A point goes through the matrix in force when
            // it is given, so the path is kept in page units.
            case op("m"):
                if (numbers(v, 2, name) && pathPoints(p, v, 1, name)) moveTo(p[0]);
                break;
            case op("l"):
                if (numbers(v, 2, name) && pathPoints(p, v, 1, name) && continuePath(name)) lineTo(p[0]);
                break;
            case op("c"):
                if (numbers(v, 6, name) && pathPoints(p, v, 3, name) && continuePath(name)) curveTo(p[0], p[1], p[2]);
                break;
            case op("v"):
                // The curve's first control point is the point it starts from.
                if (numbers(v, 4, name) && pathPoints(p, v, 2, name) && continuePath(name)) curveTo(current_, p[0], p[1]);
                break;
            case op("y"):
                // Its second control point is the point it ends at.
                if (numbers(v, 4, name) && pathPoints(p, v, 2, name) && continuePath(name)) curveTo(p[0], p[1], p[1]);
                break;
            case op("h"):
                closeSubpath();
                break;
            case op("re"):
                // x y width height: four corners and a close.
                if (numbers(v, 4, name)) {
                    const double corners[8] = {v[0], v[1], v[0] + v[2], v[1], v[0] + v[2], v[1] + v[3], v[0], v[1] + v[3]};
                    if (!pathPoints(p, corners, 4, name)) break;
                    moveTo(p[0]);
                    for (int i = 1; i < 4; ++i) lineTo(p[i]);
                    closeSubpath();
                }
                break;

            // Path painting: a fill, by the non-zero rule or with a star by
            // the even-odd rule; a line along the path; or the fill and
            // then the line over it. The small letters close the path first.
            case op("f"): case op("F"):
                fillPath(false);
                endPath();
                break;
            case op("f*"):
                fillPath(true);
                endPath();
                break;
            case op("S"):
                strokePath();
                endPath();
                break;
            case op("s"):
                closeSubpath();
                strokePath();
                endPath();
                break;
            case op("B"): case op("B*"):
                fillPath(name == "B*");
                strokePath();
                endPath();
                break;
            case op("b"): case op("b*"):
                closeSubpath();
                fillPath(name == "b*");
                strokePath();
                endPath();
                break;
            case op("n"):
                endPath();
                break;

            // Content that is read but not drawn yet, counted for the report.
            case op("W"): case op("W*"):
                ++out_.notDrawn["clipping paths"];
                break;
            case op("sh"):
                ++out_.notDrawn["shadings"];
                break;
            case op("Do"):
                drawXObject();
                break;

            // Marked content and the like: nothing to do.
            case op("ri"):
            case op("i"): case op("gs"): case op("BMC"): case op("BDC"): case op("EMC"): case op("MP"):
            case op("DP"): case op("BX"): case op("EX"): case op("d0"): case op("d1"):
                break;

            default:
                warn("unknown operator \"" + std::string(name.substr(0, 16)) + "\"; skipped");
                break;
        }
    }

    void setFill(Color color) {
        s_.fill = color;
        s_.fillIsPattern = false;
    }

    void setStroke(Color color) {
        s_.stroke = color;
        s_.strokeIsPattern = false;
    }

    // PDF's rule from DeviceCMYK to DeviceRGB: the black is added to each of
    // the three inks, and what an ink then lacks of 1 is the light it lets
    // through. (Multiplying the black in, (1 - c)(1 - k), is lighter wherever
    // an ink and the black are both there.)
    static Color cmyk(const double* v) {
        const double k = std::clamp(v[3], 0.0, 1.0);
        auto light = [k](double ink) { return toByte(1 - std::min(1.0, std::clamp(ink, 0.0, 1.0) + k)); };
        return {light(v[0]), light(v[1]), light(v[2])};
    }

    // sc/scn and SC/SCN give components in the current colour space. Colour
    // spaces are not tracked yet; the number of components tells grey, RGB
    // and CMYK apart.
    void setFromComponents(Color& color) {
        double v[4];
        size_t n = 0;
        for (const Token& t : operands_) {
            if (!t.isNumber() || n == 4) return;  // a pattern name, or not a device colour
            v[n++] = t.r;
        }
        if (n == 1) color = {toByte(v[0]), toByte(v[0]), toByte(v[0])};
        else if (n == 3) color = {toByte(v[0]), toByte(v[1]), toByte(v[2])};
        else if (n == 4) color = cmyk(v);
    }

    // `n` points of a path from the numbers that give them, in page units.
    // A point too far out to be a place on any page is refused, and the
    // operator with it, so that a path never holds a point that is not a
    // number.
    bool pathPoints(Point* p, const double* v, size_t n, std::string_view name) {
        for (size_t i = 0; i < n; ++i) {
            p[i] = s_.ctm.apply({v[2 * i], v[2 * i + 1]});
            if (!(std::fabs(p[i].x) <= kMaxPathCoordinate && std::fabs(p[i].y) <= kMaxPathCoordinate)) {
                warn("operator " + std::string(name) + " gives a point too far away to be on a page; skipped");
                return false;
            }
        }
        return true;
    }

    // Whether there is a point for a line or curve to start from. After a
    // subpath is closed, the next one starts where that one did.
    bool continuePath(std::string_view name) {
        if (!hasCurrent_) {
            warn("operator " + std::string(name) + " has no point to start from (the path has no m or re before it); skipped");
            return false;
        }
        if (subpathClosed_) moveTo(current_);
        return true;
    }

    void moveTo(Point p) {
        // A point that nothing was drawn from adds nothing to the path.
        if (!path_.ops.empty() && path_.ops.back() == font::Outline::Op::Move) {
            path_.points.back() = p;
        } else {
            path_.moveTo(p);
        }
        subpathStart_ = current_ = p;
        hasCurrent_ = true;
        subpathClosed_ = false;
    }

    void lineTo(Point p) {
        path_.lineTo(p);
        current_ = p;
    }

    void curveTo(Point control1, Point control2, Point end) {
        path_.cubicTo(control1, control2, end);
        current_ = end;
    }

    void closeSubpath() {
        if (!hasCurrent_ || subpathClosed_) return;
        path_.close();
        current_ = subpathStart_;
        subpathClosed_ = true;
    }

    // Whether the path has anything but points in it.
    bool pathHasPieces() const {
        using Op = font::Outline::Op;
        for (const Op o : path_.ops) {
            if (o == Op::Line || o == Op::Cubic) return true;
        }
        return false;
    }

    // The path so far becomes a line of the page, in the stroke colour and
    // at the line width. The pen is as the matrix makes it now, which need
    // not be what it was when the points were given.
    void strokePath() {
        if (!pathHasPieces()) return;
        if (s_.strokeIsPattern) {
            ++out_.notDrawn[kPatternedLines];
            return;
        }
        if (s_.dashed) ++out_.notDrawn[kDashed];
        if (s_.otherEnds) ++out_.notDrawn[kEnds];
        // Only pointed corners have a limit.
        if (s_.otherLimit && s_.join == LineJoin::Miter) ++out_.notDrawn[kLimit];
        Shape shape;
        shape.path = path_;
        shape.color = s_.stroke;
        shape.stroked = true;
        shape.lineWidth = s_.lineWidth;
        shape.join = s_.join;
        shape.a = s_.ctm.a;
        shape.b = s_.ctm.b;
        shape.c = s_.ctm.c;
        shape.d = s_.ctm.d;
        shape.clip = s_.clip;
        out_.list.order.push_back({DisplayList::Item::Shape, static_cast<uint32_t>(out_.list.shapes.size())});
        out_.list.shapes.push_back(std::move(shape));
    }

    // The path so far becomes a shape of the page, in the fill colour.
    void fillPath(bool evenOdd) {
        if (!pathHasPieces()) return;
        if (s_.fillIsPattern) {
            ++out_.notDrawn[kPatterned];
            return;
        }
        Shape shape;
        shape.path = path_;
        shape.color = s_.fill;
        shape.evenOdd = evenOdd;
        shape.clip = s_.clip;
        out_.list.order.push_back({DisplayList::Item::Shape, static_cast<uint32_t>(out_.list.shapes.size())});
        out_.list.shapes.push_back(std::move(shape));
    }

    // Every painting operator, and n, leaves no path behind.
    void endPath() {
        path_.ops.clear();
        path_.points.clear();
        hasCurrent_ = false;
        subpathClosed_ = false;
    }

    // At ET the glyphs shown in the clipping render modes since BT become
    // the shape that what follows is clipped to, within the shape before.
    void endText() {
        if (clipRuns_.empty()) return;
        if (out_.list.clips.size() >= kMaxTextClips) {
            if (out_.list.clips.size() == kMaxTextClips && !warnedClips_) {
                warn("more text is used as a clipping shape than minipdf keeps; the rest is not clipped to");
                warnedClips_ = true;
            }
            clipRuns_.clear();
            return;
        }
        out_.list.clips.push_back({s_.clip, std::move(clipRuns_)});
        clipRuns_.clear();
        s_.clip = static_cast<int>(out_.list.clips.size()) - 1;
    }

    void setFont(std::string_view name) {
        if (operands_.size() < 2 || operands_[operands_.size() - 2].type != Tok::Name ||
            !operands_.back().isNumber()) {
            warn("operator Tf needs a font name and a size; skipped");
            return;
        }
        (void)name;
        const std::string fontName = Lexer::nameOf(operands_[operands_.size() - 2]);
        s_.size = operands_.back().r;
        s_.fontName = fontName;
        auto known = out_.fonts.find(fontName);
        if (known != out_.fonts.end()) {
            s_.font = known->second;
            return;
        }
        Object fonts = doc_.get(resources_.asDict(), "Font");
        const Object& entry = fonts.asDict().get(fontName);
        if (entry.isNull()) {
            warn("font /" + fontName + " is not in the page's resources; its text is left out");
            s_.font = nullptr;
        } else {
            s_.font = doc_.font(entry);
            // What is wrong with the font itself is said once, on each page that uses it.
            for (const std::string& problem : s_.font->problems) {
                const std::string message = nameOf(fontName, *s_.font) + " " + problem;
                warn(message);
                const bool type0 = s_.font->subtype.compare(0, 5, "Type0") == 0;
                if (type0 && out_.fontTrouble.empty()) out_.fontTrouble = message;
            }
            for (const std::string& remark : s_.font->remarks) warn(nameOf(fontName, *s_.font) + " " + remark);
        }
        out_.fonts[fontName] = s_.font;
    }

    static std::string nameOf(const std::string& resource, const Font& font) {
        return "font /" + resource + (font.baseFont.empty() ? "" : " (" + font.baseFont + ")");
    }

    void moveLine(double tx, double ty) {
        tlm_ = Matrix::translate(tx, ty).then(tlm_);
        tm_ = tlm_;
    }

    void showOperands(std::string_view name) {
        bool any = false;
        for (const Token& t : operands_) any = any || t.isString();
        if (!any) {
            warn("operator " + std::string(name) + " has no string to show; skipped");
            return;
        }
        size_t bytes = 0;
        if (!s_.font || !s_.font->supported) {
            for (const Token& t : operands_) {
                if (t.isString()) bytes += Lexer::stringBytes(t, scratch_).size();
            }
            out_.glyphsLeftOut += bytes;
            if (!s_.font && !warnedNoFont_) {
                warn("text is shown with no usable font selected; it is left out");
                warnedNoFont_ = true;
            }
            return;
        }

        TextRun run;
        run.font = s_.font;
        run.fontName = s_.fontName;
        run.size = s_.size;
        run.color = s_.fill;
        run.stroke = s_.stroke;
        run.lineWidth = s_.lineWidth * std::sqrt(std::fabs(s_.ctm.a * s_.ctm.d - s_.ctm.b * s_.ctm.c));
        run.renderMode = s_.renderMode;
        run.clip = s_.clip;
        run.vertical = s_.font->vertical;
        const Matrix em = Matrix{s_.size * s_.hScale, 0, 0, s_.size, 0, 0}.then(tm_).then(s_.ctm);
        run.a = em.a;
        run.b = em.b;
        run.c = em.c;
        run.d = em.d;

        // Tj has one string. TJ has an array of strings and numbers; a number
        // moves the next glyph back by that many thousandths of an em.
        for (const Token& t : operands_) {
            if (t.isString()) {
                showString(Lexer::stringBytes(t, scratch_), run);
            } else if (t.isNumber() && name == "TJ") {
                // Taken off the position along the line; scaling is for lines that run across.
                if (run.vertical) advanceDown(-t.r / 1000 * s_.size);
                else advance(-t.r / 1000 * s_.size * s_.hScale);
            }
        }
        if (run.glyphs.empty()) return;
        if (run.renderMode >= 4) clipRuns_.push_back(run);
        out_.list.order.push_back({DisplayList::Item::Run, static_cast<uint32_t>(out_.list.runs.size())});
        out_.list.runs.push_back(std::move(run));
    }

    void showString(std::string_view bytes, TextRun& run) {
        const Font& font = *s_.font;
        const bool fromProgram = font.drawnFromProgram();
        for (size_t at = 0; at < bytes.size();) {
            const Font::Code code = font.read(bytes, at);
            if (!code.valid) {
                // Bytes that are no code of the font's CMap, or a code it
                // gives no CID: nothing is shown and the position stays, and
                // `code.bytes` is how many to pass over to be in step again.
                Skipped& skipped = skipped_[s_.fontName];
                if (skipped.count++ == 0) {
                    static const char* const digits = "0123456789ABCDEF";
                    for (int i = 0; i < code.bytes; ++i) {
                        const uint8_t byte = static_cast<uint8_t>(bytes[at + static_cast<size_t>(i)]);
                        skipped.first += digits[byte >> 4];
                        skipped.first += digits[byte & 15];
                    }
                }
                at += static_cast<size_t>(code.bytes);
                continue;
            }
            at += static_cast<size_t>(code.bytes);

            Glyph g;
            g.width = font.widthOf(code.cid);
            g.code = code.code;
            g.codeBytes = static_cast<uint8_t>(code.bytes);
            g.unicode = font.shapeOf(code.code, code.bytes);
            if (fromProgram) {
                g.glyph = font.glyphOf(code.cid);
                if (!glyphReads(font, g.glyph)) {
                    g.glyph = -1;
                    ++out_.glyphsStoodInFor;
                }
            }
            // Word spacing is for the one-byte code 32 only: a longer code
            // is never a space to it, whatever its number or its meaning.
            const double spacing = s_.charSpace + (code.bytes == 1 && code.code == 32 ? s_.wordSpace : 0);
            if (s_.size != 0) g.spacing = static_cast<float>(spacing / s_.size * 1000);
            // The glyph origin is (0, rise) in text space; in vertical
            // writing the text position is at the top of the glyph instead.
            Point origin{0, s_.rise};
            if (run.vertical) {
                const Font::Vertical v = font.verticalOf(code.cid);
                g.advance = v.advance;
                g.vx = v.vx;
                g.vy = v.vy;
                origin.x -= v.vx / 1000.0 * s_.size * s_.hScale;
                origin.y -= v.vy / 1000.0 * s_.size;
            }
            origin = s_.ctm.apply(tm_.apply(origin));
            g.x = origin.x;
            g.y = origin.y;
            run.glyphs.push_back(g);
            ++out_.glyphs;
            if (g.glyph < 0 && g.unicode != ' ' && !font::builtinHasGlyph(g.unicode)) ++out_.glyphsWithoutShape;
            // A composite font whose map has other codes but not this one.
            if (font.composite && font.toUnicode && g.unicode == 0) ++unmapped_[s_.fontName];

            if (run.vertical) advanceDown(g.advance / 1000.0 * s_.size + spacing);
            else advance((g.width / 1000.0 * s_.size + spacing) * s_.hScale);
        }
    }

    // Whether a glyph of a font's program can be read. A page uses few
    // different glyphs, and each is tried once.
    bool glyphReads(const Font& font, int glyph) {
        const uint64_t key = (static_cast<uint64_t>(font.program->id()) << 32) | static_cast<uint32_t>(glyph);
        const auto found = glyphReads_.find(key);
        if (found != glyphReads_.end()) return found->second;
        font::TrueType::Glyph read;
        const bool reads = font.program->glyph(glyph, read);
        glyphReads_.emplace(key, reads);
        return reads;
    }

    // Moves the text position along the baseline, in text space units.
    void advance(double tx) {
        tm_.e += tx * tm_.a;
        tm_.f += tx * tm_.b;
    }

    // The same along the y axis of the text, for vertical writing: negative is down.
    void advanceDown(double ty) {
        tm_.e += ty * tm_.c;
        tm_.f += ty * tm_.d;
    }

    // Do: an image is put where the matrix of the moment says. Forms are
    // not read yet.
    void drawXObject() {
        if (operands_.empty() || operands_.back().type != Tok::Name) return;
        Object xobjects = doc_.get(resources_.asDict(), "XObject");
        const Object& named = xobjects.asDict().get(Lexer::nameOf(operands_.back()));
        Object target = doc_.resolve(named);
        const Object subtype = doc_.get(target.asDict(), "Subtype");
        if (subtype.isName("Image")) placeImage(doc_.image(named.isRef() ? named : target));
        else if (subtype.isName("Form")) ++out_.notDrawn["form XObjects (their text and shapes are left out)"];
        else ++out_.notDrawn["other XObjects"];
    }

    // An image becomes an item of the page, or is counted with the others
    // of its kind that are not drawn yet.
    void placeImage(std::shared_ptr<const Image> image) {
        if (!image->notDrawn.empty()) {
            ++out_.notDrawn["images " + image->notDrawn];
            return;
        }
        const Matrix& m = s_.ctm;
        for (double v : {m.a, m.b, m.c, m.d, m.e, m.f}) {
            if (!(std::fabs(v) < kMaxPathCoordinate)) {
                warn("an image is placed by numbers that are too large or are no numbers; skipped");
                return;
            }
        }
        if (image->masked) ++out_.notDrawn["masks of images (the images are drawn whole)"];
        PlacedImage placed;
        placed.image = std::move(image);
        placed.matrix = m;
        placed.clip = s_.clip;
        out_.list.order.push_back({DisplayList::Item::Image, static_cast<uint32_t>(out_.list.images.size())});
        out_.list.images.push_back(std::move(placed));
    }

    // BI <entries> ID <data> EI: an image written into the content. The
    // data is not PDF syntax, so the lexer must not see it.
    void inlineImage(Lexer& lexer) {
        Dict entries;
        size_t dataStart = lexer.size();
        try {
            Parser parser(lexer);
            for (int count = 0;; ++count) {
                const Token t = parser.take();
                if (t.type == Tok::Eof) break;
                if (t.isKeyword("ID")) {
                    dataStart = t.end;
                    break;
                }
                if (t.type != Tok::Name || count > 1000) continue;
                entries.set(Lexer::nameOf(t), parser.parseObject());
            }
        } catch (const PdfError&) {
            // Entries nested too deeply to be those of an image: the search
            // for the end below starts where the lexer got to.
            dataStart = std::min(lexer.pos(), lexer.size());
        }
        const uint8_t* data = lexer.data();
        const size_t size = lexer.size();
        size_t p = std::min(dataStart, size);
        if (p < size && isSpace(data[p])) ++p;
        const size_t begin = p;

        // Data that is not packed has the length its size gives it, which
        // is the one sure way to its end: the bytes of a picture can say EI
        // anywhere. Otherwise the data ends at an "EI" that stands alone.
        std::shared_ptr<const Image> image = loadInlineImage(doc_, entries, resources_, std::string());
        size_t end = size, after = size;
        bool found = false;
        if (image->notDrawn.empty() && image->steps.empty()) {
            const size_t length = imageDataBytes(image->width, image->height, image->components, image->bits);
            size_t q = begin + std::min(length, size - begin);
            const size_t dataEnd = q;
            while (q < size && isSpace(data[q])) ++q;
            if (dataEnd - begin == length && q + 1 < size && data[q] == 'E' && data[q + 1] == 'I' &&
                (q + 2 >= size || isSpace(data[q + 2]) || isDelimiter(data[q + 2]))) {
                end = dataEnd;
                after = q + 2;
                found = true;
            }
        }
        for (p = begin; !found && p + 1 < size; ++p) {
            if (data[p] != 'E' || data[p + 1] != 'I') continue;
            const bool before = p > begin ? isSpace(data[p - 1]) : true;
            const bool behind = p + 2 >= size || isSpace(data[p + 2]);
            if (before && behind) {
                end = p > begin ? p - 1 : p;
                after = p + 2;
                found = true;
            }
        }
        lexer.seek(after);
        if (!image->notDrawn.empty()) {
            placeImage(image);
            return;
        }
        std::shared_ptr<Image> filled = std::make_shared<Image>(*image);
        filled->inlineData.assign(reinterpret_cast<const char*>(data) + begin, end - begin);
        placeImage(filled);
    }

    Document& doc_;
    Object resources_;
    PageContent& out_;
    std::vector<Token> operands_;
    std::vector<State> stack_;
    size_t unbalanced_ = 0;  // q operators beyond the depth limit
    State s_;
    Matrix tm_, tlm_;
    // The path being built, in page units. It is not part of the state
    // that q saves.
    font::Outline path_;
    Point subpathStart_, current_;
    bool hasCurrent_ = false;
    bool subpathClosed_ = false;  // by h or re: what follows starts a new one
    std::vector<TextRun> clipRuns_;  // shown in a clipping mode since BT
    bool warnedClips_ = false;
    std::string scratch_;
    bool warnedNoFont_ = false;
    // By font resource name: codes a composite font's /ToUnicode map does
    // not have, and bytes that are no code of its CMap.
    std::map<std::string, size_t> unmapped_;
    std::unordered_map<uint64_t, bool> glyphReads_;  // by program and glyph
    struct Skipped {
        size_t count = 0;
        std::string first;   // the first of them, in hexadecimal
    };
    std::map<std::string, Skipped> skipped_;
};

}  // namespace

PageContent interpretPage(Document& doc, int pageIndex) {
    PageContent out;
    if (pageIndex < 0 || pageIndex >= doc.pageCount()) {
        out.error = "there is no such page";
        return out;
    }
    try {
        std::string storage;
        const Document::PageData data = doc.pageContent(pageIndex, storage);
        out.streams = data.streams;
        out.bytes = data.bytes.size();
        out.storedBytes = data.storedBytes;
        out.filters = data.filters;
        if (!data.problems.empty()) out.damage = data.problems.front();
        for (const std::string& problem : data.problems) out.warnings.push_back("the page is damaged: " + problem);
        if (data.earlierVersion) {
            out.earlier = "the newest version of this page in the file cannot be read whole; this is the one before it";
        }
        Interpreter interpreter(doc, doc.page(pageIndex), out);
        interpreter.run(data.bytes);
    } catch (const PdfError& error) {
        out.error = error.what();
        return out;
    }

    // A page that comes out empty is only blank if nothing went wrong. Content
    // that was understood but is not drawn yet is not something going wrong;
    // the counts say what it was.
    bool understood = !out.notDrawn.empty();
    for (const auto& [name, font] : out.fonts) understood = understood || (font && !font->supported);
    if (out.list.order.empty() && !out.warnings.empty() && !understood) {
        out.error = out.damage.empty() ? "nothing in its content could be read (" + out.warnings.front() + ")"
                                       : "nothing in its content could be read: " + out.damage;
    }
    // Not a problem with what the page holds: an earlier version may well be blank.
    if (!out.earlier.empty()) out.warnings.push_back(out.earlier);
    return out;
}

}  // namespace minipdf::pdf
