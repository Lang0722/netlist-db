// The expanded totals of the summary and the copies and `X` lines of each
// definition: against the `Circuit Statistics` of HSPICE's listings, on a
// bare netlist and with `top=`, and the notes when a total cannot be given.
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "query_hier.h"

using namespace query_hier;
using std::string;
using Counts = std::vector<std::pair<string, std::uint64_t>>;

namespace {

// The element counts of the `Circuit Statistics` of the first job in the
// listing of the golden case `name`, by the loader's type name (`k` for
// `# mutual_inds`, `e` for `# vcvs`, ...); none when the listing has none
// (the `sim_dspf` flow of `dspf_backannot`)
std::optional<Counts> listing_counts(const string& name) {
    static const std::pair<const char*, const char*> kTypes[] = {
        {"resistors", "resistor"},
        {"capacitors", "capacitor"},
        {"inductors", "inductor"},
        {"mutual_inds", "k"},
        {"vccs", "g"},
        {"vcvs", "e"},
        {"cccs", "f"},
        {"ccvs", "h"},
        {"volt_srcs", "vsource"},
        {"curr_srcs", "isource"},
        {"diodes", "diode"},
        {"bjts", "bjt"},
        {"jfets", "j"},
        {"mosfets", "mosfet"},
        {"U elements", "u"},
        {"T elements", "t"},
        {"W elements", "w"},
        {"B elements", "b"},
        {"S elements", "s"},
        {"P elements", "p"},
        {"N elements", "n"},
    };
    const std::vector<string> lines =
        lines_of(read_file(repo("golden/cases/" + name + "/hspice.lis")));
    const auto start = std::find_if(lines.begin(), lines.end(), [](const string& l) {
        return contains(l, "Circuit Statistics");
    });
    if (start == lines.end()) return std::nullopt;
    auto trim = [](const string& text) {
        const std::size_t first = text.find_first_not_of(" \t\r");
        const std::size_t last = text.find_last_not_of(" \t\r");
        return first == string::npos ? string() : text.substr(first, last - first + 1);
    };
    Counts counts;
    const auto end = lines.end() - start > 12 ? start + 12 : lines.end();
    for (auto line = start + 1; line < end; ++line) {
        std::size_t hash = line->find('#');
        while (hash != string::npos) {
            const std::size_t next = line->find('#', hash + 1);
            const string part =
                line->substr(hash + 1, next == string::npos ? string::npos : next - hash - 1);
            hash = next;
            const std::size_t eq = part.find('=');
            if (eq == string::npos) continue;
            const string key = trim(part.substr(0, eq));
            for (const auto& [listed, kind] : kTypes) {
                if (key != listed) continue;
                const string value = trim(part.substr(eq + 1));
                EXPECT_FALSE(value.empty() || value.find_first_not_of("0123456789") != string::npos)
                    << name << ": " << key << " = " << value;
                counts.emplace_back(kind, std::stoull("0" + value));
            }
        }
    }
    EXPECT_EQ(counts.size(), std::size(kTypes)) << name;
    return counts;
}

std::map<string, std::uint64_t> totals_map(const std::vector<TypeTotal>& totals) {
    std::map<string, std::uint64_t> map;
    for (const TypeTotal& t : totals)
        map[t.type] += t.count;
    return map;
}

std::uint64_t count_of(const std::map<string, std::uint64_t>& map, const string& kind) {
    const auto it = map.find(kind);
    return it == map.end() ? 0 : it->second;
}

} // namespace

