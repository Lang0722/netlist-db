// The load, the summary and the diagnostics.
#include <gtest/gtest.h>

#include <algorithm>
#include <functional>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "query_kit.h"
#include "spice/text.h"

using namespace query_kit;
using std::string;

namespace {

// The load of `path` with the options `options` gets
Net load_with(const string& path, const std::function<void(LoadOptions&)>& edit) {
    LoadOptions options = options_for(path);
    edit(options);
    return load(options);
}

// The error of the load of `options`; a test failure when it loads
LoadError load_error(const LoadOptions& options) {
    LoadError error;
    const Net net = try_load(options, error);
    EXPECT_FALSE(net.loaded()) << options.path << " loaded";
    return error;
}

LoadOptions with_top(const string& path, const string& top) {
    LoadOptions options = options_for(path);
    options.has_top = true;
    options.top = top;
    return options;
}

std::optional<double> param_value(const Net& net, const string& name) {
    return value_of(net.resolve_param("", name).get());
}

// (code, file name, line) of each diagnostic
std::vector<std::tuple<string, string, std::uint32_t>> code_file_line(
    const std::vector<DiagnosticRow>& diags) {
    std::vector<std::tuple<string, string, std::uint32_t>> out;
    for (const DiagnosticRow& d : diags) {
        out.emplace_back(d.code, d.has_loc ? file_name(d.loc.file) : "",
                         d.has_loc ? d.loc.line : 0);
    }
    return out;
}

// The JSON of the answers of each query that reads the instances of `net`
std::vector<string> instance_answers(const Net& net) {
    return {
        to_json(net.trace_net("", "vdd", TraceDir::Down, 3).get()),
        to_json(net.net_info("x7", "a", NetView::Logical).get()),
        to_json(net.element_info("x8.r1").get()),
        to_json(net.resolve_param("x9", "q").get()),
        to_json(net.resolve_element("x10.r1").get()),
        to_json(net.resolve_model("x11.d1", {}).get()),
        to_json(net.subckt_info("c12").get()),
        to_json(net.instances_of("c13", all_page()).get()),
        to_json(net.list_subckts("", SubcktSort::Copies, all_page()).get()),
        to_json(net.diagnostics(std::nullopt, all_page()).get()),
        to_json(net.summary()),
    };
}

} // namespace

TEST(QueryLoad, CountsOfTopSp) {
    Net net = load(repo("tests/decks/top.sp"));
    const Summary s = net.summary();
    // DEMO and UNITS; the included files define no subcircuit
    EXPECT_EQ(s.definitions, 2u);
    EXPECT_EQ(s.root, "top-level");
    // X0.AAA, and X0.BBB from inc1.sp
    EXPECT_EQ(s.top_level_instances, 2u);
    const std::vector<DiagnosticRow> diags = diags_of_level(net, DiagLevel::Error);
    const std::vector<DiagnosticRow> io = of_code(diags, "file_unreadable");
    ASSERT_EQ(io.size(), 1u) << shown(diags);
    EXPECT_TRUE(contains(io[0].message, "inc0.sp")) << io[0].message;
    ASSERT_TRUE(io[0].has_loc);
    EXPECT_TRUE(ends_with(io[0].loc.file, "top.sp")) << io[0].loc.file;
    EXPECT_EQ(io[0].loc.line, 5u);
    // inc2.sp -> lib.sp (section pre_layout) -> cycle_ref0.sp ->
    // cycle_ref1.sp -> cycle_ref0.sp
    const std::vector<DiagnosticRow> cycle = of_code(diags, "include_cycle");
    ASSERT_EQ(cycle.size(), 1u) << shown(diags);
    EXPECT_TRUE(contains(cycle[0].message, "cycle_ref0.sp") &&
                contains(cycle[0].message, "cycle_ref1.sp"))
        << cycle[0].message;
    ASSERT_TRUE(cycle[0].has_loc);
    EXPECT_TRUE(ends_with(cycle[0].loc.file, "cycle_ref1.sp")) << cycle[0].loc.file;
    EXPECT_EQ(cycle[0].loc.line, 2u);
    // `.lib 'lib.sp' tt`: lib.sp has no section tt
    const std::vector<DiagnosticRow> missing = of_code(diags, "lib_section_missing");
    ASSERT_EQ(missing.size(), 1u) << shown(diags);
    EXPECT_TRUE(contains(missing[0].message, "tt")) << missing[0].message;
    EXPECT_EQ(s.diagnostics_count, all_diags(net).size());
}

