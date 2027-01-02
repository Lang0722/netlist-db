// The wire of the language server: the framing of its messages, their JSON,
// the columns of the editor, and the URIs of files.
#include <gtest/gtest.h>

#include <sstream>
#include <string>
#include <utility>

#include "lsp/columns.h"
#include "lsp/rpc.h"
#include "lsp/uri.h"
#include "query/json.h"
#include "query/json_value.h"

using spice::lsp::byte_column;
using spice::lsp::Read;
using spice::lsp::read_message;
using spice::lsp::utf16_column;
using spice::lsp::write_message;
using spice::query::parse_json;
using spice::query::Value;

namespace {

Value json_of(std::string_view text) {
    Value value;
    EXPECT_TRUE(parse_json(text, value)) << text;
    return value;
}

bool is_json(std::string_view text) {
    Value value;
    return parse_json(text, value);
}

} // namespace

TEST(LspWire, AMessageIsReadAsItWasWritten) {
    std::string body = R"({"jsonrpc": "2.0", "method": "x", "params": {"t": "µ"}})";
    std::ostringstream bytes;
    write_message(bytes, body);
    write_message(bytes, body);
    std::istringstream input(bytes.str());
    Value message;
    ASSERT_EQ(read_message(input, message), Read::Message);
    EXPECT_EQ(message, json_of(body));
    ASSERT_EQ(read_message(input, message), Read::Message);
    EXPECT_EQ(message, json_of(body));
    EXPECT_EQ(read_message(input, message), Read::End);
}

TEST(LspWire, ABodyThatIsNotJsonIsPassedOver) {
    // (a lone surrogate is not a text that JSON can hold)
    std::string bad = R"({"x": "\ud800"})";
    std::ostringstream bytes;
    bytes << "Content-Length: " << bad.size() << "\r\n\r\n" << bad;
    std::string good = R"({"jsonrpc": "2.0", "method": "x"})";
    write_message(bytes, good);
    std::istringstream input(bytes.str());
    Value message = json_of(R"("not yet read")");
    ASSERT_EQ(read_message(input, message), Read::Message);
    EXPECT_TRUE(message.is_null());
    ASSERT_EQ(read_message(input, message), Read::Message);
    EXPECT_EQ(message, json_of(good));
}

TEST(LspWire, AResponseIsWrittenAsJson) {
    spice::query::JsonWriter out;
    spice::lsp::begin_response(out, json_of("7"));
    out.begin_array();
    out.begin_object();
    out.key("a");
    out.number(1);
    out.end_object();
    out.end_array();
    out.end_object();
    EXPECT_EQ(json_of(out.take()), json_of(R"({"jsonrpc": "2.0", "id": 7, "result": [{"a": 1}]})"));
    EXPECT_EQ(json_of(spice::lsp::error_response(json_of(R"("q")"), -32601, "no such method")),
              json_of(R"({"jsonrpc": "2.0", "id": "q",
                       "error": {"code": -32601, "message": "no such method"}})"));
}

TEST(LspWire, AMessageWithNoLengthIsAnError) {
    std::istringstream input("X: 1\r\n\r\n{}");
    Value message;
    EXPECT_EQ(read_message(input, message), Read::Broken);
}

TEST(LspWire, ABodyCutShortIsAnError) {
    std::istringstream input("Content-Length: 10\r\n\r\n{}");
    Value message;
    EXPECT_EQ(read_message(input, message), Read::Broken);
}

TEST(LspWire, TheHeaderNameIsOfAnyCase) {
    std::istringstream input("content-length: 2\r\nContent-Type: x\r\n\r\n{}");
    Value message;
    ASSERT_EQ(read_message(input, message), Read::Message);
    EXPECT_EQ(message, json_of("{}"));
}

TEST(LspWire, TheJsonReaderIsStrict) {
    for (const char* text : {"{}", "[]", "0", "-0.5e+3", "\"\\u00e9\\ud834\\udd1e\"", "true",
                             " null ", R"({"a": [1, {"b": "c"}]})"}) {
        EXPECT_TRUE(is_json(text)) << text;
    }
    for (const char* text : {"", "{", "[1,]", "{\"a\":1,}", "01", "1.", ".5", "+1", "'a'", "\"\t\"",
                             "nul", "[1] 2", "{\"a\" 1}", "\"\\x\"", "\"\\ud834\"", "\"\\udd1e\"",
                             "\"\xff\"", "\"\xc0\xaf\"", "NaN"}) {
        EXPECT_FALSE(is_json(text)) << text;
    }
    std::string deep(129, '[');
    deep += std::string(129, ']');
    EXPECT_FALSE(is_json(deep));
    std::string nested(128, '[');
    nested += std::string(128, ']');
    EXPECT_TRUE(is_json(nested));
}

