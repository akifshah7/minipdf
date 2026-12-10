#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "base/utf8.h"
#include "check.h"
#include "helpers.h"
#include "pdf/search.h"
#include "pdf/text.h"

using namespace minipdf;
using namespace minipdf::pdf;
using pdfwriter::Article;
using pdfwriter::DrawOrder;
using pdfwriter::Line;
using pdfwriter::Writer;

// The order text is read in, where a page draws it in another: the tests set
// a page as a list of lines in reading order, draw the lines in some other
// order, and ask for the text.

namespace {

// Sentences made of words from a list, other ones for each seed, so that no
// two lines of a page say the same.
std::string prose(uint32_t seed, int sentences) {
    static const char* const words[] = {
        "page",   "reader", "column", "line",   "word",    "letter", "margin", "gutter", "title",  "figure",
        "table",  "font",   "glyph",  "width",  "height",  "matrix", "stream", "object", "file",   "viewer",
        "window", "scroll", "search", "order",  "drawn",   "read",   "left",   "right",  "top",    "bottom",
        "first",  "last",   "every",  "between", "across", "under",  "over",   "with",   "from",   "into",
        "the",    "a",      "of",     "and",    "is",      "are",    "it",     "that",   "where",  "when"};
    const uint32_t count = sizeof words / sizeof words[0];
    std::string out;
    uint32_t state = seed * 2654435761u + 12345u;
    auto next = [&] {
        state = state * 1664525u + 1013904223u;
        return state >> 10;
    };
    for (int s = 0; s < sentences; ++s) {
        const uint32_t length = 6 + next() % 9;
        for (uint32_t k = 0; k < length; ++k) {
            std::string word = words[next() % count];
            if (k == 0) word[0] = static_cast<char>(word[0] - 'a' + 'A');
            if (!out.empty()) out += ' ';
            out += word;
        }
        out += '.';
    }
    return out;
}

Article article(int columns, bool flush, bool withTop = true) {
    Article a;
    if (withTop) {
        a.head = "A journal of pages";
        a.headRight = "page 7";
        a.title = "On the Order of Lines";
        a.authors = "First Author and Second Author";
        a.abstract = prose(99, 5);
        a.foot = "Printed for the tests";
    }
    a.columns = columns;
    a.flush = flush;
    static const char* const headings[] = {"1 Opening", "2 Middle", "3 More", "4 Further", "5 Later", "6 Closing", "7 Notes", "8 End"};
    for (uint32_t s = 0; s < 8; ++s) {
        Article::Section section;
        section.heading = headings[s];
        for (uint32_t k = 0; k < 3; ++k) section.paragraphs.push_back(prose(s * 10 + k + 1, 3 + static_cast<int>((s + k) % 3)));
        a.sections.push_back(section);
    }
    return a;
}

std::vector<Line> linesOf(const Article& a) {
    Writer w;
    return pdfwriter::setArticle(w.addPage(), a);
}

// The page that draws these lines in this order, as the viewer reads it.
PageContent drawn(const std::vector<Line>& lines, DrawOrder order, const std::string& before = "", const std::string& after = "") {
    Writer w;
    pdfwriter::Page& p = w.addPage();
    if (!before.empty()) p.raw(before);
    for (const Line& l : pdfwriter::inDrawOrder(lines, order)) p.line(l);
    if (!after.empty()) p.raw(after);
    auto doc = Document::fromBytes(w.build());
    return interpretPage(*doc, 0);
}

// The text of lines given in the order they are read in: a line each, but
// pieces that follow each other on one baseline as one line.
std::string asRead(const std::vector<Line>& lines) {
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) out += lines[i].y == lines[i - 1].y && lines[i].x > lines[i - 1].x ? ' ' : '\n';
        out += lines[i].text;
    }
    return out + "\n";
}

const DrawOrder kOrders[] = {DrawOrder::AsRead, DrawOrder::AcrossColumns, DrawOrder::BottomUp, DrawOrder::LastColumnFirst,
                             DrawOrder::Shuffled};
const char* const kOrderNames[] = {"as read", "across the columns", "from the bottom up", "last column first", "shuffled"};