TEST(QueryLoad, DiagnosticHasFileAndLine) {
    TempFolder folder;
    Net net = load(write_deck(folder, "file_and_line",
                              {{"main.sp", "* title\nR1 a b 1k\n.inc 'sub.sp'\nR3 c d 3k\n"},
                               {"sub.sp", "R2 a b 2k\nM1 d g s b x y z w nch W=1u\n"}}));
    const std::vector<DiagnosticRow> diags = diags_of_level(net, DiagLevel::Error);
    ASSERT_EQ(diags.size(), 1u) << shown(diags);
    const DiagnosticRow& d = diags[0];
    ASSERT_TRUE(d.has_loc);
    EXPECT_TRUE(ends_with(d.loc.file, "sub.sp")) << d.loc.file;
    EXPECT_EQ(d.loc.line, 2u);
    // plain English, no parser internals
    EXPECT_FALSE(contains(d.message, "Nom") || contains(d.message, "MapRes"));
    EXPECT_TRUE(contains(d.message, "M1 d g s b")) << d.message;
}

TEST(QueryLoad, EveryErrorMessageIsPlainEnglish) {
    TempFolder folder;
    Net net = load_text(folder, "plain_english",
                        "* title\n.param f(x=\nR1 a b\n.foo 1 2\n.ends\nR2 a b {x}\n.subckt open "
                        "a\n");
    const std::vector<DiagnosticRow> diags = diags_of_level(net, DiagLevel::Error);
    EXPECT_GE(diags.size(), 5u) << shown(diags);
    for (const DiagnosticRow& d : diags) {
        EXPECT_TRUE(d.has_loc) << shown(d);
        for (const char* bad : {"Nom(", "MapRes", "Verify", "Span {", "ErrorKind"}) {
            EXPECT_FALSE(contains(d.message, bad)) << shown(d);
        }
    }
    // HSPICE P-2019.06 ignores an unknown command with a warning (deck
    // `step_param`)
    const std::vector<DiagnosticRow> all = all_diags(net);
    const std::vector<DiagnosticRow> unknown = of_code(all, "unknown_command");
    ASSERT_EQ(unknown.size(), 1u) << shown(all);
    EXPECT_EQ(unknown[0].level, "warning");
    EXPECT_TRUE(contains(unknown[0].message, ".foo")) << unknown[0].message;
}

TEST(QueryLoad, DuplicateSubcktDiagnosed) {
    TempFolder folder;
    Net net = load_text(folder, "dup",
                        "* dup\n"
                        ".subckt inv a b\nr1 a b 1\n.ends\n"
                        ".SUBCKT INV a b\nr1 a b 2\n.ends\n"
                        ".subckt cell a b\nrc a b 1\n.ends\n"
                        ".subckt outer a b\n.subckt cell a b\nrc a b 2\n.ends\nxc a b cell\n.ends\n"
                        "x1 1 0 inv\n");
    // `inv` (the later definition replaces the first), `cell`, `outer` and
    // `outer>cell`
    EXPECT_EQ(net.summary().definitions, 4u);
    const std::vector<DiagnosticRow> diags = all_diags(net);
    const std::vector<DiagnosticRow> dups = of_code(diags, "duplicate_subckt");
    // the nested `cell` is not a duplicate of the top-level `cell`
    ASSERT_EQ(dups.size(), 1u) << shown(diags);
    const DiagnosticRow& d = dups[0];
    EXPECT_EQ(d.level, "error");
    EXPECT_TRUE(contains(d.message, "HSPICE rejects this deck")) << d.message;
    EXPECT_TRUE(contains(d.message, "the first is at line 2.")) << d.message;
    EXPECT_TRUE(d.has_loc);
    EXPECT_EQ(d.loc.line, 5u);
}

TEST(QueryLoad, DuplicateSubcktSaysWhereTheFirstIs) {
    // of three definitions in three files, for the second and the third one
    TempFolder folder;
    const string def = "* c\n.subckt s a b\nr1 a b 1\n.ends\n";
    Net net = load(write_deck(folder, "dup_files",
                              {{"main.sp", "* t\n.include 'a.inc'\n.include 'b.inc'\n"
                                           ".include 'c.inc'\nx1 1 0 s\n"},
                               {"a.inc", def},
                               {"b.inc", "\n" + def},
                               {"c.inc", def}}));
    const std::vector<DiagnosticRow> dups = of_code(all_diags(net), "duplicate_subckt");
    ASSERT_EQ(dups.size(), 2u) << shown(dups);
    EXPECT_EQ(dups[0].loc.line, 3u);
    EXPECT_EQ(dups[1].loc.line, 2u);
    for (const DiagnosticRow& d : dups) {
        EXPECT_TRUE(contains(d.message, "the first is at line 2 of ")) << d.message;
        EXPECT_TRUE(contains(d.message, "a.inc. ")) << d.message;
    }
}