TEST(HierCounts, GoldenHierCounts) {
    Net net = load(repo("golden/cases/hier_counts/deck.sp"));
    const Json want = expected("hier_counts");
    ASSERT_EQ(want["extra"]["marker_counts"].type(), Json::Type::Object);
    for (const auto& [def, n] : want["extra"]["marker_counts"].object()) {
        EXPECT_EQ(copies(net, def), n.u64()) << "copies of " << def;
    }
    EXPECT_EQ(copies(net, "unused"), 0u);
    EXPECT_EQ(x_lines(row(net, "unused")), 0u);
    // `leaf` is called by xl1, xl2, xl3 in `mid` and xl0 in `blk`
    EXPECT_EQ(x_lines(row(net, "leaf")), 4u);
    EXPECT_EQ(x_lines(row(net, "mid")), 3u);
    EXPECT_EQ(x_lines(row(net, "blk")), 2u);
    const Json& totals = want["totals"];
    EXPECT_EQ(expanded(net, "resistor"), totals["resistors"].u64());
    EXPECT_EQ(expanded(net, "capacitor"), totals["capacitors"].u64());
    EXPECT_EQ(expanded(net, "mosfet"), totals["mosfets"].u64());
    EXPECT_EQ(expanded(net, "vsource"), 1u);
    const Summary s = net.summary();
    EXPECT_EQ(expanded_instances(s), totals["subckt_instances"].u64());
    EXPECT_EQ(s.expanded_note, "");
    // `m=2` is reported, never multiplied into the copies
    const ElementInfo xm2 = info(net, "x1.xm2");
    EXPECT_TRUE(std::any_of(xm2.params.begin(), xm2.params.end(),
                            [](const NameText& p) { return p.name == "m" && p.text == "2"; }));
    const Paged<InstanceRef> refs = net.instances_of("mid", all_page()).get();
    const auto ref = std::find_if(refs.items.begin(), refs.items.end(),
                                  [](const InstanceRef& r) { return r.instance == "xm2"; });
    ASSERT_NE(ref, refs.items.end());
    EXPECT_EQ(opt(ref->has_m, ref->m), "2");
    EXPECT_EQ(opt(ref->has_copies, ref->copies), 2u) << "two `blk` copies, m not multiplied";
}

TEST(HierCounts, GoldenTotalsAllCases) {
    // every case HSPICE ran: the expanded totals of the first run equal the
    // `Circuit Statistics` of the listing, for every element type (the
    // letters the parser does not read by their letter name). The loader
    // skips a statement that HSPICE counts in these cases, with an error
    // diagnostic that the summary notes.
    const std::vector<string> skipped_with_error = {"cap_value_model"};
    // an `X` line calls a subckt that a `.prot` region defines: the loader
    // does not read the region, so the totals are a lower bound, with a
    // summary note
    const std::vector<string> protected_lower_bound = {"prot_subckt"};
    auto holds = [](const std::vector<string>& names, const string& name) {
        return std::find(names.begin(), names.end(), name) != names.end();
    };
    std::size_t checked = 0;
    for (const string& name : golden_cases()) {
        const Json want = expected(name);
        if (want["extra"].has("rejected")) continue;
        Net net = load(repo("golden/cases/" + name + "/deck.sp"));
        const Summary s = net.summary();
        if (holds(skipped_with_error, name)) {
            EXPECT_GT(s.errors, 0u) << name;
            EXPECT_TRUE(contains(s.expanded_note, "error")) << name << ": " << s.expanded_note;
            continue;
        }
        EXPECT_TRUE(s.has_expanded) << name << ": no totals: " << s.expanded_note;
        std::map<string, std::uint64_t> got = totals_map(s.expanded_devices);
        if (holds(protected_lower_bound, name)) {
            EXPECT_TRUE(contains(s.expanded_note, "lower bound") &&
                        contains(s.expanded_note, ".prot"))
                << name << ": " << s.expanded_note;
            const std::optional<Counts> counts = listing_counts(name);
            ASSERT_TRUE(counts) << name;
            for (const auto& [kind, n] : *counts) {
                EXPECT_LE(count_of(got, kind), n) << name << ": " << kind;
            }
            continue;
        }
        // HSPICE counts the parasitic R and C of an included DSPF
        // (`dspf_included`); the summary gives them apart
        for (const TypeTotal& t : s.expanded_parasitics)
            got[t.type] += t.count;
        const Json& totals = want["totals"];
        for (const auto& [key, kind] : std::vector<std::pair<string, string>>{
                 {"resistors", "resistor"}, {"capacitors", "capacitor"}, {"mosfets", "mosfet"}}) {
            const std::optional<std::uint64_t> n = totals[key].u64();
            if (!n) continue;
            // `dspf_backannot`: the totals are those of the pre-layout deck
            EXPECT_EQ(count_of(got, kind), *n) << name << ": " << kind;
        }
        if (const std::optional<std::uint64_t> n = totals["subckt_instances"].u64()) {
            EXPECT_EQ(expanded_instances(s), *n) << name << ": instances";
        }
        if (const std::optional<Counts> counts = listing_counts(name)) {
            for (const auto& [kind, n] : *counts) {
                EXPECT_EQ(count_of(got, kind), n) << name << ": " << kind;
            }
        }
        ++checked;
    }
    EXPECT_GT(checked, 75u) << checked << " cases";
}

