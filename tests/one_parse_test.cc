// The rules for the text of a netlist are those of the parser: what the
// loader, the queries and the editor read is what the parse tree holds.
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "query_golden.h"
#include "query_hier.h"
#include "spice/parser.h"
#include "temp_folder.h"

using namespace query_hier;
using spice::Deck;
using spice::ParamFunction;
using spice::Scope;
using spice::Source;
using spice::text_of;
using std::string;

namespace {

Deck parse_text(const TempFolder& folder, const string& text) {
    return spice::parse_deck({folder.write("deck.sp", "* t\n" + text).string()});
}

} // namespace

// A `$` in a word that starts with a letter is a part of the word, in the
// arguments of a source function too.
TEST(OneParse, DollarOfANameInSourceArguments) {
    TempFolder folder;
    Deck deck = parse_text(folder, ".param a$b=3\n"
                                   "v1 1 0 pulse(a$b 1 0 1n)\n"
                                   "v2 2 0 pulse(0 1 $ a comment )\n"
                                   "+ 0 1n)\n"
                                   "v3 3 0 pulse(0 1u$ a comment )\n"
                                   "+ 0 1n)\n");
    const Scope& root = deck.files[0]->root;
    EXPECT_TRUE(root.diagnostics.empty());
    ASSERT_EQ(root.voltage_sources.size(), 3u);
    for (const Source& source : root.voltage_sources) EXPECT_EQ(source.func_args.size(), 4u);
}

// The same in a value that an answer shows on one line
TEST(OneParse, DollarOfANameInAnAnswer) {
    TempFolder folder;
    Net net = load_text(folder, "dollar",
                        "* t\n.param a$b=3 c=4\n.subckt s n p=1\nr1 n 0 p\n.ends\n"
                        "x1 1 s p=max(a$b, $ a comment\n+ c)\n");
    const auto lines = net.instances_of("s", all_page()).get();
    ASSERT_EQ(lines.items.size(), 1u);
    ASSERT_EQ(lines.items[0].overrides.size(), 1u);
    EXPECT_EQ(lines.items[0].overrides[0].text, "max(a$b, c)");
}

// A section is blanked of the definitions inside it, as the parser reads a
// definition: a call goes on on a `+` line, and a quoted word is a file.
TEST(OneParse, LibraryCallInsideASection) {
    TempFolder folder;
    folder.write("n.lib", ".lib inner\n.param deep=9\n.endl\n");
    folder.write("m.lib", ".lib tt\n.lib 'n.lib'\n+ inner\n.lib nested $ part of tt\n"
                          ".param after=2\n.endl tt\n");
    Deck deck = parse_text(folder, ".lib 'm.lib' tt\n");
    ASSERT_EQ(deck.files.size(), 3u);
    for (const auto& file : deck.files) EXPECT_TRUE(file->root.diagnostics.empty()) << file->path;
    EXPECT_EQ(deck.files[2]->section, "inner");
}

// A `key=value` among the arguments of a PWL, with spaces around its `=`
TEST(OneParse, KeyAmongTheArgumentsOfAPwl) {
    TempFolder folder;
    Net net = load_text(folder, "pwl_key",
                        "* t\nv1 1 0 pwl(0 1 1n 3 td=-0.5n)\nv2 2 0 pwl(0 1 1n 3 td = '-0.5n')\n"
                        "v3 3 0 pwl(0 1 1n 3) td=-0.5n\n");
    for (const char* name : {"v1", "v2", "v3"}) {
        EXPECT_DOUBLE_EQ(query_golden::param_of(net, name, "dc").value, 2.0) << name;
    }
    EXPECT_TRUE(problems(net).empty());
}

// The head of a function is read once: any text between the commas is an
// argument, and no parameter has such a name.
TEST(OneParse, HeadOfAFunction) {
    TempFolder folder;
    Deck deck = parse_text(folder, ".param f(x)=5 g(x.y, z)=2 h( a ,\n+ b )='a+b' p=1\n");
    const Scope& root = deck.files[0]->root;
    EXPECT_TRUE(root.diagnostics.empty());
    ASSERT_EQ(root.param_functions.size(), 3u);
    EXPECT_EQ(root.params.size(), 1u);
    const ParamFunction& g = root.param_functions[1];
    ASSERT_EQ(g.args.size(), 2u);
    EXPECT_EQ(text_of(deck.files[0]->text, g.args[0]), "x.y");
    EXPECT_EQ(text_of(deck.files[0]->text, g.args[1]), "z");
}

// The include lines of a definition are those that the parser read.
TEST(OneParse, IncludeLinesOfADefinition) {
    TempFolder folder;
    folder.write("zz.inc", "r9 a b 1\n");
    Net net = load_text(folder, "includes",
                        "* t\n.subckt s n\n.include '../zz.inc'\n.included_not 3\n"
                        ".lib tt\n.endl\n.subckt in a\n.inc '../zz.inc'\nr1 a 0 1\n.ends\n"
                        "r1 n 0 1\n.ends\nx1 1 s\n");
    const std::vector<string> caveats = net.subckt_text("s", all_page()).get().caveats;
    ASSERT_EQ(caveats.size(), 1u);
    EXPECT_NE(caveats[0].find("has 2 `.include`"), string::npos) << caveats[0];
}
