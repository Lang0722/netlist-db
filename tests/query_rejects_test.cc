// Each golden deck that HSPICE rejects gives a load Error, and the load
// checks of forms that HSPICE rejects give no Error on a deck that HSPICE
// runs.
#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "query_kit.h"

using namespace query_kit;
using std::string;

namespace {

// The codes of the load checks of the forms that HSPICE rejects
const std::vector<string> kCodes = {"undefined_param", "unresolved_model", "override_self",
                                    "statistical_in_element", "statistical_in_param",
                                    "name_then_model", "inductor_model_level"};

std::vector<DiagnosticRow> errors_of(const Net& net) {
    return diags_of_level(net, DiagLevel::Error);
}

std::vector<DiagnosticRow> errors(const string& deck) { return errors_of(load(deck)); }

struct Case {
    string name;
    string deck;
    bool rejected = false; // HSPICE rejects it
};

std::vector<Case> cases() {
    std::vector<Case> out;
    for (const string& name : golden_cases()) {
        const string dir = repo("golden/cases/" + name);
        out.push_back({name, dir + "/deck.sp", expected(name)["extra"].has("rejected")});
    }
    return out;
}

std::vector<string> error_codes(const Net& net) { return codes_of(errors_of(net)); }

} // namespace

TEST(Rejects, RejectedDecksHaveErrors) {
    std::vector<string> silent;
    for (const Case& c : cases()) {
        if (c.rejected && errors(c.deck).empty()) silent.push_back(c.name);
    }
    EXPECT_EQ(silent, std::vector<string>{});
}

TEST(Rejects, LoadChecksNameTheirForm) {
    struct Want {
        const char* name;
        const char* code;
        std::uint32_t line;
    };
    for (const Want& c : std::vector<Want>{
             {"unquoted_space", "unresolved_model", 10},
             {"param_undef_unused", "undefined_param", 2},
             {"res_name_model", "name_then_model", 4},
             {"ind_model_nolevel", "inductor_model_level", 5},
             {"stat_direct", "statistical_in_element", 3},
             {"ovr_self_global", "override_self", 5},
             {"stat_in_mos", "statistical_in_element", 3},
             {"ind_level_twice", "inductor_model_level", 4},
             {"func_zero_args", "func_no_args", 2},
         }) {
        const std::vector<DiagnosticRow> errs =
            errors(repo("golden/cases/" + string(c.name) + "/deck.sp"));
        ASSERT_EQ(errs.size(), 1u) << c.name << ": " << shown(errs);
        const DiagnosticRow& e = errs[0];
        EXPECT_EQ(e.code, c.code) << c.name;
        EXPECT_TRUE(e.has_loc) << c.name;
        EXPECT_EQ(e.loc.line, c.line) << c.name;
    }
    // one name of a lower instance is read at the top level, another in a subckt
    const std::vector<DiagnosticRow> scopes = errors(repo("golden/cases/pe_scope_global/deck.sp"));
    EXPECT_EQ(lines_of(scopes), (std::vector<std::uint32_t>{3, 10})) << shown(scopes);
    const string body = "scripts/hspice_kit/choices/stat_body_quoted/deck.sp";
    const std::vector<DiagnosticRow> in_param = errors(repo(body));
    ASSERT_EQ(in_param.size(), 1u) << shown(in_param);
    EXPECT_EQ(in_param[0].code, "statistical_in_param");
    EXPECT_EQ(in_param[0].loc.line, 3u);
    // the summary note of the expanded totals says so
    const string note = load(repo("golden/cases/stat_direct/deck.sp")).summary().expanded_note;
    EXPECT_TRUE(contains(note, "diagnostics `statistical_in_element` 1")) << note;
}

TEST(Rejects, LoadChecksQuietOnAcceptedDecks) {
    for (const Case& c : cases()) {
        if (c.rejected) continue;
        std::vector<DiagnosticRow> found;
        for (const DiagnosticRow& d : errors(c.deck)) {
            if (std::find(kCodes.begin(), kCodes.end(), d.code) != kCodes.end()) {
                found.push_back(d);
            }
        }
        EXPECT_TRUE(found.empty()) << c.name << ": " << shown(found);
    }
}