TEST(HierCounts, GoldenHierEmptyKinds) {
    // empty subckts, a subckt with only a `.param`, and every element type
    // that HSPICE counts, under an `m=2` instance too
    Net net = load(repo("golden/cases/hier_empty_kinds/deck.sp"));
    const std::optional<Counts> counts = listing_counts("hier_empty_kinds");
    ASSERT_TRUE(counts);
    for (const auto& [kind, n] : *counts)
        EXPECT_EQ(expanded(net, kind), n) << kind;
    EXPECT_EQ(expanded(net, "k"), 2u);
    EXPECT_EQ(expanded(net, "e"), 2u);
    EXPECT_EQ(expanded(net, "vsource"), 3u);
    EXPECT_EQ(copies(net, "empty"), 2u);
    EXPECT_EQ(copies(net, "kinds"), 2u);
    const Json want = expected("hier_empty_kinds");
    EXPECT_EQ(expanded_instances(net.summary()), want["totals"]["subckt_instances"].u64());
    EXPECT_EQ(net.summary().expanded_note, "");
}

TEST(HierCounts, BareNetlistNoRoot) {
    const string path = repo("tests/decks/asap7_extracted.sp");
    Net net = load(path);
    const std::vector<SubcktRow> all = rows(net);
    EXPECT_EQ(all.size(), 3u);
    for (const SubcktRow& r : all) {
        EXPECT_FALSE(r.has_copies) << r.name;
        EXPECT_EQ(r.copies_note, "no top-level instances");
    }
    // x_lines work without a root
    EXPECT_EQ(x_lines(row(net, "PM_INVx1_ASAP7_75t_R%A")), 1u);
    EXPECT_EQ(x_lines(row(net, "PM_INVx1_ASAP7_75t_R%Y")), 1u);
    const Summary s = net.summary();
    EXPECT_FALSE(s.has_expanded);
    EXPECT_EQ(s.expanded_note, "no top-level instances");
    // instance paths need a root
    EXPECT_TRUE(net.element_info("m0").failed_with(QueryError::Kind::BadArgument));

    // `top=` the first subckt
    net = load_top(path, "PM_INVx1_ASAP7_75t_R%A");
    EXPECT_EQ(copies(net, "PM_INVx1_ASAP7_75t_R%A"), 1u);
    EXPECT_EQ(copies(net, "PM_INVx1_ASAP7_75t_R%Y"), 0u);
    EXPECT_EQ(copies(net, "INVx1_ASAP7_75t_R"), 0u);
    EXPECT_EQ(expanded(net, "capacitor"), 8u);
    EXPECT_EQ(expanded_instances(net.summary()), 0u);
    EXPECT_EQ(info(net, "c1").def, "PM_INVx1_ASAP7_75t_R%A");
    // `top=` the cell
    net = load_top(path, "invx1_asap7_75t_r");
    EXPECT_EQ(copies(net, "PM_INVx1_ASAP7_75t_R%A"), 1u);
    EXPECT_EQ(copies(net, "PM_INVx1_ASAP7_75t_R%Y"), 1u);
    EXPECT_EQ(expanded(net, "mosfet"), 2u);
    EXPECT_EQ(expanded_instances(net.summary()), 2u);
    const ElementInfo x = info(net, "x_pm_invx1_asap7_75t_r%y");
    EXPECT_EQ(x.binds_to, "PM_INVx1_ASAP7_75t_R%Y");
    Pairs pins;
    for (const PinNet& p : x.pins)
        pins.emplace_back(p.role, p.net);
    EXPECT_EQ(pins, (Pairs{{"vss", "vss"},
                           {"17", "Y"},
                           {"13", "N_M0_d"},
                           {"25", "N_M1_d"},
                           {"11", "N_Y_11"},
                           {"8", "N_Y_8"},
                           {"7", "N_Y_7"}}));
    EXPECT_EQ(info(net, "x_pm_invx1_asap7_75t_r%y.r1").def, "PM_INVx1_ASAP7_75t_R%Y");
}

