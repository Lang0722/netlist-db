// The walk of instance paths on small decks, and the paths below a scope
// that another tool writes. The answers on the decks of the repository are
// checked through `element_info` (answers.py).
#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/old/defs.h"
#include "query/old/dspf/fit.h"
#include "query/old/load.h"
#include "query/old/netkey.h"
#include "query/old/paths/below.h"
#include "query/old/paths/flat.h"
#include "query/old/paths/caveats.h"
#include "query/old/paths/elem_names.h"
#include "query/old/paths/walk.h"
#include "query/old/show.h"
#include "temp_folder.h"

namespace {

using namespace spice::query;
using namespace spice::query::old;
using std::string;

Database load_file(const string& path) {
    LoadOptions options;
    options.path = path;
    Database db;
    LoadError error;
    EXPECT_TRUE(load(options, db, error));
    return db;
}

Database load_text(const string& text) {
    TempFolder folder;
    return load_file(folder.write("main.sp", text).string());
}

string repo(const string& file) { return string(SPICE_REPO_DIR) + "/" + file; }

// The qualified names of the definitions that hold the elements of
// `path`, in order; `{"<error>"}` when the walk fails
std::vector<string> holders(const Database& db, const string& path) {
    Walk walked;
    QueryError error;
    if (!walk(db, path, Want::Element, walked, error)) return {"<error>"};
    std::vector<string> names;
    for (const Walk::Line& line : walked.lines()) names.push_back(def_name(db, line.at.holder));
    return names;
}

// The kind of the error of the walk of `path`, and its message in `message`
QueryError::Kind walk_error(const Database& db, const string& path, Want want, string& message) {
    Walk walked;
    QueryError error;
    EXPECT_FALSE(walk(db, path, want, walked, error));
    message = error.message;
    return error.kind;
}

bool contains(const string& text, const string& part) { return text.find(part) != string::npos; }

} // namespace

TEST(Walk, TheLevelsOfAPath) {
    const Database db = load_file(repo("golden/cases/nested_def/deck.sp"));
    using Names = std::vector<string>;
    EXPECT_TRUE(holders(db, "").empty());
    EXPECT_TRUE(holders(db, " . ").empty());
    EXPECT_EQ(holders(db, "X1.xd.XC.rc"),
              Names({"(top level)", "outer", "outer>deep", "outer>cell"}));
    // the `cell` of the top level, for an X line of the top level
    EXPECT_EQ(holders(db, "x2.rc"), Names({"(top level)", "cell"}));

    Walk walked;
    QueryError error;
    ASSERT_TRUE(walk(db, "X1.xd.XC.rc", Want::Element, walked, error));
    EXPECT_EQ(walked.path, "x1.xd.xc.rc");
    EXPECT_EQ(walked.end, Walk::End::Element);
    const ElemAt rc = walked.element();
    EXPECT_EQ(db.name(db.def(rc.holder).elements[rc.elem].name), "rc");
    ASSERT_EQ(walked.levels.size(), 4u);
    EXPECT_EQ(walked.levels[3].name_length, string("x1.xd.xc").size());
    // `deep` is inside `outer`, which nests the `cell` that it calls
    EXPECT_EQ(walked.levels[2].scope.context, std::vector<DefId>({walked.levels[1].def()}));

    string message;
    EXPECT_EQ(walk_error(db, "x1.nosuch", Want::Element, message), QueryError::Kind::NotFound);
    EXPECT_EQ(walk_error(db, "x1.", Want::Element, message), QueryError::Kind::BadArgument);
    EXPECT_TRUE(contains(message, "ends with `.`"));
    EXPECT_EQ(walk_error(db, "x1.xc.rc.r9", Want::Element, message),
              QueryError::Kind::BadArgument);
    EXPECT_TRUE(contains(message, "`x1.xc.rc` is a resistor, not a subckt instance"));
}

TEST(PathCandidates, TheElementsThatContinueAPath) {
    const Database db = load_text("* t\n"
                                  ".subckt cell a\nr1 a 0 1\n.ends\n"
                                  "x1.r1 1 cell\n"
                                  "r1 1 0 1\n"
                                  "x1 1 cell\n"
                                  "r1 1 0 2\n"
                                  ".alter\n"
                                  "r7 1 0 1\n");
    const std::vector<Element>& top = db.def(kRoot).elements;
    auto names = [&](const string& rest) {
        std::vector<string> found;
        for (const PathCandidate& c : path_candidates(db, kRoot, rest)) {
            EXPECT_EQ(db.name(top[c.elem].name).size(), c.length);
            found.push_back(string(db.name(top[c.elem].name)));
        }
        return found;
    };
    using Names = std::vector<string>;
    // in the order of the lines, each name at a `.` or at the end
    EXPECT_EQ(names("x1.r1"), Names({"x1.r1", "x1"}));
    EXPECT_EQ(names("X1.R1.r1"), Names({"x1.r1", "x1"}));
    EXPECT_EQ(names("x1"), Names({"x1"}));
    EXPECT_EQ(names("x1.r"), Names({"x1"}));
    EXPECT_EQ(names("x"), Names());
    // the first line of a name, and no line of an `.alter` block
    const std::vector<PathCandidate> r1 = path_candidates(db, kRoot, "r1");
    ASSERT_EQ(r1.size(), 1u);
    EXPECT_EQ(r1[0].elem, 1u);
    EXPECT_EQ(names("r7"), Names());
}