TEST(QueryLoad, DupSubcktDiagnosed) {
    Net net = load(deck_path("dup_subckt"));
    const std::vector<DiagnosticRow> diags = diags_of_level(net, DiagLevel::Error);
    const std::vector<DiagnosticRow> dups = of_code(diags, "duplicate_subckt");
    ASSERT_EQ(dups.size(), 1u) << shown(diags);
    EXPECT_TRUE(dups[0].has_loc);
    EXPECT_EQ(dups[0].loc.line, 5u);
}

TEST(QueryLoad, NestedSameNameTwiceIsDuplicate) {
    // two nested `cell` in the same parent: the same scope
    TempFolder folder;
    Net net = load_text(folder, "dup_nested",
                        "* t\n.subckt outer a b\n.subckt cell a b\n.ends\n.subckt cell a b\n"
                        ".ends\n.ends\n");
    const std::vector<DiagnosticRow> diags = all_diags(net);
    EXPECT_EQ(of_code(diags, "duplicate_subckt").size(), 1u) << shown(diags);
}

TEST(QueryLoad, ParhierOptionRead) {
    auto parhier = [](const string& name) {
        return load(deck_path(name)).summary().parhier;
    };
    EXPECT_EQ(parhier("parhier_local"), "local");
    EXPECT_EQ(parhier("parhier_global"), "global");
    EXPECT_EQ(parhier("parhier_default"), "global");
    // line 1 `.option parhier=local` is the title line (deck `title_dot`)
    EXPECT_EQ(parhier("title_dot"), "global");
    TempFolder folder;
    EXPECT_EQ(load_text(folder, "parhier_case", "* t\n.OPTIONS PARHIER='LOCAL' post\nR1 a b 1\n")
                  .summary()
                  .parhier,
              "local");
}

TEST(QueryLoad, ParhierInAlterBlockIsNotTheFirstRun) {
    TempFolder folder;
    EXPECT_EQ(load_text(folder, "parhier_alter", "* t\nR1 a b 1\n.alter\n.option parhier=local\n")
                  .summary()
                  .parhier,
              "global");
}

TEST(QueryLoad, PagingLimits) {
    // 75 resistor lines with no value: an error each
    string text = "* paging\n";
    for (int n = 0; n < 75; ++n)
        text += "r" + std::to_string(n) + " a b\n";
    TempFolder folder;
    Net net = load_text(folder, "paging", text);
    const Paged<DiagnosticRow> first = net.diagnostics(DiagLevel::Error, Page()).get();
    EXPECT_EQ(first.total, 75u);
    EXPECT_EQ(first.items.size(), 50u);
    EXPECT_EQ(opt(first.has_next, first.next_cursor), "50");
    const Paged<DiagnosticRow> second =
        net.diagnostics(DiagLevel::Error, page_after(50, first.next_cursor)).get();
    EXPECT_EQ(second.total, 75u);
    ASSERT_EQ(second.items.size(), 25u);
    EXPECT_FALSE(second.has_next);
    EXPECT_TRUE(contains(second.items[0].message, "`r50 a b`")) << second.items[0].message;
    // a page holds as many items as it is asked for
    const Paged<DiagnosticRow> whole = net.diagnostics(DiagLevel::Error, page_of_size(10000)).get();
    EXPECT_EQ(whole.items.size(), 75u);
    EXPECT_FALSE(whole.has_next);
    // a cursor that is not a decimal offset is an error, not a guess
    const Reply<Paged<DiagnosticRow>> bad = net.diagnostics(std::nullopt, page_after(50, "abc"));
    EXPECT_TRUE(bad.failed_with(QueryError::Kind::BadArgument)) << bad.error.message;
}

// One row for each name of a command that no query reads
TEST(QueryLoad, AnalysisCommandsCountedOncePerName) {
    TempFolder folder;
    Net net = load_text(folder, "analysis",
                        "* t\nR1 a 0 1\n.op\n.four 1k v(a)\n.four 2k v(a)\n"
                        ".four 3k v(a)\n.tran 1n 10n\n.print v(a)\n.meas m max v(a)\n"
                        ".save v(a)\n");
    const std::vector<DiagnosticRow> diags = diags_of_level(net, DiagLevel::Info);
    const std::vector<DiagnosticRow> cmds = of_code(diags, "analysis_commands");
    EXPECT_EQ(cmds.size(), 2u) << shown(diags);
    const auto four = std::find_if(cmds.begin(), cmds.end(), [](const DiagnosticRow& d) {
        return contains(d.message, ".four");
    });
    ASSERT_NE(four, cmds.end());
    EXPECT_TRUE(starts_with(four->message, "3 ")) << four->message;
    EXPECT_TRUE(four->has_loc);
    EXPECT_EQ(four->loc.line, 4u);
    EXPECT_TRUE(diags_of_level(net, DiagLevel::Error).empty());
}

