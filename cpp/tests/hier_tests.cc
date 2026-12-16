// Tests of the analysis of the hierarchy on small decks written here: the
// nodes of each context, the budget that stops the analysis, what an
// analysis that stopped still checks, and the note of the expanded totals.
//
// The diagnostics and the counts on the decks of the repository are
// tested through the answers of the queries (see answers.py).
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "check.h"
#include "query/defs.h"
#include "query/hier/analyze.h"
#include "query/hier/rejections.h"
#include "query/load.h"
#include "query/show.h"
#include "query/subckts.h"

namespace {

namespace fs = std::filesystem;
using namespace spice::query;
using std::string;
using std::to_string;

// ------------------------------------------------------------------ decks

// Loads `text` as the deck of the test `name` (in a temporary folder,
// which is removed after the load)
Database load_text(const string& name, const string& text) {
    const fs::path dir = fs::temp_directory_path() / ("spice_hier_tests_" + name);
    fs::remove_all(dir);
    fs::create_directories(dir);
    LoadOptions options;
    options.path = (dir / "main.sp").string();
    std::ofstream(options.path, std::ios::binary) << text;
    Database db;
    LoadError error;
    CHECK(load(options, db, error));
    fs::remove_all(dir);
    return db;
}

// The facts of the load of `db`, to run its analysis again
LoadFacts load_facts(const Database& db) {
    LoadFacts facts;
    for (const Diag& d : db.diags) {
        if (d.level == Level::Error) ++facts.errors;
        if (string(d.code) == "protected_region") ++facts.protected_regions;
    }
    return facts;
}

// What the analysis of `db` with the budget `budget` gives
struct Analysis {
    Hier hier;
    std::vector<Diag> diags;
};

Analysis analyze_again(const Database& db, std::size_t budget) {
    Analysis again;
    analyze(db, load_facts(db), again.hier, again.diags, budget);
    return again;
}

// `text` with `to` in the place of each `from` (of the first one only,
// with `once`)
string replace(string text, const string& from, const string& to, bool once = false) {
    for (std::size_t at = text.find(from); at != string::npos; at = text.find(from, at + to.size())) {
        text.replace(at, from.size(), to);
        if (once) break;
    }
    return text;
}

// Levels of two definitions `a<l>` and `b<l>`. Each nests a definition
// `h` that it calls (so each is a lookup scope), and calls both
// definitions of the next level: the definitions of the level `l` are
// reached in 2^l contexts.
string layered(int levels) {
    string text = "* t\n";
    for (int l = 0; l < levels; ++l) {
        for (const char* x : {"a", "b"}) {
            const string next = to_string(l + 1);
            text += ".subckt " + string(x) + to_string(l) + " p\n.subckt h p\nr1 p 0 1\n.ends\n" +
                    "xh p h\nxa p a" + next + "\nxb p b" + next + "\n.ends\n";
        }
    }
    const string last = to_string(levels);
    text += ".subckt a" + last + " p\nr1 p 0 1\n.ends\n.subckt b" + last +
            " p\nr1 p 0 1\n.ends\nx0 1 a0\n";
    return text;
}

// ---------------------------------------------------------------- answers

// The row of the definition `name` in the answer of `list_subckts`
SubcktRow row(const Database& db, const string& name) {
    Paged<SubcktRow> rows;
    QueryError error;
    CHECK(list_subckts(db, name, SubcktSort::Name, Page(), rows, error));
    for (const SubcktRow& r : rows.items) {
        if (r.name == name) return r;
    }
    CHECK(!"the definition is listed");
    return SubcktRow();
}

DefId def(const Database& db, const string& name) {
    DefLookup found = find_def(db, name);
    CHECK(found.kind == DefLookup::Kind::Found);
    return found.def;
}

// The nodes of `def`, on instance paths or imagined
std::vector<std::uint32_t> nodes_of(const Hier& hier, DefId def) {
    std::vector<std::uint32_t> nodes;
    for (std::uint32_t n = hier.first_node(def); n != kNoNode; n = hier.nodes[n].next) {
        nodes.push_back(n);
    }
    return nodes;
}

bool is_count(Copies copies, std::uint64_t count) {
    return copies.has_count() && copies.count == count;
}

std::uint64_t total_of(const Hier& hier, const string& type) {
    for (const TypeTotal& total : hier.expanded_devices) {
        if (total.type == type) return total.count;
    }
    return 0;
}

std::vector<string> codes(const std::vector<Diag>& diags) {
    std::vector<string> found;
    for (const Diag& d : diags) found.emplace_back(d.code);
    return found;
}

// ------------------------------------------------------------------ tests

void test_one_node_per_context() {
    const Database db = load_text("layered", layered(6));
    // Every path to the level `l` (1 <= l <= 5) has a context of its own
    // here: the 2^(l-1) choices of `a` or `b` above it. One node for each
    // (definition, context): the top level, `a0`, and 2 * (1 + 2 + ... +
    // 16) = 62 nodes of the levels 1 to 5, one copy each. The level 6 and
    // the `h` definitions call no nested name (they are not hot), so each
    // has one node, with the copies of all its callers: 2 + 11 nodes
    // (`b0>h` is not reached). 77 nodes on the instance paths. `b0` (no
    // instances) is checked in a context of its own: `b0`, `b0>h` and 62
    // new nodes of the levels 1 to 5, with 0 copies. 141 in all.
    CHECK(row(db, "a6").has_copies && row(db, "a6").copies == 32);
    CHECK(row(db, "b6").copies == 32);
    CHECK(row(db, "a6").has_x_lines && row(db, "a6").x_lines == 2);
    CHECK(!db.hier.too_large);
    CHECK(db.hier.nodes.size() == 141);
    CHECK(db.hier.reached_nodes == 77);
    CHECK(row(db, "a5>h").copies == 16);
    CHECK(row(db, "b0>h").has_copies && row(db, "b0>h").copies == 0);
    CHECK(analyze_again(db, kDefaultBudget).hier.nodes.size() == 141);
}

void test_too_many_contexts_stop() {
    Database db = load_text("too_large", layered(6));
    Analysis stopped = analyze_again(db, 50);
    CHECK(stopped.hier.too_large);
    for (std::size_t i = 1; i < stopped.hier.defs.size(); ++i) {
        CHECK(stopped.hier.defs[i].copies.kind == Copies::Kind::TooLarge);
    }
    CHECK(!stopped.hier.has_expanded);
    CHECK(stopped.hier.expanded_note.find("too many") != string::npos);
    CHECK(codes(stopped.diags) == std::vector<string>{"hierarchy_too_large"});
    // the queries say so
    db.hier = std::move(stopped.hier);
    Paged<InstanceRef> lines;
    QueryError error;
    CHECK(!instances_of(db, "a6", Page(), lines, error));
    CHECK(error.kind == QueryError::Kind::BadArgument);
    SubcktInfo a5;
    CHECK(subckt_info(db, "a5", Page(), a5, error));
    CHECK(!a5.has_copies && a5.copies_note == "too many lookup contexts");
    for (const ChildCall& call : a5.children) CHECK(!call.analysed);
    CHECK(!a5.has_x_lines);
    Paged<SubcktRow> rows;
    CHECK(list_subckts(db, "", SubcktSort::Name, Page(), rows, error));
    for (const SubcktRow& r : rows.items) CHECK(!r.has_x_lines);
}

void test_stopped_analysis_keeps_a_cycle_on_the_root_path_an_error() {
    // The top level calls `loop` (which calls itself) before the layers
    // that go over the budget: the search reported the cycle on an
    // instance path from the root before it stopped.
    const string text = replace(layered(6), "x0 1 a0\n", "xc 1 loop\nx0 1 a0\n") +
                        ".subckt loop p\nxl p loop\n.ends\n";
    const Database db = load_text("too_large_cycle", text);
    const Analysis stopped = analyze_again(db, 50);
    CHECK(stopped.hier.too_large);
    std::vector<const Diag*> cycles;
    for (const Diag& d : stopped.diags) {
        if (string(d.code) == "subckt_cycle") cycles.push_back(&d);
    }
    CHECK(cycles.size() == 1);
    CHECK(cycles[0]->level == Level::Error);
    CHECK(cycles[0]->message.find("HSPICE rejects") != string::npos);
}

void test_stopped_analysis_checks_context_free_port_counts() {
    // The analysis stops, but these X lines bind the same way in every
    // context: a line of the top level whose callee no definition nests,
    // a line that calls a definition nested in its own definition, and a
    // line of a definition that is not hot. Each has one node too many:
    // an Error, as `m_not_positive` and `duplicate_element` give.
    string text = replace(layered(6), "xh p h\n", "xh p p h\n", true);
    text = replace(text, ".subckt a6 p\nr1 p 0 1\n.ends\n",
                   ".subckt a6 p\nr1 p 0 1\nxc p p cell\n.ends\n");
    text = replace(text, "x0 1 a0\n", "x0 1 a0\nx9 1 2 cell\n") +
           ".subckt cell p\nr1 p 0 1\n.ends\n";
    const Database db = load_text("too_large_ports", text);
    // (level, name of the X line) of the diagnostics, sorted by name
    using Mismatch = std::pair<Level, string>;
    auto mismatches = [](const std::vector<Diag>& diags) {
        std::vector<Mismatch> found;
        for (const Diag& d : diags) {
            if (string(d.code) != "port_count_mismatch") continue;
            const std::size_t start = d.message.find('`') + 1;
            found.push_back({d.level, d.message.substr(start, d.message.find('`', start) - start)});
        }
        std::sort(found.begin(), found.end(),
                  [](const Mismatch& a, const Mismatch& b) { return a.second < b.second; });
        return found;
    };
    const std::vector<Mismatch> want = {
        {Level::Error, "x9"}, {Level::Error, "xc"}, {Level::Error, "xh"}};
    const Analysis full = analyze_again(db, kDefaultBudget);
    CHECK(!full.hier.too_large);
    CHECK(mismatches(full.diags) == want);
    const Analysis stopped = analyze_again(db, 50);
    CHECK(stopped.hier.too_large);
    CHECK(mismatches(stopped.diags) == want);
}

void test_long_contexts_bind_by_the_scopes_of_the_name() {
    // `c0` .. `c{depth-1}` each nest and call `h`, so the context of
    // `c{depth}` holds `depth` lookup scopes. `c{depth}` calls `names`
    // different names that `holder` nests (`holder` is on another
    // instance path, `x9`): each bind reads the one scope of its name
    // (`holder`, which is not in the context), not the whole context.
    const std::size_t depth = 200;
    const std::size_t names = 500;
    const std::size_t short_context = 8; // (kShortContext of the search)
    string text = "* t\n";
    for (std::size_t i = 0; i < depth; ++i) {
        text += ".subckt c" + to_string(i) + " a\n.subckt h a\nrh a 0 1\n.ends\nxh a h\nxn a c" +
                to_string(i + 1) + "\n.ends\n";
    }
    text += ".subckt c" + to_string(depth) + " a\n";
    for (std::size_t j = 0; j < names; ++j) {
        text += "xb" + to_string(j) + " a n" + to_string(j) + "\n";
    }
    text += ".ends\n.subckt holder a\n";
    for (std::size_t j = 0; j < names; ++j) {
        text += ".subckt n" + to_string(j) + " a\nr1 a 0 2\n.ends\n";
    }
    text += ".ends\n";
    for (std::size_t j = 0; j < names; ++j) {
        text += ".subckt n" + to_string(j) + " a\nr1 a 0 1\n.ends\n";
    }
    text += "x0 1 c0\n";

    Database db = load_text("long_contexts", text + "x9 1 holder\n");
    CHECK(!db.hier.too_large);
    // Two lookups for each name (the nearest scope of the context, then
    // `holder`, the one scope of the name), and one for the `h` of each
    // level whose context is long (`h` is in the nearest scope)
    CHECK(db.hier.bind_steps == 2 * names + depth - short_context);
    CHECK(row(db, "n7").copies == 1);
    CHECK(row(db, "holder>n7").has_copies && row(db, "holder>n7").copies == 0);
    // the counts: `h` of each level, the chain, the leaves and `x9`
    CHECK(db.hier.has_expanded && db.hier.expanded_instances == depth + depth + 1 + names + 1);

    // With no instance of `holder`, no instance path reaches it, so the
    // names that it nests are looked up at the top level only: no
    // lookups for them.
    db = load_text("long_contexts_unused", text);
    CHECK(!db.hier.too_large);
    CHECK(db.hier.bind_steps == depth - short_context);
    CHECK(row(db, "n7").copies == 1);
    CHECK(row(db, "holder>n7").has_copies && row(db, "holder>n7").copies == 0);

    // The same deck where `holder` is above `c0` on the instance path:
    // the names bind to its nested definitions, the farthest scope of
    // the context.
    text = replace(text, ".subckt holder a\n", ".subckt holder a\nxc a c0\n");
    text = replace(text, "x0 1 c0\n", "x0 1 holder\n");
    db = load_text("long_contexts_holder", text);
    CHECK(!db.hier.too_large);
    CHECK(db.hier.bind_steps == 2 * names + depth - short_context + 1);
    CHECK(row(db, "n7").has_copies && row(db, "n7").copies == 0);
    CHECK(row(db, "holder>n7").copies == 1);
}

// 50 wrappers `w<i>`, each of which nests and calls `h` (so each is a
// lookup scope) and calls one `dut` with 100 X lines to `leaf`; `middle`
// is put between the definition of `dut` and the wrappers.
string wrappers_of_dut(const string& middle) {
    string text = "* t\n.subckt leaf a\nr1 a 0 1\n.ends\n.subckt dut a\n";
    for (int j = 0; j < 100; ++j) text += "xl" + to_string(j) + " a leaf\n";
    text += ".ends\n" + middle;
    for (int i = 0; i < 50; ++i) {
        const string w = "w" + to_string(i);
        text += ".subckt " + w + " a\n.subckt h a\nrh a 0 1\n.ends\nxh a h\nxd a dut\n.ends\nx" +
                w + " 1 " + w + "\n";
    }
    return text;
}

void test_definitions_that_call_no_nested_name_have_one_node() {
    // `dut` calls no nested name: one node, so 50 * 100 edges are not
    // needed
    const Database db = load_text("cold_dut", wrappers_of_dut(""));
    const Analysis small = analyze_again(db, 1000);
    CHECK(!small.hier.too_large);
    const DefId dut = def(db, "dut");
    CHECK(nodes_of(small.hier, dut).size() == 1);
    CHECK(is_count(small.hier.defs[dut.index].copies, 50));
    CHECK(small.hier.has_expanded && small.hier.expanded_instances == 50 + 50 + 50 + 5000);
    CHECK(total_of(small.hier, "resistor") == 5050);
}

void test_scopes_on_no_instance_path_make_no_definition_hot() {
    // The deck of the test before, with a `lib` that is not used and
    // that nests a `leaf` of its own. No instance path from the root
    // reaches `lib`, so `lib>leaf` binds in no context from the root:
    // `dut` keeps one node on those paths, and the analysis stays inside
    // the budget.
    const string lib = ".subckt lib a\n.subckt leaf a\nr1 a 0 2\n.ends\n.ends\n";
    Database db = load_text("cold_dut_unused_scope", wrappers_of_dut(lib));
    const Analysis small = analyze_again(db, 1000);
    CHECK(!small.hier.too_large);
    CHECK(nodes_of(small.hier, def(db, "dut")).size() == 1);
    CHECK(is_count(small.hier.defs[def(db, "dut").index].copies, 50));
    CHECK(is_count(small.hier.defs[def(db, "leaf").index].copies, 5000));
    CHECK(is_count(small.hier.defs[def(db, "lib>leaf").index].copies, 0));
    CHECK(small.hier.has_expanded && small.hier.expanded_instances == 50 + 50 + 50 + 5000);

    // When `lib` calls `dut`, `dut` is checked in the context of `lib`
    // too, where its X lines bind to `lib>leaf`.
    db = load_text("cold_dut_unused_scope_call",
                   wrappers_of_dut(replace(lib, ".ends\n.ends\n", ".ends\nxd a dut\n.ends\n")));
    CHECK(!db.hier.too_large);
    const std::vector<std::uint32_t> nodes = nodes_of(db.hier, def(db, "dut"));
    CHECK(nodes.size() == 2);
    const HierNode& imagined = db.hier.nodes[nodes[1]];
    const HierEdge& first_line = db.hier.edges[imagined.edges.start];
    CHECK(db.hier.nodes[first_line.target].def == def(db, "lib>leaf"));
    CHECK(is_count(imagined.copies, 0));
    CHECK(is_count(db.hier.defs[def(db, "leaf").index].copies, 5000));
    CHECK(codes(db.diags) == std::vector<string>{"title_line"});
}

void test_unused_definitions_are_checked_in_any_document_order() {
    // `u1`, which is not used, nests `only` and calls `u2`, whose `xq`
    // calls `only`: `u2` is checked inside the imagined instance of `u1`,
    // where `only` is visible, in both orders of the two definitions.
    const string u1 = ".subckt u1 p\n.subckt only p\nro p 0 1\n.ends\nxo p only\nxu p u2\n.ends\n";
    const string u2 = ".subckt u2 p\nxq p only\n.ends\n";
    const string rest = ".subckt used p\nr1 p 0 1\n.ends\nx1 1 used\n";
    std::vector<std::size_t> diag_counts;
    for (const string& body : {u1 + u2, u2 + u1}) {
        const Database db = load_text("unused_order", "* t\n" + body + rest);
        const std::vector<string> found = codes(db.diags);
        CHECK(std::find(found.begin(), found.end(), "unresolved_subckt") == found.end());
        SubcktInfo u2_info;
        QueryError error;
        CHECK(subckt_info(db, "u2", Page(), u2_info, error));
        CHECK(u2_info.children.size() == 1 &&
              u2_info.children[0].binds_to == std::vector<string>{"u1>only"});
        diag_counts.push_back(found.size());
    }
    CHECK(diag_counts[0] == diag_counts[1]);
}

// The note of the expanded totals, for one and for two of each count
void test_rejections_note() {
    Rejections one;
    one.unresolved = one.unresolved_protected = one.unresolved_verilog_a = 1;
    one.ports = one.m = one.dups = one.forms = 1;
    one.connect_ports = one.connect_ground = one.load_errors = one.protected_regions = 1;
    CHECK(one.note() ==
          "lower bound: 1 `X` line calls a subckt with no visible definition on some instance "
          "paths, and HSPICE rejects the deck (diagnostic `unresolved_subckt`); the instances "
          "they would make are not counted; lower bound: 1 `X` line on instance paths calls a "
          "subckt with no visible definition, which a `.prot` region (not parsed) can define "
          "(golden `prot_subckt`: HSPICE runs the deck); the instances they make are not "
          "counted; 1 `X` line on instance paths calls a name with no subckt definition, which "
          "can be a Verilog-A module (`.hdl`) or a model of one (diagnostic "
          "`unresolved_subckt`); it is counted neither as subckt instances nor as devices; "
          "caveat: 1 `X` line on instance paths has a node count that is not the port count of "
          "the subckt it calls, and HSPICE rejects the deck (diagnostic `port_count_mismatch`); "
          "its instances are counted; caveat: 1 element or `X` line on instance paths has `m` "
          "<= 0, and HSPICE rejects the deck (diagnostic `m_not_positive`); they are counted; "
          "caveat: 1 element or `X` line on instance paths has the name of an earlier line of "
          "its definition, and HSPICE rejects the deck (diagnostic `duplicate_element`); it is "
          "counted; caveat: 1 line has a form that HSPICE rejects (diagnostics "
          "`undefined_param`, `override_self`, `statistical_in_element`, `name_then_model`, "
          "`inductor_model_level`); the counts do not change; caveat: 1 `.connect` statement on "
          "instance paths joins two ports of its subckt, and HSPICE rejects the deck "
          "(diagnostic `connect_ports`); the counts do not change; caveat: 1 `.connect` "
          "statement on instance paths replaces ground by another node, and HSPICE rejects the "
          "deck (diagnostic `connect_ground`); the counts do not change; caveat: the load gave "
          "1 error diagnostic; a statement that an error skipped is not counted; caveat: 1 "
          "protected region (`.prot`, diagnostic `protected_region`) not parsed; the elements "
          "and instances inside are not counted");
    Rejections two;
    two.unresolved = two.unresolved_protected = two.unresolved_verilog_a = 2;
    two.ports = two.m = two.dups = two.forms = 2;
    two.connect_ports = two.connect_ground = two.load_errors = two.protected_regions = 2;
    CHECK(two.note() ==
          "lower bound: 2 `X` lines call a subckt with no visible definition on some instance "
          "paths, and HSPICE rejects the deck (diagnostic `unresolved_subckt`); the instances "
          "they would make are not counted; lower bound: 2 `X` lines on instance paths call a "
          "subckt with no visible definition, which a `.prot` region (not parsed) can define "
          "(golden `prot_subckt`: HSPICE runs the deck); the instances they make are not "
          "counted; 2 `X` lines on instance paths call a name with no subckt definition, which "
          "can be a Verilog-A module (`.hdl`) or a model of one (diagnostic "
          "`unresolved_subckt`); they are counted neither as subckt instances nor as devices; "
          "caveat: 2 `X` lines on instance paths have a node count that is not the port count "
          "of the subckt they call, and HSPICE rejects the deck (diagnostic "
          "`port_count_mismatch`); their instances are counted; caveat: 2 element or `X` lines "
          "on instance paths have `m` <= 0, and HSPICE rejects the deck (diagnostic "
          "`m_not_positive`); they are counted; caveat: 2 element or `X` lines on instance "
          "paths have the name of an earlier line of their definition, and HSPICE rejects the "
          "deck (diagnostic `duplicate_element`); they are counted; caveat: 2 lines have a form "
          "that HSPICE rejects (diagnostics `undefined_param`, `override_self`, "
          "`statistical_in_element`, `name_then_model`, `inductor_model_level`); the counts do "
          "not change; caveat: 2 `.connect` statements on instance paths join two ports of "
          "their subckt, and HSPICE rejects the deck (diagnostic `connect_ports`); the counts "
          "do not change; caveat: 2 `.connect` statements on instance paths replace ground by "
          "another node, and HSPICE rejects the deck (diagnostic `connect_ground`); the counts "
          "do not change; caveat: the load gave 2 error diagnostics; a statement that an error "
          "skipped is not counted; caveat: 2 protected regions (`.prot`, diagnostic "
          "`protected_region`) not parsed; the elements and instances inside are not counted");
    CHECK(Rejections().note().empty());
}

} // namespace

int main() {
    test_one_node_per_context();
    test_too_many_contexts_stop();
    test_stopped_analysis_keeps_a_cycle_on_the_root_path_an_error();
    test_stopped_analysis_checks_context_free_port_counts();
    test_long_contexts_bind_by_the_scopes_of_the_name();
    test_definitions_that_call_no_nested_name_have_one_node();
    test_scopes_on_no_instance_path_make_no_definition_hot();
    test_unused_definitions_are_checked_in_any_document_order();
    test_rejections_note();
    return test_result("hier tests");
}