TEST(Walk, OneFullNameOfTwoElements) {
    const Database db = load_text("* t\n"
                                  ".subckt cell a\nr2 a 0 1\nr9 a 0 9\n.ends\n"
                                  ".subckt other a\nr5 a 0 5\n.ends\n"
                                  "x1 1 cell\n"
                                  "x1.r2 1 other\n");
    // `x1.r2` names the instance `x1.r2` of the top level and the `r2` of
    // `x1`. As an element, HSPICE splits the path at its last `.`: the
    // device of `x1` (golden `elem_dotted_name_collision`)
    Walk walked;
    QueryError error;
    ASSERT_TRUE(walk(db, "x1.r2", Want::Element, walked, error));
    EXPECT_EQ(def_name(db, walked.element().holder), "cell");
    EXPECT_EQ(walked.end, Walk::End::Element);
    ASSERT_EQ(walked.caveats.size(), 1u);
    EXPECT_TRUE(contains(walked.caveats[0], "names 2 elements"));
    // as a scope, it is the instance
    ASSERT_TRUE(walk(db, "x1.r2", Want::Instance, walked, error));
    EXPECT_EQ(walked.end, Walk::End::Instance);
    EXPECT_EQ(def_name(db, walked.binding()), "other");
    EXPECT_EQ(holders(db, "x1.r2.r5"), std::vector<string>({"(top level)", "other"}));
    EXPECT_EQ(holders(db, "x1.r9"), std::vector<string>({"(top level)", "cell"}));

    EXPECT_FALSE(walk(db, "x1.r3", Want::Element, walked, error));
    EXPECT_EQ(error.kind, QueryError::Kind::NotFound);
    EXPECT_EQ(error.suggestions, std::vector<string>({"x1.r2", "x1.r9"}));
}

TEST(Walk, ADeviceOfALaterInstanceIsHidden) {
    // `cellb` (the `xa.xb` of `wrap`, under `x0`) gets the name `x0.xa.xb`
    // first; `cella` (the `xb` of `mid`, under `x0.xa`) is the later
    // instance with that name: its `rc` has no path
    const Database db = load_text("* t\n"
                                  ".subckt cella a b\nrc a b 2\n.ends\n"
                                  ".subckt cellb a b\nrd a b 3\n.ends\n"
                                  ".subckt mid a b\nxb a b cella\n.ends\n"
                                  ".subckt wrap a b\nxa.xb a b cellb\n.ends\n"
                                  "x0 1 0 wrap\n"
                                  "x0.xa 1 0 mid\n");
    string message;
    EXPECT_EQ(walk_error(db, "x0.xa.xb.rc", Want::Element, message),
              QueryError::Kind::BadArgument);
    EXPECT_TRUE(contains(message, "hier_dotted_collision_hidden"));
    EXPECT_TRUE(contains(message, "(a `cella`)"));
    EXPECT_TRUE(contains(message, "(a `cellb`)"));
    EXPECT_EQ(holders(db, "x0.xa.xb.rd"), std::vector<string>({"(top level)", "wrap", "cellb"}));

    // the shared name is a caveat of the walk
    Walk walked;
    QueryError error;
    EXPECT_TRUE(walk(db, "x0.xa.xb.rd", Want::Element, walked, error));
    ASSERT_EQ(walked.caveats.size(), 1u);
    EXPECT_TRUE(contains(walked.caveats[0], "2 instances have the full name `x0.xa.xb`"));
}

TEST(Walk, ADeckOfDefinitionsAloneHasNoPaths) {
    const Database db = load_text("* t\n.subckt cell a\nr1 a 0 1\n.ends\n");
    string message;
    EXPECT_EQ(walk_error(db, "", Want::Instance, message), QueryError::Kind::BadArgument);
    EXPECT_TRUE(contains(message, "a bare netlist"));
}

TEST(PathCaveats, OfEachLevel) {
    const Database db = load_text("* t\n"
                                  ".subckt cell a b\nr1 a b 1\nr1 a b 2\n.ends\n"
                                  ".subckt mid a b\nx1 a cell m=0\nx2 a b cell\n.ends\n"
                                  "x0 1 0 mid m=-1\n"
                                  "x9 1 mid\n");
    Walk walked;
    QueryError error;
    EXPECT_TRUE(walk(db, "x0.x1.r1", Want::Element, walked, error));
    const std::vector<string> caveats = path_caveats(db, walked);
    ASSERT_EQ(caveats.size(), 3u);
    EXPECT_TRUE(contains(caveats[0], "`x1` has 1 nodes, but subckt `cell` has 2 ports"));
    EXPECT_TRUE(contains(caveats[1], "`x0` has `m=-1`"));
    EXPECT_TRUE(contains(caveats[1], "(1 more line on the path has the same problem)"));
    EXPECT_TRUE(contains(caveats[2], "`r1` names more than one element line in `cell`"));
}