// Checks that the lines read the same in whichever order they are drawn.
void checkEveryOrder(const std::vector<Line>& lines, const char* what) {
    const std::string expected = asRead(lines);
    for (size_t k = 0; k < 5; ++k) {
        const std::string text = extractText(drawn(lines, kOrders[k]).list);
        if (text != expected) {
            // Where they part, so that a failure can be read.
            size_t at = 0;
            while (at < text.size() && at < expected.size() && text[at] == expected[at]) ++at;
            const size_t from = at > 60 ? at - 60 : 0;
            testing::fail(__FILE__, __LINE__,
                          std::string(what) + ", drawn " + kOrderNames[k] + ": the text differs " + std::to_string(at) +
                              " bytes in.\n      expected ..." + expected.substr(from, 160) + "\n      got      ..." +
                              text.substr(from, 160));
        }
    }
}

size_t count(const std::vector<Line>& lines, int column) {
    return static_cast<size_t>(std::count_if(lines.begin(), lines.end(), [&](const Line& l) { return l.column == column; }));
}

// A caption of several lines whose last line is short: it ends well before
// the room between two columns.
std::string caption() {
    Writer w;
    pdfwriter::Page& page = w.addPage();
    page.font("Helvetica", 9);
    for (int sentences = 2; sentences < 12; ++sentences) {
        const std::string text = "Figure 1. " + prose(555, sentences);
        const std::vector<std::string> wrapped = page.wrap(text, Article::kRight - Article::kLeft);
        if (wrapped.size() >= 2 && page.textWidth(wrapped.back()) < 180 && page.textWidth(wrapped.back()) > 40) return text;
    }
    return "";
}

// The article in two columns with a figure across both of them: room for a
// picture from `figureTop` down, a label under each half and the caption.
// Its lines are in the order they are read in: both columns above the
// figure, the figure, both columns under it.
Article withFigure(bool flush, double figureTop, const std::string& text = caption()) {
    Article a = article(2, flush);
    a.figureTop = figureTop;
    a.figureHeight = 90;
    a.panelLeft = "(a) as drawn";
    a.panelRight = "(b) as read";
    a.caption = text;
    return a;
}

// Where the figure's lines begin among lines in reading order: after the
// columns above it.
size_t figureStart(const std::vector<Line>& lines) {
    size_t at = 0;
    while (at < lines.size() && lines[at].column == 0) ++at;
    while (at < lines.size() && lines[at].column > 0) ++at;
    return at;
}

// The lines of a column that stand above a height on the page, or under it.
std::vector<Line> part(const std::vector<Line>& lines, int column, double y, bool above) {
    std::vector<Line> out;
    for (const Line& l : lines) {
        if (l.column == column && (l.y > y) == above) out.push_back(l);
    }
    return out;
}

}  // namespace

TEST(columns_read_the_same_in_whatever_order_they_are_drawn) {
    // Two columns set flush, under a head in two pieces, a title and an
    // abstract across the page, over a foot.
    const std::vector<Line> flush = linesOf(article(2, true));
    CHECK(count(flush, 1) > 30);
    CHECK(count(flush, 2) > 30);
    checkEveryOrder(flush, "two columns");

    // Set ragged on the right, where no two lines end at the same place.
    checkEveryOrder(linesOf(article(2, false)), "two ragged columns");

    // Three columns.
    const std::vector<Line> three = linesOf(article(3, true));
    CHECK(count(three, 3) > 30);
    checkEveryOrder(three, "three columns");

    // Nothing but the columns: no line lies across the room between them.
    checkEveryOrder(linesOf(article(2, true, false)), "two columns and nothing else");

    // The last page of an article: its last column is three lines long.
    std::vector<Line> last;
    size_t inLast = 0;
    for (const Line& l : flush) {
        if (l.column != 2 || inLast++ < 3) last.push_back(l);
    }
    CHECK_EQ(count(last, 2), size_t(3));
    checkEveryOrder(last, "a last column of three lines");
}