// A string is read 8 bytes at a time where it can be: each character that is
// not plain is found at every place of a run of 8.
TEST(LspWire, EveryCharacterOfALongStringIsRead) {
    for (std::size_t at = 0; at < 20; ++at) {
        std::string before(at, 'a');
        std::string after(11, 'z');
        EXPECT_FALSE(is_json("\"" + before + "\x01" + after + "\"")) << at;
        EXPECT_FALSE(is_json("\"" + before + "\"" + after + "\"")) << at;
        EXPECT_FALSE(is_json("\"" + before + "\xff" + after + "\"")) << at;
        EXPECT_FALSE(is_json("\"" + before + after)) << at;
        for (const auto& [written, read] : {std::pair<std::string, std::string>{"\\n", "\n"},
                                            {"\\\"", "\""},
                                            {"é", "é"},
                                            {"\x7f", "\x7f"},
                                            {" ", " "}}) {
            Value value = json_of("\"" + before + written + after + "\"");
            ASSERT_NE(value.string(), nullptr) << at << " " << written;
            EXPECT_EQ(*value.string(), before + read + after) << at << " " << written;
        }
    }
}

TEST(LspWire, AJsonValueIsReadAndWrittenBack) {
    Value value = json_of(R"({"a": [1, 2.5, -3], "b": "é\n\"", "c": null, "d": false})");
    EXPECT_EQ(value["a"][1].number(), 2.5);
    EXPECT_EQ(value["a"][0].natural(), 1u);
    EXPECT_FALSE(value["a"][2].natural().has_value());
    EXPECT_EQ(*value["b"].string(), "é\n\"");
    EXPECT_TRUE(value["c"].is_null());
    EXPECT_TRUE(value.has("c"));
    EXPECT_FALSE(value.has("e"));
    EXPECT_TRUE(value["e"]["f"][3].is_null());
    EXPECT_EQ(value["d"].boolean(), false);
    EXPECT_EQ(json_of(spice::query::to_json(value)), value);
    // the members of an object are equal in any order; the last of a name is read
    EXPECT_EQ(json_of(R"({"x": 1, "y": 2})"), json_of(R"({"y": 2, "x": 1})"));
    EXPECT_EQ(json_of(R"({"x": 1, "x": 2})")["x"].natural(), 2u);
    EXPECT_NE(json_of("[1, 2]"), json_of("[2, 1]"));
    EXPECT_NE(json_of("1.0"), json_of("1"));
    EXPECT_EQ(json_of("1.0"), json_of("1e0"));
    EXPECT_EQ(spice::query::to_json(json_of("[-3, -2.5, 18446744073709551615]")),
              "[-3,-2.5e0,18446744073709551615]");
}

TEST(LspWire, BytesAndColumnsAgree) {
    std::string line = "µ𝄞x y";
    for (std::size_t at = 0; at < line.size(); ++at) {
        if ((static_cast<unsigned char>(line[at]) & 0xC0) == 0x80) continue;
        EXPECT_EQ(byte_column(line, utf16_column(line, at)), at);
    }
    // `x` is after one unit (`µ`) and two (`𝄞`)
    std::size_t x = line.find('x');
    EXPECT_EQ(utf16_column(line, x), 3u);
    EXPECT_EQ(byte_column(line, 3), x);
    EXPECT_EQ(byte_column(line, 99), line.size());
    EXPECT_EQ(utf16_column(line, 99), 6u);
}

TEST(LspWire, APathSurvivesTheUri) {
    for (const char* path : {"/a/b c/$d/é.sp", "/x.sp"}) {
        std::string uri = spice::lsp::uri_of(path);
        EXPECT_EQ(uri.rfind("file:///", 0), 0u) << uri;
        EXPECT_EQ(uri.find(' '), std::string::npos) << uri;
        std::string back;
        EXPECT_TRUE(spice::lsp::path_of_uri(uri, back)) << uri;
        EXPECT_EQ(back, path);
    }
    std::string path;
    EXPECT_TRUE(spice::lsp::path_of_uri("file:///c%3A/d/x.sp", path));
    EXPECT_EQ(path, "c:/d/x.sp");
    EXPECT_FALSE(spice::lsp::path_of_uri("untitled:x", path));
}

TEST(LspWire, DotsAreRemovedByTheText) {
    for (const auto& [path, normal_form] :
         {std::pair{"/a/b/../c/./d.sp", "/a/c/d.sp"}, std::pair{"/a/../../b", "/b"},
          std::pair{"a/../../b", "../b"}, std::pair{"/a/b", "/a/b"}}) {
        EXPECT_EQ(spice::lsp::normal(path), normal_form) << path;
    }
}
