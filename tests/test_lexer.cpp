#include <string>
#include <vector>

#include "check.h"
#include "pdf/error.h"
#include "pdf/lexer.h"
#include "pdf/parser.h"

using namespace minipdf::pdf;

namespace {

// The tokens point into `s`, which must outlive them.
std::vector<Token> lexAll(const std::string& s) {
    Lexer lexer(s);
    std::vector<Token> out;
    for (Token t = lexer.next(); t.type != Tok::Eof; t = lexer.next()) out.push_back(t);
    return out;
}

std::string stringOf(const std::string& source) {
    Lexer lexer(source);
    Token t = lexer.next();
    std::string scratch;
    return std::string(Lexer::stringBytes(t, scratch));
}

Object parse(const std::string& source) {
    Lexer lexer(source);
    Parser parser(lexer);
    return parser.parseObject();
}

}  // namespace

TEST(lexer_numbers) {
    const std::string source = "12 -7 +3 4.5 -.5 4. 0003 1.2.3 --5 - 123456789012345678901234";
    std::vector<Token> t = lexAll(source);
    CHECK_EQ(t.size(), size_t(11));
    CHECK(t[0].type == Tok::Int && t[0].i == 12);
    CHECK(t[1].type == Tok::Int && t[1].i == -7);
    CHECK(t[2].type == Tok::Int && t[2].i == 3);
    CHECK(t[3].type == Tok::Real);
    CHECK_NEAR(t[3].r, 4.5, 1e-12);
    CHECK(t[4].type == Tok::Real);
    CHECK_NEAR(t[4].r, -0.5, 1e-12);
    CHECK(t[5].type == Tok::Real);
    CHECK_NEAR(t[5].r, 4.0, 1e-12);
    CHECK(t[6].type == Tok::Int && t[6].i == 3);
    CHECK(t[7].type == Tok::Keyword);  // not a number
    CHECK(t[8].type == Tok::Keyword);
    CHECK(t[9].type == Tok::Keyword);
    CHECK(t[10].type == Tok::Real);    // too long for an integer
    CHECK_NEAR(t[10].r, 1.2345678901234568e23, 1e9);
    CHECK_NEAR(t[0].r, 12.0, 0);       // integers also carry their value as a real
}

TEST(lexer_strings) {
    CHECK_EQ(stringOf("(plain)"), std::string("plain"));
    CHECK_EQ(stringOf("(a(b)c)"), std::string("a(b)c"));
    CHECK_EQ(stringOf("(a\\)b\\(c\\\\)"), std::string("a)b(c\\"));
    CHECK_EQ(stringOf("(\\101\\7x\\1234)"), std::string("A\ax" "S4"));
    CHECK_EQ(stringOf("(\\n\\r\\t\\b\\f\\q)"), std::string("\n\r\t\b\fq"));
    CHECK_EQ(stringOf("(one\\\ntwo)"), std::string("onetwo"));       // continued line
    CHECK_EQ(stringOf("(one\\\r\ntwo)"), std::string("onetwo"));
    CHECK_EQ(stringOf("(one\r\ntwo)"), std::string("one\ntwo"));     // end of line reads as \n
    CHECK_EQ(stringOf("()"), std::string(""));
    CHECK_EQ(stringOf("<48 65 6C6c 6F>"), std::string("Hello"));
    CHECK_EQ(stringOf("<7>"), std::string("\x70"));                  // odd digit count: last is 0
    CHECK_EQ(stringOf("<>"), std::string(""));
}

TEST(lexer_names_and_structure) {
    const std::string source = "/Name /A#20B /#zz / <</K[1]>> % comment ) (\n obj R true{}";
    std::vector<Token> t = lexAll(source);
    CHECK_EQ(t.size(), size_t(15));
    CHECK(t[0].type == Tok::Name);
    CHECK_EQ(Lexer::nameOf(t[0]), std::string("Name"));
    CHECK_EQ(Lexer::nameOf(t[1]), std::string("A B"));
    CHECK_EQ(Lexer::nameOf(t[2]), std::string("#zz"));  // not a valid escape: kept as written
    CHECK_EQ(Lexer::nameOf(t[3]), std::string(""));
    CHECK(t[4].type == Tok::DictOpen);
    CHECK(t[5].type == Tok::Name);
    CHECK(t[6].type == Tok::ArrayOpen);
    CHECK(t[7].type == Tok::Int);
    CHECK(t[8].type == Tok::ArrayClose);
    CHECK(t[9].type == Tok::DictClose);
    CHECK(t[10].isKeyword("obj"));
    CHECK(t[11].isKeyword("R"));
    CHECK(t[12].isKeyword("true"));
    CHECK(t[13].isKeyword("{"));
    CHECK(t[14].isKeyword("}"));
}