TEST(columns_of_words_placed_one_by_one_read_the_same) {
    // As many programs write text: every word put in its place by itself,
    // with no space characters, the lines set flush by the room between
    // the words.
    const std::vector<Line> lines = linesOf(article(2, true));
    const std::string expected = asRead(lines);
    for (DrawOrder order : {DrawOrder::AsRead, DrawOrder::AcrossColumns, DrawOrder::BottomUp, DrawOrder::Shuffled}) {
        Writer w;
        pdfwriter::Page& p = w.addPage();
        for (const Line& l : pdfwriter::inDrawOrder(lines, order)) {
            p.font(l.font, l.size);
            std::vector<std::string> words;
            double width = 0;
            for (size_t at = 0; at < l.text.size();) {
                const size_t end = std::min(l.text.find(' ', at), l.text.size());
                words.push_back(l.text.substr(at, end - at));
                width += p.textWidth(words.back());
                at = end + 1;
            }
            const double between = l.flushTo > 0 && words.size() > 1 ? (l.flushTo - l.x - width) / static_cast<double>(words.size() - 1)
                                                                      : p.textWidth(" ");
            double x = l.x;
            for (const std::string& word : words) {
                p.text(x, l.y, word);
                x += p.textWidth(word) + between;
            }
        }
        auto doc = Document::fromBytes(w.build());
        CHECK_EQ(extractText(interpretPage(*doc, 0).list), expected);
    }
}

TEST(columns_in_a_script_without_spaces_read_the_same) {
    // Chinese, in a font whose letters A to Z are mapped to 26 ideographs:
    // two columns of 20 characters to the line, every third line short, under
    // a title across both. There are no words; a line can end anywhere.
    const char* const map =
        "/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n"
        "1 begincodespacerange <00> <FF> endcodespacerange\n"
        "1 beginbfrange <41> <5A> <4E00> endbfrange\n"
        "endcmap end end\n";
    struct Placed {
        double x, y;
        std::string letters;
        int column;
    };
    std::vector<Placed> placed;
    placed.push_back({150, 740, "ABCDEFGHIJKLMNOPQRSTUVWXYZABCDEFGHIJKLMNOPQRSTUVWXYZ", 0});
    uint32_t state = 7;
    for (int column = 1; column <= 2; ++column) {
        for (int line = 0; line < 30; ++line) {
            std::string letters;
            const int length = line % 3 == 2 ? 9 : 20;
            for (int k = 0; k < length; ++k) {
                state = state * 1664525u + 1013904223u;
                letters += static_cast<char>('A' + (state >> 12) % 26);
            }
            placed.push_back({column == 1 ? 54.0 : 320.0, 700.0 - 14 * line, letters, column});
        }
    }
    std::string expected;
    for (const Placed& l : placed) {
        for (char letter : l.letters) appendUtf8(expected, static_cast<char32_t>(0x4E00 + (letter - 'A')));
        expected += '\n';
    }
    auto textOf = [&](std::vector<Placed> lines) {
        Writer w;
        const std::string font = w.addFont("/Subtype /Type1 /BaseFont /Courier /Encoding /WinAnsiEncoding", map);
        pdfwriter::Page& p = w.addPage();
        p.fontResource(font, 12);
        for (const Placed& l : lines) p.text(l.x, l.y, l.letters);
        auto doc = Document::fromBytes(w.build());
        return extractText(interpretPage(*doc, 0).list);
    };
    CHECK_EQ(textOf(placed), expected);
    std::vector<Placed> across = placed, backwards = placed;
    std::stable_sort(across.begin(), across.end(), [](const Placed& a, const Placed& b) { return a.y > b.y; });
    std::reverse(backwards.begin(), backwards.end());
    CHECK_EQ(textOf(across), expected);
    CHECK_EQ(textOf(backwards), expected);
}

TEST(text_that_gives_no_sign_of_columns_is_left_as_it_is_drawn) {
    // Two blocks side by side under a title, in lines of one long word
    // each: nothing says that the lines are full, so nothing says that
    // these are columns. Sorted by height they would be shuffled into each
    // other; they stay as they are drawn, which here is as they are read.
    std::vector<Line> lines;
    Line title;
    title.x = 100;
    title.y = 740;
    title.text = "A title that lies across both of the blocks under it, from left to right";
    lines.push_back(title);
    for (int column = 1; column <= 2; ++column) {
        for (int i = 0; i < 12; ++i) {
            Line l;
            l.x = column == 1 ? 54 : 320;
            l.y = (column == 1 ? 700 : 694) - 12 * i;
            l.text = std::string(static_cast<size_t>(20 + (i * 7 + column) % 9), static_cast<char>('a' + i)) + std::to_string(column);
            l.column = column;
            lines.push_back(l);
        }
    }
    CHECK_EQ(extractText(drawn(lines, DrawOrder::AsRead).list), asRead(lines));
}