// What is in a plain `.prot` region counts, as in HSPICE (decks `prot_param`, `prot_subckt`,
// `prot_kinds`, `prot_lib` of tests/hspice)
TEST(QueryLoad, APlainProtectedRegionIsRead) {
    Net net = load(deck_path("prot_lib"));
    EXPECT_TRUE(diags_of_level(net, DiagLevel::Warning).empty()) << shown(all_diags(net));
    EXPECT_TRUE(diags_of_level(net, DiagLevel::Error).empty()) << shown(all_diags(net));
    EXPECT_EQ(net.resolve_element("r2").get().params[0].value, 5000);
    EXPECT_TRUE(net.resolve_model("m1", {}, all_page()).get().has_card);
    net = load(deck_path("prot_subckt"));
    EXPECT_EQ(net.resolve_element("x1.r1").get().params[0].value, 1000);
}

TEST(QueryLoad, AnEncryptedBlockIsAWarning) {
    TempFolder folder;
    Net net = load_text(folder, "prot",
                        "* t\nR1 a 0 1\n.prot freelib\nsecret text\n.unprot\nR2 a 0 2\n");
    const std::vector<DiagnosticRow> diags = diags_of_level(net, DiagLevel::Warning);
    ASSERT_EQ(diags.size(), 1u) << shown(diags);
    EXPECT_EQ(diags[0].code, "encrypted_block");
    EXPECT_EQ(diags[0].loc.line, 3u);
    EXPECT_TRUE(contains(diags[0].message, "missing")) << diags[0].message;
}

// A kit can come as files that are encrypted as a whole. No line of them is read, so what the deck
// misses can be there.
TEST(QueryLoad, AnEncryptedFileIsAWarning) {
    TempFolder folder;
    string bytes;
    for (unsigned k = 0; k < 5000; ++k) bytes.push_back(static_cast<char>(k * 167 + k / 256));
    folder.write("deck/kit.inc", bytes);
    for (const string line : {".include 'kit.inc'", ".lib 'kit.inc' tt"}) {
        SCOPED_TRACE(line);
        Net net = load_text(folder, "deck",
                            "* t\n" + line + "\nv1 1 0 1\nx1 1 0 0 0 nch_mac w=1u l=30n\n.end\n");
        EXPECT_EQ(net.summary().errors, 0u) << shown(all_diags(net));
        const std::vector<DiagnosticRow> found = with_code(net, "encrypted_block");
        ASSERT_EQ(found.size(), 1u) << shown(all_diags(net));
        EXPECT_TRUE(contains(found[0].loc.file, "kit.inc"));
        EXPECT_EQ(found[0].loc.line, 1u);
        EXPECT_EQ(with_code(net, "unresolved_subckt").size(), 1u);
    }
}

TEST(QueryLoad, LibOverrideUnusedWarned) {
    auto with_override = [](const string& from, const string& to = "ff",
                            const string& file = "models.lib") {
        return load_with(deck_path("lib_corner"), [&](LoadOptions& options) {
            options.lib_overrides.push_back({file, from, to});
        });
    };
    Net net = with_override("tt");
    std::vector<DiagnosticRow> diags = all_diags(net);
    EXPECT_TRUE(of_code(diags, "lib_override_unused").empty()) << shown(diags);
    // the section of any library
    net = with_override("TT", "ff", "");
    EXPECT_TRUE(with_code(net, "lib_override_unused").empty()) << shown(all_diags(net));
    net = with_override("ss", "ff", "");
    ASSERT_EQ(with_code(net, "lib_override_unused").size(), 1u);
    EXPECT_EQ(with_code(net, "lib_override_unused")[0].message,
              "the override of section `ss` (to `ff`) matched no `.lib` call: it changed nothing");
    net = with_override("ss");
    diags = diags_of_level(net, DiagLevel::Warning);
    const std::vector<DiagnosticRow> unused = of_code(diags, "lib_override_unused");
    ASSERT_EQ(unused.size(), 1u) << shown(diags);
    EXPECT_TRUE(contains(unused[0].message, "ss")) << unused[0].message;
    // no section to load: the call keeps its own
    net = with_override("tt", "");
    EXPECT_EQ(with_code(net, "lib_override_unused").size(), 1u) << shown(all_diags(net));
    EXPECT_TRUE(diags_of_level(net, DiagLevel::Error).empty()) << shown(all_diags(net));
}

TEST(QueryLoad, TitleLineInfo) {
    const string deck = deck_path("title_line");
    Net net = load(deck);
    const std::vector<DiagnosticRow> diags = diags_of_level(net, DiagLevel::Info);
    const std::vector<DiagnosticRow> title = of_code(diags, "title_line");
    ASSERT_EQ(title.size(), 1u) << shown(diags);
    EXPECT_TRUE(title[0].has_loc);
    EXPECT_EQ(title[0].loc.line, 1u);
    EXPECT_TRUE(contains(title[0].message, "not parsed")) << title[0].message;
    // title_line = no: line 1 is parsed, no title diagnostic
    net = load_with(deck, [](LoadOptions& options) { options.title_line = spice::TitleLine::No; });
    EXPECT_TRUE(with_code(net, "title_line").empty());
}

