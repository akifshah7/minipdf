#include "pdf/content.h"

#include <algorithm>
#include <cmath>

#include "base/geometry.h"
#include "pdf/document.h"
#include "pdf/error.h"
#include "pdf/lexer.h"

namespace minipdf::pdf {

namespace {

const size_t kMaxOperands = 4096;
const size_t kMaxStateDepth = 256;
const size_t kMaxWarnings = 20;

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
    Color fill;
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

            // Fill colour. Stroke colour is read and dropped until shapes are drawn.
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
                setFillFromComponents();
                break;
            case op("G"): case op("RG"): case op("K"): case op("SC"): case op("SCN"): case op("cs"): case op("CS"):
                break;

            // Text state.
            case op("BT"):
                tm_ = tlm_ = Matrix{};
                break;
            case op("ET"):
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
            case op("n"): case op("w"): case op("J"): case op("j"): case op("M"): case op("d"): case op("ri"):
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

    // sc/scn give components in the current colour space. Colour spaces are
    // not tracked yet; the number of components tells grey, RGB and CMYK apart.
    void setFillFromComponents() {
        double v[4];
        size_t n = 0;
        for (const Token& t : operands_) {
            if (!t.isNumber() || n == 4) return;  // a pattern name, or not a device colour
            v[n++] = t.r;
        }
        if (n == 1) s_.fill = {toByte(v[0]), toByte(v[0]), toByte(v[0])};
        else if (n == 3) s_.fill = {toByte(v[0]), toByte(v[1]), toByte(v[2])};
        else if (n == 4) s_.fill = cmyk(v);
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
        }
        out_.fonts[fontName] = s_.font;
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
        run.renderMode = s_.renderMode;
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
                advance(-t.r / 1000 * s_.size * s_.hScale);
            }
        }
        if (!run.glyphs.empty()) out_.list.runs.push_back(std::move(run));
    }

    void showString(std::string_view bytes, TextRun& run) {
        const Font& font = *s_.font;
        for (char ch : bytes) {
            const uint8_t code = static_cast<uint8_t>(ch);
            // The glyph origin is (0, rise) in text space.
            const Point origin = s_.ctm.apply(tm_.apply({0, s_.rise}));
            Glyph g;
            g.x = origin.x;
            g.y = origin.y;
            g.width = font.width[code];
            g.code = code;
            g.unicode = font.unicode[code];
            run.glyphs.push_back(g);
            ++out_.glyphs;
            if (g.unicode != ' ' && !font::builtinHasGlyph(g.unicode)) ++out_.glyphsWithoutShape;

            double tx = g.width / 1000.0 * s_.size + s_.charSpace;
            if (code == 32) tx += s_.wordSpace;
            advance(tx * s_.hScale);
        }
    }

    // Moves the text position along the baseline, in text space units.
    void advance(double tx) {
        tm_.e += tx * tm_.a;
        tm_.f += tx * tm_.b;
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
    std::string scratch_;
    bool warnedNoFont_ = false;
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