TEST(one_column_reads_from_the_top_down_in_whatever_order_it_is_drawn) {
    checkEveryOrder(linesOf(article(1, true)), "one column");
    checkEveryOrder(linesOf(article(1, false)), "one ragged column");

    // A few lines that are no running text, one to a row.
    auto textOf = [](const std::string& content) { return extractText(contentOf(content).list); };
    CHECK_EQ(textOf("BT /F1 10 Tf 72 660 Td (third) Tj 0 20 Td (second) Tj 0 20 Td (first) Tj ET"), std::string("first\nsecond\nthird\n"));
    CHECK_EQ(textOf("BT /F1 10 Tf 72 686 Td (words here) Tj 0 14 Td (and two) Tj ET"), std::string("and two\nwords here\n"));
    // The pieces of one row, wherever they stand in it.
    CHECK_EQ(textOf("BT /F1 10 Tf 1 0 0 1 400 700 Tm (right) Tj 1 0 0 1 72 700 Tm (left) Tj 1 0 0 1 200 700 Tm (middle) Tj ET"),
             std::string("left middle right\n"));
}

TEST(labels_and_tables_are_left_as_they_are_drawn) {
    // A numbered list: the numbers stand in a column of their own, a band
    // of white away from text that is set flush, each on the first line of
    // its item. They are read with their items, not before them.
    std::vector<Line> list;
    Writer measure;
    pdfwriter::Page& page = measure.addPage();
    page.font("Times-Roman", 10);
    double y = 700;
    for (uint32_t item = 0; item < 6; ++item) {
        Line number;
        number.x = 54;
        number.y = y;
        number.text = std::to_string(item + 1) + ".";
        list.push_back(number);
        const std::vector<std::string> wrapped = page.wrap(prose(500 + item, 4), 320);
        for (size_t i = 0; i < wrapped.size(); ++i) {
            Line l;
            l.x = 80;
            l.y = y;
            l.text = wrapped[i];
            l.flushTo = i + 1 < wrapped.size() ? 400 : 0;
            list.push_back(l);
            y -= 12;
        }
        y -= 4;
    }
    CHECK(list.size() > 24);
    CHECK_EQ(extractText(drawn(list, DrawOrder::AsRead).list), asRead(list));

    // A table drawn row by row is read row by row, and one drawn column by
    // column is read column by column: nothing in it says which is meant
    // but the order it is drawn in.
    const char* const cells[6][3] = {{"Name", "Width", "Height"}, {"letter", "612", "792"}, {"legal", "612", "1008"},
                                     {"a4", "595", "842"},         {"a5", "420", "595"},     {"b5", "499", "709"}};
    std::vector<Line> byRow, byColumn;
    std::string rows, columnsText;
    for (int r = 0; r < 6; ++r) {
        for (int c = 0; c < 3; ++c) {
            Line l;
            l.x = 72 + 130 * c;
            l.y = 700 - 14 * r;
            l.text = cells[r][c];
            byRow.push_back(l);
            rows += std::string(cells[r][c]) + (c < 2 ? " " : "\n");
        }
    }
    for (int c = 0; c < 3; ++c) {
        for (int r = 0; r < 6; ++r) {
            byColumn.push_back(byRow[static_cast<size_t>(r * 3 + c)]);
            columnsText += std::string(cells[r][c]) + "\n";
        }
    }
    CHECK_EQ(extractText(drawn(byRow, DrawOrder::AsRead).list), rows);
    CHECK_EQ(extractText(drawn(byColumn, DrawOrder::AsRead).list), columnsText);
}