TEST(Rejects, LoadChecksScope) {
    TempFolder folder;
    // only on instance paths: an unused subckt gets nothing
    const string body = "rs a b 'agauss(1k,0.1k,3)'\nru a b nosuch\nl1 a b 1n lmod\n";
    auto deck = [&](const string& x) {
        return "* t\n.model lmod l\n.subckt s a b\n" + body + ".ends\n" + x +
               "v1 1 0 1\nr0 1 0 1k\n.op\n.end\n";
    };
    EXPECT_EQ(error_codes(load_text(folder, "unused", deck(""))), std::vector<string>{});
    std::vector<string> used = error_codes(load_text(folder, "used", deck("x1 1 0 s\n")));
    std::sort(used.begin(), used.end());
    EXPECT_EQ(used, (std::vector<string>{"inductor_model_level", "statistical_in_element",
                                         "unresolved_model"}));
    // names that HSPICE knows, a name that an X line or a subckt defines, an
    // inductor card with level=3
    Net net = load_text(folder, "fine",
                        "* t\n.param a='temper*2'\n.model l3 l level=3\n.subckt s a b w=1\n"
                        "rw a b w\nrq a b q\n.ends\nx1 1 0 s q=2\nrt 1 0 'hertz+time+1'\n"
                        "la 1 0 1n l3\nv1 1 0 1\n.op\n.end\n");
    EXPECT_EQ(error_codes(net), std::vector<string>{});
    // a level that is a name (kit `mdl_level_l`)
    net = load_text(folder, "level",
                    "* t\n.param lv=3\n.model lx l level=lv\nlb 1 0 1n lx\nv1 1 0 1\n.end\n");
    EXPECT_EQ(error_codes(net), std::vector<string>{"value_error"});
    // an override that names itself, in a subckt and at the top level, with
    // a top-level `.param` of the name: fine
    net = load_text(folder, "ovr",
                    "* t\n.param w=1\n.subckt c a b w=2\nr1 a b w\n.ends\n.subckt p a b\nxi a b c "
                    "w='w*3'\n.ends\nx1 1 0 c w='w*3'\nx2 1 0 p\nv1 1 0 1\n.op\n.end\n");
    EXPECT_EQ(error_codes(net), std::vector<string>{});
    // the card of an L line can be the word after a name in the value place
    // (`ind_name_model`)
    net = load_text(
        folder, "l_name_model",
        "* t\n.param lval=1n\n.model lmod l level=1\nl1 1 0 lval lmod\nv1 1 0 1\n.op\n.end\n");
    EXPECT_EQ(error_codes(net), std::vector<string>{"inductor_model_level"});
    // a statement with an error can define a name, but not one with `{...}`,
    // whose names are read
    net = load_text(folder, "after_error",
                    "* t\n.param p='{a}*2'\n.param q='z*2'\nr1 1 0 p\nv1 1 0 1\n.op\n.end\n");
    EXPECT_EQ(error_codes(net), (std::vector<string>{"braces", "undefined_param"}));
    EXPECT_FALSE(contains(errors_of(net)[1].message, "can define it"));
    net = load_text(folder, "after_unread",
                    "* t\n.param p 1\n.param q='z*2'\nv1 1 0 1\n.op\n.end\n");
    EXPECT_EQ(error_codes(net), (std::vector<string>{"trailing_text", "undefined_param"}));
    EXPECT_TRUE(contains(errors_of(net)[1].message, "can define it"));
}

// The reasons of parameter resolution for the forms of the review probes
// that HSPICE runs: none says that HSPICE rejects the deck.
TEST(Rejects, ResolverReasonsOfAcceptedForms) {
    auto reason = [](const string& name, const string& path) {
        const ElementParams ep =
            load(repo("golden/cases/" + name + "/deck.sp")).resolve_element(path).get();
        const Resolved& r = named(ep.params, "r");
        return std::make_pair(value_of(r), r.unresolved);
    };
    auto [v, why] = reason("rcl_output_var", "r1");
    // the engine reads `v(out)` as an output variable (golden
    // `rcl_output_var`: HSPICE gives the resistance at the operating point)
    EXPECT_TRUE(!v && contains(why, "output variable")) << why;
    EXPECT_EQ(reason("prot_param", "r1").first, 1000.0);
    EXPECT_EQ(reason("stat_user_func", "r1").first, 2000.0);
}
