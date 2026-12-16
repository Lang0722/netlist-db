// Tests of the walk of instance paths on small decks: the levels of a
// path, the elements whose names continue a path, the rule that picks one
// of two elements with one full name, a device that only a later instance
// holds, the lookup context of an instance, and the paths below a scope
// that another tool writes.
//
// The answers on the decks of the repository are tested through
// `element_info` (see answers.py).
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "check.h"
#include "query/defs.h"
#include "query/dspf/fit.h"
#include "query/load.h"
#include "query/netkey.h"
#include "query/paths/below.h"
#include "query/paths/flat.h"
#include "query/paths/caveats.h"
#include "query/paths/elem_names.h"
#include "query/paths/walk.h"
#include "query/show.h"

namespace {

namespace fs = std::filesystem;
using namespace spice::query;
using std::string;

// ------------------------------------------------------------------ decks

Database load_file(const string& path) {
    LoadOptions options;
    options.path = path;
    Database db;
    LoadError error;
    CHECK(load(options, db, error));
    return db;
}

// Loads `text` as the deck of the test `name` (in a temporary folder,
// which is removed after the load)
Database load_text(const string& name, const string& text) {
    const fs::path dir = fs::temp_directory_path() / ("spice_paths_tests_" + name);
    fs::remove_all(dir);
    fs::create_directories(dir);
    const string path = (dir / "main.sp").string();
    std::ofstream(path, std::ios::binary) << text;
    Database db = load_file(path);
    fs::remove_all(dir);
    return db;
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

// The kind of the error of the walk of `path`, and its message in
// `message`
QueryError::Kind walk_error(const Database& db, const string& path, Want want, string& message) {
    Walk walked;
    QueryError error;
    CHECK(!walk(db, path, want, walked, error));
    message = error.message;
    return error.kind;
}

bool contains(const string& text, const string& part) { return text.find(part) != string::npos; }

// ------------------------------------------------------------------ tests

void test_the_levels_of_a_path() {
    const Database db = load_file(repo("golden/cases/nested_def/deck.sp"));
    using Names = std::vector<string>;
    CHECK(holders(db, "").empty());
    CHECK(holders(db, " . ").empty());
    CHECK(holders(db, "X1.xd.XC.rc") ==
          Names({"(top level)", "outer", "outer>deep", "outer>cell"}));
    // the `cell` of the top level, for an X line of the top level
    CHECK(holders(db, "x2.rc") == Names({"(top level)", "cell"}));

    Walk walked;
    QueryError error;
    CHECK(walk(db, "X1.xd.XC.rc", Want::Element, walked, error));
    CHECK(walked.path == "x1.xd.xc.rc");
    CHECK(walked.end == Walk::End::Element);
    const ElemAt rc = walked.element();
    CHECK(db.name(db.def(rc.holder).elements[rc.elem].name) == "rc");
    CHECK(walked.levels.size() == 4);
    CHECK(walked.levels[3].name_length == string("x1.xd.xc").size());
    // `deep` is inside `outer`, which nests the `cell` that it calls
    CHECK(walked.levels[2].scope.context == std::vector<DefId>({walked.levels[1].def()}));

    string message;
    CHECK(walk_error(db, "x1.nosuch", Want::Element, message) == QueryError::Kind::NotFound);
    CHECK(walk_error(db, "x1.", Want::Element, message) == QueryError::Kind::BadArgument);
    CHECK(contains(message, "ends with `.`"));
    CHECK(walk_error(db, "x1.xc.rc.r9", Want::Element, message) == QueryError::Kind::BadArgument);
    CHECK(contains(message, "`x1.xc.rc` is a resistor, not a subckt instance"));
}

void test_the_elements_that_continue_a_path() {
    const Database db = load_text("candidates", "* t\n"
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
            CHECK(db.name(top[c.elem].name).size() == c.length);
            found.push_back(string(db.name(top[c.elem].name)));
        }
        return found;
    };
    using Names = std::vector<string>;
    // in the order of the lines, each name at a `.` or at the end
    CHECK(names("x1.r1") == Names({"x1.r1", "x1"}));
    CHECK(names("X1.R1.r1") == Names({"x1.r1", "x1"}));
    CHECK(names("x1") == Names({"x1"}));
    CHECK(names("x1.r") == Names({"x1"}));
    CHECK(names("x") == Names());
    // the first line of a name, and no line of an `.alter` block
    const std::vector<PathCandidate> r1 = path_candidates(db, kRoot, "r1");
    CHECK(r1.size() == 1 && r1[0].elem == 1);
    CHECK(names("r7") == Names());
}

void test_one_full_name_of_two_elements() {
    const Database db = load_text("longest", "* t\n"
                                             ".subckt cell a\nr2 a 0 1\nr9 a 0 9\n.ends\n"
                                             ".subckt other a\nr5 a 0 5\n.ends\n"
                                             "x1 1 cell\n"
                                             "x1.r2 1 other\n");
    // `x1.r2` names the instance `x1.r2` of the top level and the `r2` of
    // `x1`. As an element, HSPICE splits the path at its last `.`: the
    // device of `x1` (golden `elem_dotted_name_collision`)
    Walk walked;
    QueryError error;
    CHECK(walk(db, "x1.r2", Want::Element, walked, error));
    CHECK(def_name(db, walked.element().holder) == "cell");
    CHECK(walked.end == Walk::End::Element);
    CHECK(walked.caveats.size() == 1 && contains(walked.caveats[0], "names 2 elements"));
    // as a scope, it is the instance
    CHECK(walk(db, "x1.r2", Want::Instance, walked, error));
    CHECK(walked.end == Walk::End::Instance);
    CHECK(def_name(db, walked.binding()) == "other");
    CHECK(holders(db, "x1.r2.r5") == std::vector<string>({"(top level)", "other"}));
    CHECK(holders(db, "x1.r9") == std::vector<string>({"(top level)", "cell"}));

    CHECK(!walk(db, "x1.r3", Want::Element, walked, error));
    CHECK(error.kind == QueryError::Kind::NotFound);
    CHECK(error.suggestions == std::vector<string>({"x1.r2", "x1.r9"}));
}

void test_a_device_of_a_later_instance_is_hidden() {
    // `cellb` (the `xa.xb` of `wrap`, under `x0`) gets the name `x0.xa.xb`
    // first; `cella` (the `xb` of `mid`, under `x0.xa`) is the later
    // instance with that name: its `rc` has no path
    const Database db = load_text("dotted_hidden",
                                  "* t\n"
                                  ".subckt cella a b\nrc a b 2\n.ends\n"
                                  ".subckt cellb a b\nrd a b 3\n.ends\n"
                                  ".subckt mid a b\nxb a b cella\n.ends\n"
                                  ".subckt wrap a b\nxa.xb a b cellb\n.ends\n"
                                  "x0 1 0 wrap\n"
                                  "x0.xa 1 0 mid\n");
    string message;
    CHECK(walk_error(db, "x0.xa.xb.rc", Want::Element, message) == QueryError::Kind::BadArgument);
    CHECK(contains(message, "hier_dotted_collision_hidden"));
    CHECK(contains(message, "(a `cella`)") && contains(message, "(a `cellb`)"));
    CHECK(holders(db, "x0.xa.xb.rd") == std::vector<string>({"(top level)", "wrap", "cellb"}));

    // the shared name is a caveat of the walk
    Walk walked;
    QueryError error;
    CHECK(walk(db, "x0.xa.xb.rd", Want::Element, walked, error));
    CHECK(walked.caveats.size() == 1);
    CHECK(contains(walked.caveats[0], "2 instances have the full name `x0.xa.xb`"));
}

void test_a_deck_of_definitions_alone_has_no_paths() {
    const Database db = load_text("bare", "* t\n.subckt cell a\nr1 a 0 1\n.ends\n");
    string message;
    CHECK(walk_error(db, "", Want::Instance, message) == QueryError::Kind::BadArgument);
    CHECK(contains(message, "a bare netlist"));
}

void test_the_caveats_of_a_path() {
    const Database db = load_text("caveats", "* t\n"
                                             ".subckt cell a b\nr1 a b 1\nr1 a b 2\n.ends\n"
                                             ".subckt mid a b\nx1 a cell m=0\nx2 a b cell\n.ends\n"
                                             "x0 1 0 mid m=-1\n"
                                             "x9 1 mid\n");
    Walk walked;
    QueryError error;
    CHECK(walk(db, "x0.x1.r1", Want::Element, walked, error));
    const std::vector<string> caveats = path_caveats(db, walked);
    CHECK(caveats.size() == 3);
    CHECK(contains(caveats[0], "`x1` has 1 nodes, but subckt `cell` has 2 ports"));
    CHECK(contains(caveats[1], "`x0` has `m=-1`"));
    CHECK(contains(caveats[1], "(1 more line on the path has the same problem)"));
    CHECK(contains(caveats[2], "`r1` names more than one element line in `cell`"));
}

void test_paths_below_resolve_each_prefix_once() {
    const Database db = load_file(repo("query/tests/dspf_hier/pre.sp"));
    const DefId top = find_def(db, "top").def;
    PathsBelow tree(db, BindScope{top, root_context(db, top)}, "/");
    std::uint32_t xi0 = 0;
    std::uint32_t again = 0;
    BelowMiss miss;
    CHECK(tree.instance("XB0/xi0", xi0, miss));
    CHECK(tree.level(xi0).path == "xb0.xi0");
    CHECK(def_name(db, tree.level(xi0).scope.def) == "inv");
    // the scope, `xb0`, `xb0/xi0`
    CHECK(tree.size() == 3);
    CHECK(tree.instance("xb0/XI0", again, miss) && again == xi0);
    CHECK(tree.instance("", again, miss) && again == 0);
    BelowElement element;
    CHECK(tree.element("xb0/xi0/mn1", element, miss) && element.at == xi0);
    CHECK(tree.size() == 3);

    // a device on the path, and a name that is not there
    CHECK(!tree.instance("xb0/xi0/mn1/x", again, miss));
    CHECK(miss.why == BelowMiss::Why::NotInstance && miss.start == 8 && miss.end == 11);
    CHECK(!tree.element("xb1/xq/mn1", element, miss));
    CHECK(miss.why == BelowMiss::Why::NoElement && miss.start == 4 && miss.end == 6);
    CHECK(tree.level(miss.at).path == "xb1");
    // a miss is kept for the longer paths
    BelowMiss longer;
    CHECK(!tree.instance("xb1/xq/a/b", again, longer));
    CHECK(longer.start == 4 && longer.end == 6 && longer.at == miss.at);
    CHECK(!tree.element("xb0/mn9", element, miss));
    CHECK(miss.start == 4 && miss.end == 7);

    // the device letter in front of a path
    std::string_view rest;
    CHECK(without_device_letter("MXB0/XI0/mn1", "/", rest) && rest == "XB0/XI0/mn1");
    CHECK(!without_device_letter("XB0/XI0/MN1", "/", rest));
    CHECK(!without_device_letter("mn1", "/", rest));
}

// A path is cut at each `.`, the deepest first, then at the root.
void test_cuts_are_deepest_first() {
    const std::vector<ScopeCut> cuts = scope_cuts("x1.x2.m3");
    CHECK(cuts.size() == 3);
    CHECK(cuts[0].at == "x1.x2" && cuts[0].rest_at == 6);
    CHECK(cuts[1].at == "x1" && cuts[1].rest_at == 3);
    CHECK(cuts[2].at.empty() && cuts[2].rest_at == 0);
}

void test_blocks_below_keep_the_first() {
    const Database db = load_file(repo("query/tests/dspf_hier/pre.sp"));
    const DefId top = find_def(db, "top").def;
    PathsBelow tree(db, BindScope{top, root_context(db, top)}, "/");
    std::uint32_t xb0 = 0;
    std::uint32_t xb1 = 0;
    BelowMiss miss;
    CHECK(tree.instance("xb0", xb0, miss) && tree.instance("xb1", xb1, miss));
    const std::uint32_t mid = asked_key(db, "mid");
    const std::uint32_t a = asked_key(db, "a");

    dspf::BlocksBelow below;
    below.add(xb0, mid, 0);
    below.add(xb0, mid, 1);
    below.add(xb1, mid, 2);
    below.add(xb1, a, 3);
    below.finish(tree);
    CHECK(below.size() == 3);
    std::uint32_t block = 9;
    CHECK(below.block("xb0", mid, block) && block == 0);
    CHECK(below.block("xb1", a, block) && block == 3);
    CHECK(!below.block("xb0", a, block) && !below.block("xb9", mid, block));
    CHECK(below.instances().size() == 2);
    CHECK(below.instances()[0].path == "xb0" && below.instances()[0].blocks == 1);
    CHECK(below.instances()[1].blocks == 2);
}

} // namespace

int main() {
    test_the_levels_of_a_path();
    test_the_elements_that_continue_a_path();
    test_one_full_name_of_two_elements();
    test_a_device_of_a_later_instance_is_hidden();
    test_a_deck_of_definitions_alone_has_no_paths();
    test_the_caveats_of_a_path();
    test_paths_below_resolve_each_prefix_once();
    test_cuts_are_deepest_first();
    test_blocks_below_keep_the_first();
    return test_result("paths tests");
}
