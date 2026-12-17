// The copy of a file in parts (`netlist-lsp split`), read by the parser: it is
// the same deck as the original.
#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "lsp/split.h"
#include "query/diagnostics.h"
#include "query/json.h"
#include "query/session.h"
#include "query/subckts.h"
#include "query/summary.h"
#include "temp_folder.h"

namespace fs = std::filesystem;
using spice::language::SplitSize;
using spice::lsp::split_command;
using spice::lsp::split_file;
using spice::lsp::SplitDone;

namespace {

SplitSize lines(std::size_t lines) { return SplitSize{SIZE_MAX, lines}; }

// What the queries say of the deck `path`: the totals (but not how many files
// it has), each definition, and the diagnostics.
std::string read(const fs::path& path) {
    spice::query::LoadOptions options;
    options.path = path.string();
    spice::query::LoadError load_error;
    std::unique_ptr<spice::query::Session> net = spice::query::Session::load(options, load_error);
    EXPECT_NE(net, nullptr) << load_error.message;
    if (net == nullptr) return "";
    spice::query::Page all;
    all.limit = SIZE_MAX;
    spice::query::Summary summary = spice::query::summary(*net);
    summary.files = 0;
    std::ostringstream out;
    out << spice::query::to_json(summary) << "\n";
    spice::query::Paged<spice::query::SubcktRow> subckts;
    spice::query::QueryError error;
    EXPECT_TRUE(spice::query::list_subckts(*net, "", spice::query::SubcktSort::Name, all, subckts,
                                           error))
        << error.message;
    for (const spice::query::SubcktRow& row : subckts.items) {
        out << row.name << " (" << row.ports << ", " << row.devices << ", ";
        out << (row.has_x_lines ? std::to_string(row.x_lines) : "none") << ", ";
        out << (row.has_copies ? std::to_string(row.copies) : "none") << ")\n";
    }
    spice::query::Paged<spice::query::DiagnosticRow> found;
    EXPECT_TRUE(spice::query::diagnostics(*net, nullptr, all, found, error)) << error.message;
    for (const spice::query::DiagnosticRow& row : found.items) {
        out << row.level << " " << row.code << "\n";
    }
    return out.str();
}

std::string read_text(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

// A cell library with one section: 30 cells of two devices
std::string library() {
    std::string text = ".lib tt\n.model nch nmos level=1\n";
    for (int cell = 0; cell < 30; ++cell) {
        std::string n = std::to_string(cell);
        text += "* cell " + n + "\n";
        text += ".subckt cell" + n + " a y\n";
        text += "m1 y a 0 0 nch\n+ w=1u l=0.1u\nr1 a y 1k\n.ends\n";
    }
    text += ".endl\n";
    return text;
}

// A deck that reads the library `cells.l` beside it: a long subckt (with a
// definition inside it), short ones, and what a split leaves whole.
std::string deck() {
    std::string text = "the title\n.param vdd=1.8\n.lib 'cells.l' tt\n";
    text += ".subckt long in out\n.subckt local a y\nx1 a y cell3\n.ends\n";
    for (int row = 0; row < 60; ++row) {
        std::string n = std::to_string(row);
        text += "x" + n + " in n" + n + " local\n";
        text += "* the load of row " + n + "\nc" + n + " n" + n + " 0\n+ 1f\n";
    }
    text += ".ends long\n";
    for (int cell = 0; cell < 20; ++cell) {
        text += ".subckt wrap" + std::to_string(cell) + " a y\nx1 a y cell" +
                std::to_string(cell) + "\n.ends\n";
    }
    text += ".if (vdd > 1)\nr9 a b 1\n.else\nr9 a b 2\n.endif\n";
    text += "xl a b long\nxw a b wrap7\nv1 a 0 vdd\n";
    text += ".alter\n.param vdd=1.2\n.end\n";
    return text;
}

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

} // namespace

TEST(LspSplit, TheParserReadsTheCopyAsTheOriginal) {
    TempFolder dir;
    dir.write("cells.l", library());
    fs::path big = dir.write("big.sp", deck());
    std::string original = read(big);
    EXPECT_TRUE(contains(original, R"("definitions":52)")) << original;
    for (std::size_t limit : {5, 12, 40, 150}) {
        SplitDone done;
        std::string error;
        ASSERT_TRUE(split_file(big.string(), lines(limit), true, done, error)) << error;
        EXPECT_EQ(fs::path(done.top), dir.path() / "big.split.sp");
        EXPECT_TRUE(done.long_pieces.empty()) << limit << " lines";
        EXPECT_EQ(read(done.top), original) << limit << " lines";
    }
    EXPECT_EQ(read_text(big), deck());
}

TEST(LspSplit, ALongSectionOfALibraryIsReadThroughItsParts) {
    TempFolder dir;
    fs::path cells = dir.write("cells.l", library());
    SplitDone done;
    std::string error;
    ASSERT_TRUE(split_file(cells.string(), lines(20), false, done, error)) << error;
    EXPECT_EQ(fs::path(done.top), dir.path() / "cells.split.l");
    EXPECT_GT(done.parts, 5u);
    auto calls = [](const std::string& library) {
        return "t\n.lib '" + library + "' tt\nx1 a b cell29\nx2 a b cell0\n";
    };
    fs::path a = dir.write("a.sp", calls("cells.l"));
    fs::path b = dir.write("b.sp", calls("cells.split.l"));
    std::string original = read(a);
    EXPECT_TRUE(contains(original, R"("definitions":30)")) << original;
    EXPECT_EQ(read(b), original);
}

TEST(LspSplit, TheCommandWritesACopyOnce) {
    TempFolder dir;
    fs::path file = dir.write("big.sp", deck());
    dir.write("big.split.old.sp", "kept\n");
    auto run = [&](std::vector<std::string> more, std::string& out) {
        more.insert(more.begin(), file.string());
        return split_command(more, out);
    };
    // the path of the file that includes the parts, then what was done
    std::string out;
    ASSERT_TRUE(run({"--lines", "100"}, out)) << out;
    fs::path top = dir.path() / "big.split.sp";
    EXPECT_EQ(out.substr(0, out.find('\n')), top.string());
    EXPECT_TRUE(contains(out, "5 parts beside big.sp")) << out;
    // a copy that is there stays, unless it is to be replaced
    std::string again;
    EXPECT_FALSE(run({"--lines", "30"}, again));
    EXPECT_TRUE(contains(again, "is there already")) << again;
    EXPECT_TRUE(fs::exists(dir.path() / "big.split.005.sp"));
    ASSERT_TRUE(run({"--lines", "150", "--replace"}, out)) << out;
    EXPECT_TRUE(contains(out, "4 parts beside big.sp")) << out;
    EXPECT_FALSE(fs::exists(dir.path() / "big.split.005.sp"));
    EXPECT_EQ(read_text(dir.path() / "big.split.old.sp"), "kept\n");
    // a file within the limit, and arguments that are wrong
    std::string small;
    EXPECT_FALSE(run({"--replace"}, small));
    EXPECT_TRUE(contains(small, "nothing to split")) << small;
    std::string zero;
    EXPECT_FALSE(run({"--lines", "0"}, zero));
    EXPECT_TRUE(contains(zero, "--lines needs a number")) << zero;
    std::string usage;
    EXPECT_FALSE(split_command({}, usage));
    EXPECT_EQ(usage.rfind("netlist-lsp split <file>", 0), 0u) << usage;
}