TEST(QueryLoad, AlterBlocksRenumberedAcrossFiles) {
    TempFolder folder;
    Net net = load(write_deck(folder, "alter_files",
                              {{"main.sp", "* t\n.param a=1\n.inc 'b.sp'\n.alter\n.param a=3\n"},
                               {"b.sp", ".param b=1\n.alter\n.param b=2\n"}}));
    EXPECT_EQ(net.summary().alter_runs, 2u);
    const std::vector<DiagnosticRow> diags = diags_of_level(net, DiagLevel::Info);
    const std::vector<DiagnosticRow> alters = of_code(diags, "alter_block");
    ASSERT_EQ(alters.size(), 2u) << shown(diags);
    EXPECT_TRUE(contains(alters[0].message, "#1")) << alters[0].message;
    EXPECT_TRUE(alters[0].has_loc && ends_with(alters[0].loc.file, "b.sp"));
    EXPECT_TRUE(contains(alters[1].message, "#2")) << alters[1].message;
    EXPECT_TRUE(alters[1].has_loc && ends_with(alters[1].loc.file, "main.sp"));
    EXPECT_EQ(alters[1].loc.line, 4u);
}

TEST(QueryLoad, AlterRuns) {
    EXPECT_EQ(load(deck_path("alter")).summary().alter_runs, 2u);
}

TEST(QueryLoad, Roots) {
    EXPECT_EQ(load(repo("tests/decks/asap7_extracted.sp")).summary().root, "none");
    EXPECT_EQ(load_top(repo("tests/decks/top.sp"), "demo").summary().root, "subckt:DEMO");
    // a nested definition by its qualified name
    EXPECT_EQ(load_top(deck_path("nested_def"), "OUTER>cell").summary().root,
              "subckt:outer>cell");
}

TEST(QueryLoad, LoadErrors) {
    EXPECT_EQ(load_error(with_top(repo("tests/decks/top.sp"), "nosuch")).kind,
              LoadError::Kind::NoTopLevel);
    const LoadError io = load_error(options_for(repo("tests/no_such_file.sp")));
    EXPECT_EQ(io.kind, LoadError::Kind::Io);
    EXPECT_TRUE(contains(io.message, "no_such_file.sp")) << io.message;
    // `cell` is defined twice (top level and in `outer`): ambiguous
    const string nested = deck_path("nested_def");
    EXPECT_EQ(load_top(nested, "deep").summary().root, "subckt:outer>deep")
        << "a unique nested name is found";
    EXPECT_EQ(load_top(nested, "cell").summary().root, "subckt:cell")
        << "the top-level definition wins over a nested one";
}

TEST(QueryLoad, SummaryAndDiagnosticsJson) {
    Net net = load(repo("tests/decks/top.sp"));
    const Json s = json(net.summary());
    EXPECT_EQ(string_of(s["root"]), "top-level");
    EXPECT_EQ(string_of(s["parhier"]), "global");
    const Json d = json(net.diagnostics(std::nullopt).get());
    EXPECT_GT(d["total"].natural().value_or(0), 0u);
    EXPECT_TRUE(d["items"][0]["level"].string());
}

TEST(QueryLoad, InternerSingleCopy) {
    // answers show the name as the definition writes it: here the later
    // definition, which replaces the first
    TempFolder folder;
    const string main =
        write_deck(folder, "spelling",
                   {{"main.sp", "* t\nX1 1 0 INV\n.subckt Inv a b\nr1 a b 1\n.ends\n.SUBCKT inv "
                                "a b\nr1 a b 2\n.ends\n"}});
    Net net = load_top(main, "inv");
    EXPECT_EQ(net.summary().root, "subckt:inv");
    const std::vector<DiagnosticRow> diags = diags_of_level(net, DiagLevel::Error);
    const std::vector<DiagnosticRow> dup = of_code(diags, "duplicate_subckt");
    ASSERT_EQ(dup.size(), 1u) << shown(diags);
    EXPECT_TRUE(contains(dup[0].message, "`inv`")) << dup[0].message;
}