TEST(a_column_of_text_beside_a_table_is_read_by_itself) {
    // Left a column of running text, right the cells of a table that do not
    // stand on its lines, the whole drawn row by row across both.
    std::vector<Line> text, table;
    Writer measure;
    pdfwriter::Page& page = measure.addPage();
    page.font("Times-Roman", 10);
    const std::vector<std::string> wrapped = page.wrap(prose(700, 14), 243);
    CHECK(wrapped.size() > 12);
    for (size_t i = 0; i < wrapped.size(); ++i) {
        Line l;
        l.x = 54;
        l.y = 700 - 12.0 * static_cast<double>(i);
        l.text = wrapped[i];
        l.flushTo = i + 1 < wrapped.size() ? 297 : 0;
        l.column = 1;
        text.push_back(l);
    }
    for (int r = 0; r < 5; ++r) {
        for (int c = 0; c < 2; ++c) {
            Line l;
            l.size = 8;
            l.x = 330 + 110 * c;
            l.y = 695 - 17 * r;
            l.text = std::string(c == 0 ? "key" : "value") + std::to_string(r + 1);
            l.column = 2;
            table.push_back(l);
        }
    }
    std::vector<Line> all = text;
    all.insert(all.end(), table.begin(), table.end());
    const std::string expected = asRead(all);
    CHECK(expected.find("key1 value1\nkey2 value2\n") != std::string::npos);
    CHECK_EQ(extractText(drawn(all, DrawOrder::AsRead).list), expected);
    CHECK_EQ(extractText(drawn(all, DrawOrder::AcrossColumns).list), expected);
}

TEST(columns_above_a_figure_across_them_are_read_before_those_under_it) {
    // A figure halfway down the page: both columns above it are read, then
    // its labels and caption, then both columns under it, in whatever order
    // the file draws them. The caption's last line is short and stands over
    // the left column only; it is a line of the caption still.
    CHECK(!caption().empty());
    for (bool flush : {true, false}) {
        const std::vector<Line> lines = linesOf(withFigure(flush, 430));
        for (int column = 1; column <= 2; ++column) {
            CHECK(part(lines, column, 430, true).size() > 8);
            CHECK(part(lines, column, 430, false).size() > 8);
        }
        CHECK(asRead(lines).find("(a) as drawn (b) as read\nFigure 1. ") != std::string::npos);
        checkEveryOrder(lines, flush ? "a figure across two columns" : "a figure across two ragged columns");
    }

    // Three columns, the figure across them all.
    Article three = withFigure(true, 430);
    three.columns = 3;
    checkEveryOrder(linesOf(three), "a figure across three columns");

    // A caption of one line and a little: only its first line lies across.
    {
        Writer w;
        pdfwriter::Page& page = w.addPage();
        page.font("Helvetica", 9);
        const std::vector<std::string> wrapped = page.wrap("Figure 2. " + prose(556, 6), Article::kRight - Article::kLeft);
        CHECK(wrapped.size() > 2);
        if (wrapped.size() > 2) {
            const std::string text = wrapped[0] + " " + wrapped[1].substr(0, wrapped[1].find(' ', 12));
            const std::vector<Line> lines = linesOf(withFigure(true, 430, text));
            CHECK_EQ(lines.size(), linesOf(withFigure(true, 430, wrapped[0] + " " + wrapped[1])).size());
            checkEveryOrder(lines, "a caption of one line and a little");
        }
    }
}

TEST(the_labels_in_a_figure_are_read_with_it) {
    // Numbers up the side of each half of the picture, three rows of them
    // above the labels and the caption: they stand under the columns with
    // nothing across the page between, but further from them than two
    // lines, and are no lines of the columns.
    std::vector<Line> lines = linesOf(withFigure(true, 430));
    std::vector<Line> numbers;
    for (int row = 0; row < 3; ++row) {
        for (int half = 0; half < 2; ++half) {
            Line l;
            l.font = "Helvetica";
            l.size = 7;
            l.x = (half == 0 ? 130 : 392) - (row == 1 ? 4 : 0);
            l.y = 404 - 30 * row;
            l.text = row == 0 ? "1.0" : row == 1 ? "0.25" : "0.0";
            numbers.push_back(l);
        }
    }
    lines.insert(lines.begin() + static_cast<long>(figureStart(lines)), numbers.begin(), numbers.end());
    CHECK(asRead(lines).find("1.0 1.0\n0.25 0.25\n0.0 0.0\n(a) as drawn (b) as read\nFigure 1. ") != std::string::npos);
    checkEveryOrder(lines, "a figure with numbers in it");
}

TEST(a_few_lines_above_or_under_a_figure_are_read_in_columns_too) {
    // Two or three lines are too few to be seen to be columns by
    // themselves. They are read as columns all the same, since they share
    // the edges and the type of the columns on the other side of the
    // figure.
    for (bool under : {true, false}) {
        std::vector<Line> lines;
        for (double top = under ? 330 : 640; top > (under ? 230 : 560) && lines.empty(); top -= 1) {
            const std::vector<Line> tried = linesOf(withFigure(true, top));
            const size_t left = part(tried, 1, top, !under).size(), right = part(tried, 2, top, !under).size();
            if (left >= 2 && left <= 3 && right >= 2 && right <= 3) lines = tried;
        }
        CHECK(!lines.empty());
        if (!lines.empty()) checkEveryOrder(lines, under ? "a few lines under a figure" : "a few lines above a figure");
    }
}