TEST(HierCounts, ProtectedRegionNotedInTotals) {
    // the elements inside `.prot`/`.unprot` are not parsed, so the totals
    // miss them: the note says so
    TempFolder folder;
    Net net = load_text(folder, "prot",
                        "* t\n.subckt cell a\nr1 a 0 1\n.prot\nr2 a 0 2\nr3 a 0 3\n.unprot\n.ends\n"
                        "x1 1 cell\n");
    EXPECT_EQ(with_code(net, "protected_region").size(), 1u);
    EXPECT_EQ(expanded(net, "resistor"), 1u);
    const string note = net.summary().expanded_note;
    EXPECT_TRUE(contains(note, "protected_region")) << note;
}

TEST(HierCounts, OverflowNote) {
    // l0 calls l1 twice, l1 calls l2 twice, ...: l64 has 2^64 copies
    string text = "* t\n";
    for (int k = 0; k < 64; ++k) {
        const string n = std::to_string(k + 1);
        text += ".subckt l" + std::to_string(k) + " p\nxa p l" + n + "\nxb p l" + n + "\n.ends\n";
    }
    text += ".subckt l64 p\nr1 p 0 1\n.ends\nx0 1 l0\n";
    TempFolder folder;
    Net net = load_text(folder, "overflow", text);
    EXPECT_EQ(copies(net, "l63"), std::uint64_t{1} << 63);
    const SubcktRow r = row(net, "l64");
    EXPECT_FALSE(r.has_copies);
    EXPECT_EQ(r.copies_note, "overflow");
    const Summary s = net.summary();
    EXPECT_FALSE(s.has_expanded);
    EXPECT_TRUE(contains(s.expanded_note, "overflow")) << s.expanded_note;
    EXPECT_TRUE(with_code(net, "subckt_cycle").empty());
}

TEST(HierCounts, DeepAndWideHierarchiesAreLinear) {
    // a chain of 20k definitions (no recursion in the analysis) and a
    // definition with 20k X lines
    const int n = 20000;
    const string last = "c" + std::to_string(n);
    string text = "* t\n";
    for (int k = 0; k < n; ++k) {
        text += ".subckt c" + std::to_string(k) + " p\nxn p c" + std::to_string(k + 1) +
                "\nr1 p 0 1\n.ends\n";
    }
    text += ".subckt " + last + " p\nr1 p 0 1\n.ends\n.subckt wide p\n";
    for (int k = 0; k < n; ++k)
        text += "x" + std::to_string(k) + " p " + last + "\n";
    text += ".ends\nx0 1 c0\nxw 1 wide\n";
    TempFolder folder;
    const auto start = std::chrono::steady_clock::now();
    Net net = load_text(folder, "deep_wide", text);
    const auto took = std::chrono::steady_clock::now() - start;
    // the walk goes no deeper than 256 levels of instances: the copies of
    // the end of the chain are not known
    EXPECT_FALSE(copies(net, last));
    EXPECT_EQ(with_code(net, "hierarchy_too_deep").size(), 1u);
    EXPECT_EQ(copies(net, "wide"), 1u);
    EXPECT_EQ(info(net, "x0" + repeated(".xn", n) + ".r1").def, last);
    EXPECT_LT(took, std::chrono::seconds(20));
}
