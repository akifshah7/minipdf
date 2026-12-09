#include "pdf/content.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "base/geometry.h"
#include "pdf/document.h"
#include "pdf/error.h"
#include "pdf/lexer.h"

namespace minipdf::pdf {

namespace {

const size_t kMaxOperands = 4096;
const size_t kMaxStateDepth = 256;
const size_t kMaxWarnings = 20;
// Each clipping shape costs a mask the size of the page when it is drawn.
const size_t kMaxTextClips = 64;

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
    double lineWidth = 1;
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
            if (t.text == "BI") skipInlineImage(lexer);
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
                if (numbers(v, 1, name)) s_.fill = {toByte(v[0]), toByte(v[0]), toByte(v[0])};
                break;
            case op("rg"):
                if (numbers(v, 3, name)) s_.fill = {toByte(v[0]), toByte(v[1]), toByte(v[2])};
                break;
            case op("k"):
                if (numbers(v, 4, name)) s_.fill = cmyk(v);
                break;
            case op("sc"): case op("scn"):
                setFromComponents(s_.fill);
                break;
            case op("G"):
                if (numbers(v, 1, name)) s_.stroke = {toByte(v[0]), toByte(v[0]), toByte(v[0])};
                break;
            case op("RG"):
                if (numbers(v, 3, name)) s_.stroke = {toByte(v[0]), toByte(v[1]), toByte(v[2])};
                break;
            case op("K"):
                if (numbers(v, 4, name)) s_.stroke = cmyk(v);
                break;
            case op("SC"): case op("SCN"):
                setFromComponents(s_.stroke);
                break;
            case op("w"):
                if (numbers(v, 1, name) && v[0] >= 0) s_.lineWidth = v[0];
                break;
            case op("cs"): case op("CS"):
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

            // Content that is read but not drawn yet, counted for the report.
            case op("S"): case op("s"): case op("f"): case op("F"): case op("f*"): case op("B"): case op("B*"):
            case op("b"): case op("b*"):
                ++out_.notDrawn["filled or stroked shapes"];
                break;
            case op("W"): case op("W*"):
                ++out_.notDrawn["clipping paths"];
                break;
            case op("sh"):
                ++out_.notDrawn["shadings"];
                break;
            case op("Do"):
                countXObject();
                break;

            // Path building, line style, marked content and the like: nothing
            // to do until shapes are drawn.
            case op("m"): case op("l"): case op("c"): case op("v"): case op("y"): case op("h"): case op("re"):
            case op("n"): case op("J"): case op("j"): case op("M"): case op("d"): case op("ri"):
            case op("i"): case op("gs"): case op("BMC"): case op("BDC"): case op("EMC"): case op("MP"):
            case op("DP"): case op("BX"): case op("EX"): case op("d0"): case op("d1"):
                break;

            default:
                warn("unknown operator \"" + std::string(name.substr(0, 16)) + "\"; skipped");
                break;
        }
    }

    static Color cmyk(const double* v) {
        const double k = 1 - std::clamp(v[3], 0.0, 1.0);
        return {toByte((1 - std::clamp(v[0], 0.0, 1.0)) * k), toByte((1 - std::clamp(v[1], 0.0, 1.0)) * k),
                toByte((1 - std::clamp(v[2], 0.0, 1.0)) * k)};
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

    void countXObject() {
        if (operands_.empty() || operands_.back().type != Tok::Name) return;
        Object xobjects = doc_.get(resources_.asDict(), "XObject");
        Object target = doc_.get(xobjects.asDict(), Lexer::nameOf(operands_.back()));
        const Object subtype = doc_.get(target.asDict(), "Subtype");
        if (subtype.isName("Image")) ++out_.notDrawn["images"];
        else if (subtype.isName("Form")) ++out_.notDrawn["form XObjects (their text and shapes are left out)"];
        else ++out_.notDrawn["other XObjects"];
    }

    // BI <entries> ID <raw bytes> EI. The raw bytes are not PDF syntax, so the
    // lexer must not see them.
    void skipInlineImage(Lexer& lexer) {
        ++out_.notDrawn["inline images"];
        for (;;) {
            Token t = lexer.next();
            if (t.type == Tok::Eof) return;
            if (t.isKeyword("ID")) break;
        }
        const uint8_t* data = lexer.data();
        const size_t size = lexer.size();
        size_t p = lexer.pos();
        if (p < size && isSpace(data[p])) ++p;
        // The data ends at an "EI" that stands alone.
        for (; p + 1 < size; ++p) {
            if (data[p] != 'E' || data[p + 1] != 'I') continue;
            const bool before = isSpace(data[p - 1]);
            const bool after = p + 2 >= size || isSpace(data[p + 2]);
            if (before && after) {
                lexer.seek(p + 2);
                return;
            }
        }
        lexer.seek(size);
    }

    Document& doc_;
    Object resources_;
    PageContent& out_;
    std::vector<Token> operands_;
    std::vector<State> stack_;
    size_t unbalanced_ = 0;  // q operators beyond the depth limit
    State s_;
    Matrix tm_, tlm_;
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
    if (out.list.runs.empty() && !out.warnings.empty() && !understood) {
        out.error = out.damage.empty() ? "nothing in its content could be read (" + out.warnings.front() + ")"
                                       : "nothing in its content could be read: " + out.damage;
    }
    return out;
}

}  // namespace minipdf::pdf