TEST(a_figure_page_drawn_down_each_column_is_read_above_the_figure_first) {
    // The file draws the left column whole, past the figure, then the right
    // column, then the figure: that is no reason to read it so.
    const std::vector<Line> lines = linesOf(withFigure(true, 430));
    std::vector<Line> soDrawn;
    for (int column : {1, 2, 0}) {
        for (const Line& l : lines) {
            if (l.column == column) soDrawn.push_back(l);
        }
    }
    CHECK_EQ(soDrawn.size(), lines.size());
    CHECK(asRead(soDrawn) != asRead(lines));
    CHECK_EQ(extractText(drawn(soDrawn, DrawOrder::AsRead).list), asRead(lines));
}

TEST(columns_above_and_under_two_figures_are_read_from_the_top_down) {
    // A second thing across the page further down, where the columns leave
    // room for it: three parts in columns, read one after the other.
    const std::vector<Line> all = linesOf(withFigure(true, 480));
    std::vector<Line> lines(all.begin(), all.begin() + static_cast<long>(figureStart(all)));
    for (const Line& l : all) {
        if (l.column == 0 && l.y < 480 && l.y > 100) lines.push_back(l);   // the first figure
    }
    Line second;
    second.font = "Helvetica";
    second.size = 9;
    second.x = 150;
    second.y = 214;
    second.text = "Figure 2. Another one, with a caption set in the middle of the page.";
    for (int column = 1; column <= 2; ++column) {
        for (const Line& l : part(all, column, 480, false)) {
            if (l.y > 232) lines.push_back(l);
        }
    }
    lines.push_back(second);
    for (int column = 1; column <= 2; ++column) {
        for (const Line& l : part(all, column, 480, false)) {
            if (l.y < 196) lines.push_back(l);
        }
    }
    lines.push_back(all.back());   // the foot
    for (int column = 1; column <= 2; ++column) {
        CHECK(part(lines, column, 480, true).size() >= 5);
        CHECK(part(lines, column, 214, false).size() >= 5);
        CHECK(part(lines, column, 214, true).size() >= part(lines, column, 480, true).size() + 5);
    }
    checkEveryOrder(lines, "two figures");
}