TEST(PathsBelow, ResolveEachPrefixOnce) {
    const Database db = load_file(repo("query/tests/dspf_hier/pre.sp"));
    const DefId top = find_def(db, "top").def;
    PathsBelow tree(db, BindScope{top, root_context(db, top)}, "/");
    std::uint32_t xi0 = 0;
    std::uint32_t again = 0;
    BelowMiss miss;
    EXPECT_TRUE(tree.instance("XB0/xi0", xi0, miss));
    EXPECT_EQ(tree.level(xi0).path, "xb0.xi0");
    EXPECT_EQ(def_name(db, tree.level(xi0).scope.def), "inv");
    // the scope, `xb0`, `xb0/xi0`
    EXPECT_EQ(tree.size(), 3u);
    EXPECT_TRUE(tree.instance("xb0/XI0", again, miss));
    EXPECT_EQ(again, xi0);
    EXPECT_TRUE(tree.instance("", again, miss));
    EXPECT_EQ(again, 0u);
    BelowElement element;
    EXPECT_TRUE(tree.element("xb0/xi0/mn1", element, miss));
    EXPECT_EQ(element.at, xi0);
    EXPECT_EQ(tree.size(), 3u);

    // a device on the path, and a name that is not there
    EXPECT_FALSE(tree.instance("xb0/xi0/mn1/x", again, miss));
    EXPECT_EQ(miss.why, BelowMiss::Why::NotInstance);
    EXPECT_EQ(miss.start, 8u);
    EXPECT_EQ(miss.end, 11u);
    EXPECT_FALSE(tree.element("xb1/xq/mn1", element, miss));
    EXPECT_EQ(miss.why, BelowMiss::Why::NoElement);
    EXPECT_EQ(miss.start, 4u);
    EXPECT_EQ(miss.end, 6u);
    EXPECT_EQ(tree.level(miss.at).path, "xb1");
    // a miss is kept for the longer paths
    BelowMiss longer;
    EXPECT_FALSE(tree.instance("xb1/xq/a/b", again, longer));
    EXPECT_EQ(longer.start, 4u);
    EXPECT_EQ(longer.end, 6u);
    EXPECT_EQ(longer.at, miss.at);
    EXPECT_FALSE(tree.element("xb0/mn9", element, miss));
    EXPECT_EQ(miss.start, 4u);
    EXPECT_EQ(miss.end, 7u);

    // the device letter in front of a path
    std::string_view rest;
    EXPECT_TRUE(without_device_letter("MXB0/XI0/mn1", "/", rest));
    EXPECT_EQ(rest, "XB0/XI0/mn1");
    EXPECT_FALSE(without_device_letter("XB0/XI0/MN1", "/", rest));
    EXPECT_FALSE(without_device_letter("mn1", "/", rest));
}

// A path is cut at each `.`, then at the root.
TEST(ScopeCuts, DeepestFirst) {
    const std::vector<ScopeCut> cuts = scope_cuts("x1.x2.m3");
    ASSERT_EQ(cuts.size(), 3u);
    EXPECT_EQ(cuts[0].at, "x1.x2");
    EXPECT_EQ(cuts[0].rest_at, 6u);
    EXPECT_EQ(cuts[1].at, "x1");
    EXPECT_EQ(cuts[1].rest_at, 3u);
    EXPECT_TRUE(cuts[2].at.empty());
    EXPECT_EQ(cuts[2].rest_at, 0u);
}

TEST(BlocksBelow, KeepTheFirst) {
    const Database db = load_file(repo("query/tests/dspf_hier/pre.sp"));
    const DefId top = find_def(db, "top").def;
    PathsBelow tree(db, BindScope{top, root_context(db, top)}, "/");
    std::uint32_t xb0 = 0;
    std::uint32_t xb1 = 0;
    BelowMiss miss;
    EXPECT_TRUE(tree.instance("xb0", xb0, miss));
    EXPECT_TRUE(tree.instance("xb1", xb1, miss));
    const std::uint32_t mid = asked_key(db, "mid");
    const std::uint32_t a = asked_key(db, "a");

    dspf::BlocksBelow below;
    below.add(xb0, mid, 0);
    below.add(xb0, mid, 1);
    below.add(xb1, mid, 2);
    below.add(xb1, a, 3);
    below.finish(tree);
    EXPECT_EQ(below.size(), 3u);
    std::uint32_t block = 9;
    EXPECT_TRUE(below.block("xb0", mid, block));
    EXPECT_EQ(block, 0u);
    EXPECT_TRUE(below.block("xb1", a, block));
    EXPECT_EQ(block, 3u);
    EXPECT_FALSE(below.block("xb0", a, block));
    EXPECT_FALSE(below.block("xb9", mid, block));
    ASSERT_EQ(below.instances().size(), 2u);
    EXPECT_EQ(below.instances()[0].path, "xb0");
    EXPECT_EQ(below.instances()[0].blocks, 1u);
    EXPECT_EQ(below.instances()[1].blocks, 2u);
}