TEST(QueryLoad, AlterInIncludedSubckt) {
    TempFolder folder;
    Net net = load(write_deck(
        folder, "alter_in_sub",
        {{"main.sp", "* t\n.subckt holder a b\n.inc 'alt.sp'\nr9 a b 9\n.ends\nx1 1 0 holder\n"},
         {"alt.sp", "r1 a b 1\n.alter\nr2 a b 2\n"}}));
    EXPECT_EQ(net.summary().alter_runs, 0u);
    const std::vector<DiagnosticRow> diags = all_diags(net);
    EXPECT_TRUE(of_code(diags, "alter_block").empty()) << shown(diags);
    const std::vector<DiagnosticRow> errs = of_code(diags, "alter_in_subckt");
    ASSERT_EQ(errs.size(), 1u) << shown(diags);
    EXPECT_EQ(errs[0].level, "error");
    ASSERT_TRUE(errs[0].has_loc);
    EXPECT_TRUE(ends_with(errs[0].loc.file, "alt.sp")) << errs[0].loc.file;
    EXPECT_EQ(errs[0].loc.line, 2u);
    EXPECT_TRUE(contains(errs[0].message, "the lines after it in the file are not read"))
        << errs[0].message;
}

TEST(QueryLoad, IncludeCycleGuard) {
    // a -> b -> c -> a, and the top file includes `a` and `c`. The parser
    // reads each file once, so it gave a cycle error at an include line
    // that depended on the order in which the files were read (and so did
    // the elements). Now the netlist reads each include in place, in
    // document order: every load gives the same diagnostics and elements.
    // One code, with the include line.
    TempFolder folder;
    const string main = write_deck(folder, "include_cycle",
                                   {{"main.sp", "* t\n.inc 'a.sp'\n.inc 'c.sp'\n"},
                                    {"a.sp", ".inc 'b.sp'\nra 1 0 1\n"},
                                    {"b.sp", ".inc 'c.sp'\nrb 1 0 1\n"},
                                    {"c.sp", ".inc 'a.sp'\nrc 1 0 1\n"}});
    const string dir = main.substr(0, main.rfind('/'));
    auto run = [&] {
        Net net = load(main);
        std::vector<string> diags;
        for (const DiagnosticRow& d : all_diags(net)) {
            const string at = d.has_loc ? d.loc.file + ":" + std::to_string(d.loc.line) : "";
            diags.push_back(replaced(d.level + " " + d.code + " " + at + " " + d.message, dir, ""));
        }
        const Summary s = net.summary();
        return std::make_tuple(diags, s.top_level_instances, s.diagnostics_count);
    };
    const auto first = run();
    for (int i = 0; i < 19; ++i)
        EXPECT_EQ(run(), first);
    const std::vector<string>& diags = std::get<0>(first);
    std::vector<string> cycles;
    for (const string& d : diags) {
        if (contains(d, "_cycle")) cycles.push_back(d);
    }
    // main -> a -> b -> c: the include of `a` in c.sp closes the cycle.
    // Then main includes `c` again (HSPICE reads a file at each include of
    // it): c -> a -> b, and the include of `c` in b.sp closes a cycle
    ASSERT_EQ(cycles.size(), 2u) << joined(diags, "\n");
    // in reading order: b.sp before c.sp
    EXPECT_TRUE(starts_with(cycles[0], "error include_cycle /b.sp:1 Circular definition: /c.sp -> "
                                       "/a.sp -> /b.sp -> /c.sp"))
        << cycles[0];
    EXPECT_TRUE(starts_with(cycles[1], "error include_cycle /c.sp:1 Circular definition: /a.sp -> "
                                       "/b.sp -> /c.sp -> /a.sp"))
        << cycles[1];
    // so the lines of each file are read twice
    const auto twice =
        std::count_if(diags.begin(), diags.end(),
                      [](const string& d) { return contains(d, "is included twice"); });
    EXPECT_EQ(twice, 3) << joined(diags, "\n");
    for (const string& d : diags)
        EXPECT_FALSE(contains(d, "circular_include")) << d;
}

TEST(QueryLoad, DiagnosticsDocumentOrder) {
    TempFolder folder;
    Net net = load(write_deck(folder, "doc_order",
                              {{"main.sp", "* t\n"
                                           ".option parhier=bad1\n"
                                           ".subckt s a\n"
                                           "R2 a b\n"
                                           ".ends\n"
                                           ".save v(a)\n"
                                           ".option parhier=bad2\n"
                                           "R3 a b\n"
                                           ".inc 'twice.sp'\n"
                                           ".inc 'twice.sp'\n"
                                           ".save v(b)\n"
                                           ".temp 25 75\n"
                                           ".op\n"
                                           ".op\n"},
                               {"twice.sp", ".option parhier=bad3\nR5 a b\nR6 a b 1\n"}}));
    const std::vector<std::tuple<string, string, std::uint32_t>> want = {
        {"title_line", "main.sp", 1},        {"bad_option_value", "main.sp", 2},
        {"no_value", "main.sp", 4},          {"analysis_commands", "main.sp", 6},
        {"bad_option_value", "main.sp", 7},  {"no_value", "main.sp", 8},
        {"bad_option_value", "twice.sp", 1}, {"no_value", "twice.sp", 2},
        {"file_included_twice", "twice.sp", 3}, {"analysis_values", "main.sp", 14},
    };
    EXPECT_EQ(code_file_line(all_diags(net)), want);
    const std::vector<DiagnosticRow> save =
        of_code(diags_of_level(net, DiagLevel::Info), "analysis_commands");
    ASSERT_FALSE(save.empty());
    EXPECT_TRUE(starts_with(save[0].message, "2 `.save` lines")) << save[0].message;
}