TEST(find_goes_by_the_order_text_is_read_in) {
    // Above a figure, from the foot of the left column to the head of the
    // right one; and nothing from the foot of the left column above the
    // figure to its head under it, which is not how the page is read.
    {
        const std::vector<Line> lines = linesOf(withFigure(true, 430));
        const std::vector<Line> left = part(lines, 1, 430, true), right = part(lines, 2, 430, true), under = part(lines, 1, 430, false);
        CHECK(!left.empty() && !right.empty() && !under.empty());
        if (left.empty() || right.empty() || under.empty()) return;
        const std::string needle = left.back().text + " " + right.front().text;
        for (DrawOrder order : {DrawOrder::AsRead, DrawOrder::AcrossColumns, DrawOrder::LastColumnFirst, DrawOrder::Shuffled}) {
            const PageContent c = drawn(lines, order);
            const PageText text = pageText(c.list);
            const std::vector<TextHit> hits = findText(c.list, text, decodeUtf8(needle));
            CHECK_EQ(hits.size(), size_t(1));
            if (hits.size() != 1 || hits[0].lines.size() != 2) {
                CHECK(hits.size() == 1 && hits[0].lines.size() == 2);
                continue;
            }
            CHECK_NEAR(hits[0].lines[0].y, left.back().y, 1e-6);
            CHECK_NEAR(hits[0].lines[1].y, right.front().y, 1e-6);
            CHECK_NEAR(hits[0].lines[1].x, right.front().x, 1e-6);
            CHECK(findText(c.list, text, decodeUtf8(left.back().text + " " + under.front().text)).empty());
        }
    }

    const std::vector<Line> lines = linesOf(article(2, true));
    // The last line of the first column and the first of the second.
    const Line* endOfFirst = nullptr;
    const Line* startOfSecond = nullptr;
    for (const Line& l : lines) {
        if (l.column == 1) endOfFirst = &l;
        if (l.column == 2 && !startOfSecond) startOfSecond = &l;
    }
    CHECK(endOfFirst && startOfSecond);
    if (!endOfFirst || !startOfSecond) return;
    const std::string needle = endOfFirst->text + " " + startOfSecond->text;

    for (DrawOrder order : {DrawOrder::AcrossColumns, DrawOrder::BottomUp, DrawOrder::Shuffled}) {
        const PageContent c = drawn(lines, order);
        const std::vector<TextHit> hits = findText(c.list, pageText(c.list), decodeUtf8(needle));
        CHECK_EQ(hits.size(), size_t(1));
        if (hits.size() != 1) continue;
        // From the foot of one column to the head of the next.
        CHECK_EQ(hits[0].lines.size(), size_t(2));
        if (hits[0].lines.size() != 2) continue;
        CHECK_NEAR(hits[0].lines[0].x, endOfFirst->x, 1e-6);
        CHECK_NEAR(hits[0].lines[0].y, endOfFirst->y, 1e-6);
        CHECK_NEAR(hits[0].lines[1].x, startOfSecond->x, 1e-6);
        CHECK_NEAR(hits[0].lines[1].y, startOfSecond->y, 1e-6);
    }

    // A word divided between the foot of the first column and the head of
    // the second is found by the word.
    std::vector<Line> divided = lines;
    for (Line& l : divided) {
        if (&l - divided.data() == endOfFirst - lines.data()) l.text.replace(l.text.rfind(' ') + 1, std::string::npos, "compres-");
        if (&l - divided.data() == startOfSecond - lines.data()) l.text.replace(0, l.text.find(' '), "sion");
    }
    for (DrawOrder order : {DrawOrder::AsRead, DrawOrder::AcrossColumns, DrawOrder::BottomUp, DrawOrder::Shuffled}) {
        const PageContent c = drawn(divided, order);
        const std::vector<TextHit> hits = findText(c.list, pageText(c.list), U"compression");
        CHECK_EQ(hits.size(), size_t(1));
        if (hits.size() != 1 || hits[0].lines.size() != 2) {
            CHECK(hits.size() == 1 && hits[0].lines.size() == 2);
            continue;
        }
        CHECK_NEAR(hits[0].lines[0].y, endOfFirst->y, 1e-6);
        CHECK_NEAR(hits[0].lines[1].x, startOfSecond->x, 1e-6);
        CHECK_NEAR(hits[0].lines[1].y, startOfSecond->y, 1e-6);
    }

    // Two words with a line break between them, on a page drawn from the
    // bottom up.
    const PageContent c = contentOf("BT /F1 10 Tf 72 686 Td (words here) Tj 0 14 Td (and two) Tj ET");
    const std::vector<TextHit> hits = findText(c.list, pageText(c.list), U"two words");
    CHECK_EQ(hits.size(), size_t(1));
    if (hits.size() == 1 && hits[0].lines.size() == 2) {
        CHECK_NEAR(hits[0].lines[0].y, 700, 1e-9);
        CHECK_NEAR(hits[0].lines[1].y, 686, 1e-9);
    } else {
        CHECK(hits.size() == 1 && hits[0].lines.size() == 2);
    }
}

TEST(text_at_another_angle_stays_behind_the_line_it_was_drawn_after) {
    // A line up the left margin, as a preprint has it, drawn first, and one
    // drawn last: they are not sorted into the columns.
    const std::vector<Line> lines = linesOf(article(2, true));
    const std::string first = "BT /F1 9 Tf 0 1 -1 0 30 200 Tm (Sideways and first) Tj ET";
    const std::string last = "BT /F1 9 Tf 0 1 -1 0 590 200 Tm (Sideways and last) Tj ET";
    for (DrawOrder order : {DrawOrder::AsRead, DrawOrder::AcrossColumns}) {
        CHECK_EQ(extractText(drawn(lines, order, first, last).list), "Sideways and first\n" + asRead(lines) + "Sideways and last\n");
    }

    // A page that is all sideways is put in order as any other.
    const PageContent c = contentOf("BT /F1 10 Tf 0 1 -1 0 140 100 Tm (third) Tj 0 1 -1 0 120 100 Tm (second) Tj "
                                    "0 1 -1 0 100 100 Tm (first) Tj ET");
    CHECK_EQ(extractText(c.list), std::string("first\nsecond\nthird\n"));
}