TEST(lexer_token_positions) {
    const std::string source = "  12 (ab) /N";
    std::vector<Token> t = lexAll(source);
    CHECK_EQ(t.size(), size_t(3));
    CHECK_EQ(t[0].start, size_t(2));
    CHECK_EQ(t[0].end, size_t(4));
    CHECK_EQ(t[1].start, size_t(5));
    CHECK_EQ(t[1].end, size_t(9));
    CHECK_EQ(t[2].end, source.size());
}

TEST(lexer_survives_cut_off_input) {
    for (const char* source : {"(never closed", "(ends in backslash\\", "<4865", "/", "<<", "<", "%", "", "12.", "((("}) {
        std::vector<Token> t = lexAll(source);
        CHECK(t.size() <= 2);
    }
    CHECK_EQ(stringOf("(never closed"), std::string("never closed"));
    CHECK_EQ(stringOf("<4865"), std::string("He"));
}

TEST(parser_objects) {
    Object o = parse("<< /A 1 /B [1 2 0 R (s) /N -2.5 true null] /C << /D /E >> /F false >>");
    CHECK(o.isDict());
    const Dict& d = o.asDict();
    CHECK_EQ(d.get("A").asInt(), 1);
    const Array& b = d.get("B").asArray();
    CHECK_EQ(b.size(), size_t(7));
    CHECK_EQ(b[0].asInt(), 1);
    CHECK(b[1].isRef());
    CHECK_EQ(b[1].asRef().num, 2);
    CHECK_EQ(b[1].asRef().gen, 0);
    CHECK_EQ(b[2].asString(), std::string("s"));
    CHECK(b[3].isName("N"));
    CHECK_NEAR(b[4].asNumber(), -2.5, 1e-12);
    CHECK(b[5].asBool());
    CHECK(b[6].isNull());
    CHECK(d.get("C").asDict().get("D").isName("E"));
    CHECK(!d.get("F").asBool(true));
    CHECK(d.get("Missing").isNull());
    CHECK(!d.has("Missing"));
}

TEST(parser_references_need_all_three_tokens) {
    const Object array = parse("[1 2 3 R 4 5 6]");
    const Array& a = array.asArray();
    CHECK_EQ(a.size(), size_t(5));
    CHECK_EQ(a[0].asInt(), 1);
    CHECK(a[1].isRef());
    CHECK_EQ(a[1].asRef().num, 2);
    CHECK_EQ(a[1].asRef().gen, 3);
    CHECK_EQ(a[2].asInt(), 4);
    CHECK_EQ(a[4].asInt(), 6);
    CHECK(parse("7 0").isInt());
    CHECK(parse("-7 0 R").isInt());
}

TEST(parser_wrong_type_accessors_give_fallbacks) {
    Object n = parse("42");
    CHECK_EQ(n.asString(), std::string(""));
    CHECK_EQ(n.asName(), std::string(""));
    CHECK(n.asArray().empty());
    CHECK(n.asDict().empty());
    CHECK(n.asStream() == nullptr);
    CHECK_EQ(parse("/X").asInt(9), 9);
    CHECK_NEAR(parse("(s)").asNumber(1.5), 1.5, 0);
    CHECK_EQ(parse("3.9").asInt(), 3);
}

TEST(parser_tolerates_damage) {
    // A dictionary left open stops at the keyword that ends the object.
    Object open = parse("<< /A 1 /B 2 endobj 7 0 obj");
    CHECK(open.isDict());
    CHECK_EQ(open.asDict().get("B").asInt(), 2);
    // Junk between entries is skipped; a key with no value is dropped.
    Object junk = parse("<< 12 /A 1 (x) /B >>");
    CHECK_EQ(junk.asDict().get("A").asInt(), 1);
    CHECK(junk.asDict().get("B").isNull());
    CHECK(parse("[1 2").asArray().size() == 2);
    CHECK(parse("").isNull());
    CHECK(parse("]").isNull());
}

TEST(parser_refuses_bottomless_nesting) {
    CHECK_THROWS(parse(std::string(5000, '[')), PdfError);
    std::string dicts;
    for (int i = 0; i < 300; ++i) dicts += "<< /A ";
    CHECK_THROWS(parse(dicts), PdfError);
    CHECK(parse(std::string(50, '[') + std::string(50, ']')).isArray());
}

TEST(object_repr) {
    CHECK_EQ(parse("<< /A [1 2.50 (x\\)) /N] /R 3 0 R >>").repr(), std::string("<< /A [1 2.5 (x\\)) /N] /R 3 0 R >>"));
    CHECK_EQ(formatNumber(3.0), std::string("3"));
    CHECK_EQ(formatNumber(-0.00001), std::string("0"));
    CHECK_EQ(formatNumber(72.126, 2), std::string("72.13"));
}