TEST(QueryLoad, SummaryFirstRun) {
    TempFolder folder;
    const Summary s = load_text(folder, "first_run",
                                "* t\n.subckt a x\n.ends\nR1 1 0 1\n.alter\n.subckt b x\n.ends\n"
                                ".subckt c x\n.ends\n")
                          .summary();
    EXPECT_EQ(s.definitions, 1u);
    EXPECT_EQ(s.alter_definitions, 2u);
    EXPECT_EQ(s.alter_runs, 1u);
    EXPECT_EQ(json(s)["alter_definitions"].natural(), 2u);
}

TEST(QueryLoad, LoadErrorJson) {
    const Json v = json(load_error(options_for(repo("tests/no_such_file.sp"))));
    EXPECT_EQ(string_of(v["error"]["kind"]), "io");
    EXPECT_TRUE(contains(string_of(v["error"]["message"]), "no_such_file.sp"))
        << string_of(v["error"]["message"]);
}

TEST(QueryLoad, FindTopRule) {
    TempFolder folder;
    int deck = 0;
    // the root of the load of `text` rooted at `name`, or the load error
    auto top = [&](const string& name, const string& text) {
        const string main =
            write_deck(folder, "find_top_" + std::to_string(++deck), {{"main.sp", text}});
        LoadError error;
        const Net net = try_load(with_top(main, name), error);
        return net.loaded() ? net.summary().root : "load error: " + error.message;
    };
    // two top-level `inv` (the second is a duplicate), each nests `cell`:
    // only the first `inv`'s `cell` is active
    const string dup = "* t\n.subckt inv a\n.subckt cell a\n.ends\n.ends\n.subckt inv a\n"
                       ".subckt cell a\n.ends\n.ends\n";
    EXPECT_EQ(top("cell", dup), "subckt:inv>cell");
    // two active nested `cell`: ambiguous, each qualified name once
    const string two = "* t\n.subckt p1 a\n.subckt cell a\n.ends\n.ends\n.subckt p2 a\n"
                       ".subckt cell a\n.ends\n.ends\n";
    const LoadError ambiguous =
        load_error(with_top(write_deck(folder, "find_top_two", {{"main.sp", two}}), "cell"));
    EXPECT_EQ(ambiguous.kind, LoadError::Kind::NoTopLevel);
    EXPECT_TRUE(contains(ambiguous.message, "p1>cell, p2>cell")) << ambiguous.message;
    // the top-level definition wins over nested ones
    EXPECT_EQ(top("CELL", two + ".subckt cell a\n.ends\n"), "subckt:cell");
    // a definition in an `.alter` block, and those nested in it, are not
    // first-run definitions
    const string alter_main = write_deck(
        folder, "find_top_alter",
        {{"main.sp", "* t\nR1 1 0 1\n.alter\n.subckt late a\n.subckt inner a\n.ends\n.ends\n"}});
    EXPECT_EQ(load_error(with_top(alter_main, "inner")).kind, LoadError::Kind::NoTopLevel);
    EXPECT_EQ(load_error(with_top(alter_main, "late")).kind, LoadError::Kind::NoTopLevel);
}

// A `.param` item with no value is the Warning `param_no_value` at its
// line, and no Error: the other items of its statement are defined, and the
// name is not. HSPICE stops at it (docs/HSPICE.md, "HSPICE stops, and
// netlist-db reads a value").
TEST(QueryLoad, ParamWithoutValueIsAWarning) {
    TempFolder folder;
    Net net = load_text(folder, "param_no_value",
                        "* t\n.param c=1 d e=2\n.param f= g=3\nr1 1 0 c\n.end\n");
    EXPECT_TRUE(diags_of_level(net, DiagLevel::Error).empty()) << shown(all_diags(net));
    const std::vector<DiagnosticRow> warnings = diags_of_level(net, DiagLevel::Warning);
    const std::vector<DiagnosticRow> skipped = of_code(warnings, "param_no_value");
    EXPECT_EQ(lines_of(skipped), (std::vector<std::uint32_t>{2, 3})) << shown(warnings);
    ASSERT_FALSE(skipped.empty());
    EXPECT_EQ(skipped[0].message,
              "`.param d` has no value: the parameter is not defined. HSPICE rejects the deck (a "
              "syntax error). Only this item was skipped. Line: `.param c=1 d e=2`");
    for (const auto& [name, value] :
         std::vector<std::pair<string, double>>{{"c", 1.0}, {"e", 2.0}, {"g", 3.0}}) {
        EXPECT_EQ(param_value(net, name), value) << name;
    }
    for (const char* name : {"d", "f"}) {
        EXPECT_TRUE(net.resolve_param("", name).failed_with(QueryError::Kind::NotFound)) << name;
    }
}