TEST(reading_order_is_bounded_on_a_page_of_very_many_pieces) {
    // 24,000 words, each placed by itself, in rows of 40 from the bottom up:
    // more pieces than are put in order, so they stay as they are drawn.
    std::string content = "BT /F1 1 Tf\n";
    for (int row = 0; row < 600; ++row) {
        for (int column = 0; column < 40; ++column) {
            content += "1 0 0 1 " + std::to_string(20 + column * 14) + " " + std::to_string(40 + row) + " Tm (w) Tj\n";
        }
    }
    content += "ET";
    const std::string many = extractText(contentOf(content).list);
    CHECK_EQ(std::count(many.begin(), many.end(), 'w'), 24000L);

    // 6,000 lines in six columns, drawn in no order: all of them are there
    // once, whatever is made of them.
    std::vector<Line> lines;
    for (int i = 0; i < 6000; ++i) {
        Line l;
        l.size = 1;
        l.x = 20 + 95.0 * (i % 6);
        l.y = 780 - 0.75 * (i / 6);
        l.text = "line " + std::to_string(i) + " of many";
        lines.push_back(l);
    }
    const std::string text = extractText(drawn(lines, DrawOrder::Shuffled).list);
    CHECK_EQ(std::count(text.begin(), text.end(), 'm'), 6000L);
}

TEST(reading_order_survives_text_placed_anywhere) {
    // Pages of words put down by chance: at any place, size and angle, over
    // each other, far outside the page, through matrices that squash text
    // flat or have numbers too large to work with. The text must come out
    // without a crash or a hang, and no page may gain a character.
    uint32_t state = 2024;
    auto next = [&](uint32_t below) {
        state = state * 1664525u + 1013904223u;
        return (state >> 9) % below;
    };
    const std::string huge(320, '9');
    for (int page = 0; page < 300; ++page) {
        const uint32_t pieces = 1 + next(page % 10 == 0 ? 900 : 60);
        const uint32_t kind = next(6);
        std::string content = "BT /F1 10 Tf\n";
        size_t letters = 0;
        for (uint32_t i = 0; i < pieces; ++i) {
            std::string a = "1", b = "0", c = "0", d = "1";
            const uint32_t turn = next(40);
            if (turn == 0) {
                a = "0", b = "1", c = "-1", d = "0";
            } else if (turn == 1) {
                a = "0.7", b = "0.7", c = "-0.7", d = "0.7";
            } else if (turn == 2) {
                a = "0", d = "0";                       // nothing left of the text
            } else if (turn == 3) {
                a = huge;
            } else if (turn == 4) {
                a = "-1";                               // mirrored
            }
            // In rows and columns, or anywhere, or all in one place.
            std::string x = std::to_string(kind < 2 ? 40 + 90 * next(6) : kind == 5 ? 100 : next(600));
            std::string y = std::to_string(kind < 3 ? 60 + 11 * next(60) : kind == 5 ? 100 : next(800));
            if (next(200) == 0) x = huge;
            if (next(200) == 0) y = "-" + huge;
            const std::string word = std::string(1 + next(12), static_cast<char>('a' + next(26))) + (next(3) ? " of it" : "");
            for (char ch : word) letters += ch != ' ' ? 1 : 0;
            content += std::to_string(4 + next(20)) + " TL " + a + " " + b + " " + c + " " + d + " " + x + " " + y + " Tm (" + word +
                       ") Tj\n";
        }
        content += "ET";
        const PageContent c = contentOf(content);
        const PageText text = pageText(c.list);
        CHECK_EQ(text.text.size(), text.source.size());
        size_t read = 0;
        for (char32_t ch : text.text) read += ch != ' ' && ch != '\n' ? 1 : 0;
        CHECK(read <= letters);
        for (const PageText::Source& source : text.source) {
            CHECK(source.run < static_cast<int32_t>(c.list.runs.size()));
            if (source.run >= 0) CHECK(source.glyph >= 0 && source.glyph < static_cast<int32_t>(c.list.runs[static_cast<size_t>(source.run)].glyphs.size()));
        }
        // Searching it must hold as well.
        (void)findText(c.list, text, U"of it");
    }
}