// A text that the caller supplies is read in place of its file: the top
// file and an included file. A file with no supplied text is read from the
// disk.
TEST(QueryLoad, SuppliedTextsStandForTheFiles) {
    TempFolder folder;
    const string main =
        write_deck(folder, "supplied_texts",
                   {{"main.sp", "* t\n.include 'a.inc'\n.include 'b.inc'\n.param p='a+b'\n.end\n"},
                    {"a.inc", ".param a=1\n"},
                    {"b.inc", ".param b=10\n"}});
    EXPECT_EQ(param_value(load(main), "p"), 11.0);
    // the editor holds `main.sp` with another `p`, and `a.inc` with another `a`
    Net net = load_with(main, [](LoadOptions& options) {
        options.texts = [](const string& path, spice::SuppliedText& supplied) {
            const string name = file_name(path);
            if (name == "main.sp") {
                supplied.text = spice::decode_text(
                    "* t\n.include 'a.inc'\n.include 'b.inc'\n.param p='a+b+100'\n.end\n");
            } else if (name == "a.inc") {
                supplied.text = spice::decode_text(".param a=2\n");
            } else {
                return false;
            }
            return true;
        };
    });
    EXPECT_EQ(param_value(net, "p"), 112.0);
    EXPECT_EQ(param_value(net, "b"), 10.0);
}

// The netlist as it was, with a `.lib` file that has other values now, and an
// included file that is gone
TEST(QueryLoad, FilesStandInPlaceOfOthers) {
    TempFolder folder;
    const string main = write_deck(
        folder, "stand_ins",
        {{"main.sp", "* t\n.include 'gone.inc'\n.lib 'c.lib' tt\n.param p='a+b'\n.end\n"},
         {"c.lib", ".lib tt\n.param b=10\n.endl\n"},
         {"then.inc", ".param a=1\n"},
         {"then.lib", ".lib tt\n.param b=20\n.endl\n"}});
    const string at = main.substr(0, main.size() - string("main.sp").size());
    const Net net = load_with(main, [&](LoadOptions& options) {
        options.stand_ins = {{at + "gone.inc", at + "then.inc"}, {at + "c.lib", at + "then.lib"}};
    });
    EXPECT_EQ(param_value(net, "p"), 21.0);
}

TEST(QueryLoad, ThreadsShareASession) {
    // Each instance has values to evaluate: `.if` conditions, and a parameter
    // that reads one of the X line
    string deck = "* threads\n.param g=1\n.model dd d is=1f\n";
    for (int k = 0; k < 500; ++k) {
        const string n = std::to_string(k);
        deck += ".subckt c" + n + " vdd a w=1 l='w*" + n + "+g'\n.param q='l*2+w'\n.if (q > " + n +
                ")\nr1 vdd a 'q'\n.else\nr1 vdd a 1\n.endif\nd1 a 0 dd area='q'\n.ends\n";
        deck += "x" + n + " vdd n" + n + " c" + n + " w='g+" + n + "'\n";
    }
    TempFolder folder;
    const string path = write_deck(folder, "threads", {{"main.sp", deck}});
    const std::vector<string> alone = instance_answers(load(path));
    const Net shared = load(path);
    std::vector<std::vector<string>> answers(4);
    std::vector<std::thread> threads;
    for (std::vector<string>& each : answers) {
        threads.emplace_back([&shared, &each] { each = instance_answers(shared); });
    }
    for (std::thread& thread : threads) thread.join();
    for (const std::vector<string>& each : answers) EXPECT_EQ(each, alone);
}

// The diagnostics evaluate the top level too, while another thread asks for a
// value of it (found with ThreadSanitizer).
TEST(QueryLoad, DiagnosticsAndValuesAtTheSameTime) {
    string deck = "* threads\n.param p0=1\n";
    for (int k = 1; k < 2000; ++k) {
        deck += ".param p" + std::to_string(k) + "='p" + std::to_string(k / 2) + "+1'\n";
    }
    TempFolder folder;
    const Net net = load(write_deck(folder, "threads", {{"main.sp", deck + "r1 1 0 p1999\n"}}));
    std::size_t errors = 1;
    std::thread other([&] { errors = net.summary().errors; });
    for (int k = 1999; k > 0; --k) {
        const string name = "p" + std::to_string(k);
        EXPECT_TRUE(net.resolve_param("", name).get().has_value) << name;
    }
    other.join();
    EXPECT_EQ(errors, 0u);
}
