// R, C and L lines: the value, TC1 and TC2, the model word, quoted values,
// the element `scale=` and `.option scale`, and `dtemp=`.
#include <gtest/gtest.h>

#include <algorithm>
#include <charconv>
#include <string>
#include <tuple>
#include <vector>

#include "query_golden.h"

using namespace query_golden;
using std::string;

namespace {

// `x` in the shortest digits that read back as `x`, with no exponent
// (`992.06`, `1000`)
string plain(double x) {
    char buffer[400];
    const auto end = std::to_chars(buffer, buffer + sizeof buffer, x, std::chars_format::fixed);
    return string(buffer, end.ptr);
}

// `x` in the shortest digits that read back as `x`, with an exponent of no
// sign or zeros of its own (`9.9206e2`, `1e-12`)
string exponent_form(double x) {
    char buffer[64];
    const auto end =
        std::to_chars(buffer, buffer + sizeof buffer, x, std::chars_format::scientific);
    const string text(buffer, end.ptr);
    const std::size_t e = text.find('e');
    return text.substr(0, e + 1) + std::to_string(std::stoi(text.substr(e + 1)));
}

// The parameters of `json` (an object) whose names start with `tc`
std::size_t tc_keys(const Json& json) {
    const auto& items = json.members();
    return std::size_t(std::count_if(items.begin(), items.end(), [](const auto& item) {
        return starts_with(item.first, "tc");
    }));
}

// The op value of the resistor `name` of the golden `exp`
std::optional<double> op_value(const Json& exp, const string& name) {
    for (const Json& r : exp["resistors"].elements()) {
        if (string_of(r["path"]) == name) return r["value"].number();
    }
    return std::nullopt;
}

} // namespace

// The bare numbers after an R, C or L value are TC1, TC2 (golden
// `res_tc_positional`, `cl_tc_positional`). The value is the element's own
// value; at a temperature that is not TNOM, a caveat gives the
// temperature-adjusted value, which `.op` prints.
TEST(GoldenRcl, GoldenRclTc) {
    // `rcl_name_first_cl`, `ind_name_model`: a parameter name in the C or L
    // value place, then numbers or a model name
    for (const string name : {"cl_tc_positional", "rcl_name_first_cl", "ind_name_model"}) {
        for (const auto& [group, key, at_temp] : std::vector<std::tuple<string, string, string>>{
                 {"capacitors", "c", "c_at_temp"}, {"inductors", "l", "l_at_temp"}}) {
            Net net = golden(name);
            const Json exp = expected(name);
            if (exp["extra"][group].kind() != Json::Kind::Object) continue;
            for (const auto& [element, want] : exp["extra"][group].members()) {
                const ElementParams ep = net.resolve_element(element).get();
                approx(value(net, element, key), want[key].number().value_or(0));
                for (const char* tc : {"tc1", "tc2"}) {
                    const std::optional<double> w = want[tc].number();
                    ASSERT_TRUE(w) << element << " " << tc;
                    if (*w == 0.0) {
                        EXPECT_FALSE(has_param(ep, tc)) << element << " has " << tc;
                    } else {
                        const Resolved p = param(ep, tc);
                        EXPECT_TRUE(p.has_value) << element << " " << tc;
                        approx(p.value, *w);
                    }
                }
                EXPECT_EQ(ep.model, string_of(want["model"]))
                    << element << ": model";
                const Resolved v = param(ep, key);
                if (want["tc1"].number() != 0.0) {
                    const std::optional<double> adjusted = want[at_temp].number();
                    ASSERT_TRUE(adjusted) << element;
                    const string shown_value = exponent_form(*adjusted);
                    EXPECT_TRUE(std::any_of(v.caveats.begin(), v.caveats.end(),
                                            [&](const string& c) {
                                                return contains(c, "125") &&
                                                       contains(c, shown_value);
                                            }))
                        << element << ": no caveat with the value " << shown_value
                        << " at 125: " << joined(v.caveats);
                } else if (name == "cl_tc_positional") {
                    EXPECT_TRUE(v.caveats.empty()) << element << ": " << joined(v.caveats);
                } else {
                    EXPECT_FALSE(caveats_hold(v, "TC1/TC2"))
                        << element << ": " << joined(v.caveats);
                }
            }
        }
    }
    // the caveat of a name in the value place names the probe
    for (const auto& [name, element, key] : std::vector<std::tuple<string, string, string>>{
             {"rcl_name_first_cl", "c1", "c"},
             {"rcl_name_first_cl", "c2", "c"},
             {"rcl_name_first_cl", "l1", "l"},
             {"rcl_name_first_cl", "l4", "l"},
             {"ind_name_model", "l2", "l"},
             {"ind_name_model", "l3", "l"},
         }) {
        const Resolved v = param_of(golden(name), element, key);
        EXPECT_TRUE(caveats_hold(v, "golden `" + name + "`") || caveats_hold(v, "`" + name + "`)"))
            << name << " " << element << ": " << joined(v.caveats);
    }
    // the value at TNOM, and the `.op` value (adjusted to 125) in the
    // caveat; `rcl_param_tc` has a parameter name as the value, and
    // `rcl_tc_kw_after`, `rcl_kw_after_more` an `r=` after it (the value at
    // TNOM of each is `nominal_value`, or `r` in `tc`)
    for (const string name :
         {"res_tc_positional", "rcl_param_tc", "rcl_tc_kw_after", "rcl_kw_after_more"}) {
        Net net = golden(name);
        const Json exp = expected(name);
        const std::optional<double> nominal = exp["extra"]["nominal_value"].number();
        ASSERT_EQ(exp["extra"]["tc"].kind(), Json::Kind::Object) << name;
        for (const auto& [element, tc] : exp["extra"]["tc"].members()) {
            const ElementParams ep = net.resolve_element(element).get();
            if (nominal) {
                EXPECT_TRUE(param(ep, "r").has_value) << element;
                approx(param(ep, "r").value, *nominal);
            }
            EXPECT_EQ(std::size_t(std::count_if(
                          ep.params.begin(), ep.params.end(),
                          [](const Resolved& p) { return starts_with(p.name, "tc"); })),
                      tc_keys(tc))
                << name << " " << element << ": " << joined(names_of(ep.params));
            for (const auto& [k, w] : tc.members()) {
                const Resolved p = param(ep, k);
                EXPECT_TRUE(p.has_value) << element << "." << k;
                approx(p.value, w.number().value_or(0));
            }
            const std::optional<double> op = op_value(exp, element);
            ASSERT_TRUE(op) << name << " " << element;
            const string shown_value = plain(*op);
            const Resolved r = param(ep, "r");
            EXPECT_TRUE(std::any_of(
                r.caveats.begin(), r.caveats.end(),
                [&](const string& c) { return contains(c, "125") && contains(c, shown_value); }))
                << name << " " << element << ": no caveat with the value " << shown_value
                << " at 125: " << joined(r.caveats);
        }
    }
    // no TC at 125: no caveat
    EXPECT_TRUE(param_of(golden("res_tc_positional"), "r5", "r").caveats.empty());
    // TNOM from `.option tnom`: dT = 125 - 50
    TempFolder folder;
    Net net = load_text(folder, "tnom",
                        "* t\n.temp 125\n.option tnom=50\nv1 1 0 1\nr1 1 0 1k tc1=0.004\nr2 1 0 "
                        "1k\n.end\n");
    const Resolved r = param_of(net, "r1", "r");
    EXPECT_EQ(value_of(r), 1000.0);
    EXPECT_TRUE(caveats_hold(r, "TNOM 50") && caveats_hold(r, "= 1300 ")) << joined(r.caveats);
}

// Two tokens after the R/C/L nodes: model and value when a `.model` of the
// first word is visible, else value and TC1 (R, C, and L with a number
// second) or value and model (L with a name second). One bare name is a
// model when a `.model` of that name is visible.
TEST(GoldenRcl, RclTwoTokens) {
    TempFolder folder;
    Net net = load_text(folder, "rcl",
                        "* t\n.param rval=2k lval=3n\n.model rmod r\n.model lmod l level=3\nv1 1 0 "
                        "1\n"
                        "r1 1 0 rval 0.004\nr2 1 0 rmod 5k\nr3 1 0 rmod\nr4 1 0 rval 0.004 1e-5\n"
                        "r5 1 0 rval 0.004 tc1=1e-3\nr6 1 0 nomodel r=3k\nr7 1 0 rval\nr8 1 0 "
                        "rval r=3k\n"
                        "r9 1 0 rval 0.004 1e-5 3 tc2=2e-5 r=3k\nl5 1 6 lval lmod2 0.004 "
                        "l=5n\nl6 1 7 1n lmod l=5n\n"
                        "l1 1 2 lval lmod\nl2 1 3 1n lmod\nl3 1 4 lval 0.004\nl4 1 5 lmod 2n\n"
                        "c1 1 0 rval 0.004\nr10 1 0 rval 0.004 1e-5 3 2 7\n.end\n");
    ElementParams ep = net.resolve_element("r1").get();
    EXPECT_EQ(value_of(param(ep, "r")), 2000.0);
    EXPECT_EQ(value_of(param(ep, "tc1")), 0.004);
    EXPECT_EQ(ep.model, "");
    EXPECT_TRUE(caveats_hold(param(ep, "r"), "rval"));
    ep = net.resolve_element("r2").get();
    EXPECT_EQ(value_of(param(ep, "r")), 5000.0);
    EXPECT_EQ(ep.model, "rmod");
    ep = net.resolve_element("r3").get();
    EXPECT_TRUE(contains(unresolved(param(ep, "r")), "rmod"));
    EXPECT_EQ(ep.model, "rmod");
    ep = net.resolve_element("r4").get();
    EXPECT_EQ(value_of(param(ep, "r")), 2000.0);
    EXPECT_EQ(value_of(param(ep, "tc1")), 0.004);
    EXPECT_EQ(value_of(param(ep, "tc2")), 1e-5);
    ep = net.resolve_element("r5").get();
    EXPECT_EQ(value_of(param(ep, "tc1")), 1e-3) << "the keyword wins";
    EXPECT_FALSE(has_param(ep, "tc2"));
    // a name in the value place, then `r=`: HSPICE uses the name and not the
    // `r=` (golden `rcl_kw_after_more`); a name that is not defined is a model
    // whose card is missing
    ep = net.resolve_element("r6").get();
    EXPECT_EQ(ep.model, "nomodel");
    EXPECT_EQ(value_of(param(ep, "r")), 3000.0);
    EXPECT_EQ(value(net, "r7", "r"), 2000.0);
    ep = net.resolve_element("r8").get();
    EXPECT_EQ(value_of(param(ep, "r")), 2000.0);
    EXPECT_TRUE(caveats_hold(param(ep, "r"), "`r=3k`"));
    // the numbers after the name are TC1, TC2 (golden `rcl_tc_kw_after`) and
    // the scale (kit `r_third_number`), a keyword wins over the number in its
    // place
    ep = net.resolve_element("r9").get();
    const Resolved r = param(ep, "r");
    EXPECT_EQ(value_of(r), 6000.0);
    EXPECT_TRUE(caveats_hold(r, "Then `3` is `scale`") && caveats_hold(r, "TC1 and TC2"))
        << joined(r.caveats);
    EXPECT_EQ(value_of(param(ep, "tc1")), 0.004);
    EXPECT_EQ(value_of(param(ep, "tc2")), 2e-5);
    EXPECT_EQ(value_of(param(ep, "scale")), 3.0);
    EXPECT_EQ(ep.params.size(), 4u) << joined(names_of(ep.params));
    // four numbers have a place on an R line (kit `r_five_numbers`)
    ep = net.resolve_element("r10").get();
    EXPECT_EQ(value_of(param(ep, "m")), 2.0);
    EXPECT_EQ(ep.params.size(), 5u) << joined(names_of(ep.params));
    EXPECT_TRUE(caveats_hold(param(ep, "r"), "does not use `7`"))
        << joined(param(ep, "r").caveats);
    // L: a name, then a model name, then TC1, then `l=` (not probed); a
    // number before the model is replaced by `l=` (golden `elem_dup_kw`)
    ep = net.resolve_element("l5").get();
    EXPECT_EQ(value_of(param(ep, "l")), 3e-9);
    EXPECT_EQ(value_of(param(ep, "tc1")), 0.004);
    EXPECT_TRUE(caveats_hold(param(ep, "l"), "was probed for R only"));
    EXPECT_TRUE(any_holds(ep.caveats, "lmod2")) << joined(ep.caveats);
    for (const auto& [path, want] : std::vector<std::pair<string, double>>{
             {"l6", 5e-9}, {"l1", 3e-9}, {"l2", 1e-9}, {"l4", 2e-9}}) {
        ep = net.resolve_element(path).get();
        EXPECT_EQ(value_of(param(ep, "l")), want) << path;
        EXPECT_EQ(ep.model, "lmod") << path;
    }
    ep = net.resolve_element("l3").get();
    EXPECT_EQ(value_of(param(ep, "l")), 3e-9);
    EXPECT_EQ(value_of(param(ep, "tc1")), 0.004);
    ep = net.resolve_element("c1").get();
    EXPECT_EQ(value_of(param(ep, "c")), 2000.0);
    EXPECT_EQ(value_of(param(ep, "tc1")), 0.004);
}

// A parameter name as the R or C value, then the name of a visible model
// card: HSPICE rejects the R line (golden `res_name_model`) and uses a
// capacitance of 0 for C (golden `cap_name_model`).
TEST(GoldenRcl, RcNameThenModel) {
    ElementParams ep = golden("res_name_model").resolve_element("r1").get();
    EXPECT_TRUE(contains(unresolved(param(ep, "r")), "third node"));
    EXPECT_EQ(ep.model, "rmod");
    EXPECT_FALSE(has_param(ep, "tc1")) << joined(names_of(ep.params));
    ep = golden("cap_name_model").resolve_element("c1").get();
    EXPECT_TRUE(contains(unresolved(param(ep, "c")), "capacitance of 0"));
    EXPECT_EQ(ep.model, "cmod");
}

// The numbers after a name value move one place on (golden `rcl_param_tc`);
// a keyword `tc1=` or `tc2=` wins over the number in its place, and params
// stay unique by name.
TEST(GoldenRcl, RclNameValueTcKeywords) {
    TempFolder folder;
    Net net = load_text(folder, "tc_kw",
                        "* t\n.param rval=2k\nv1 1 0 1\nr1 1 0 rval 0.004 1e-5 tc2=2e-5\n"
                        "r2 1 0 rval 0.004 1e-5 tc1=3e-3\nR3 1 0 R=1k\nr4 1 0 2k\n.end\n");
    auto names = [](const ElementParams& ep) {
        std::vector<string> out;
        for (const Resolved& p : ep.params)
            out.push_back(lower(p.name));
        return out;
    };
    const std::vector<string> r_tc = {"r", "tc1", "tc2"};
    ElementParams ep = net.resolve_element("r1").get();
    EXPECT_EQ(names(ep), r_tc);
    EXPECT_EQ(value_of(param(ep, "tc1")), 0.004);
    EXPECT_EQ(value_of(param(ep, "tc2")), 2e-5);
    ep = net.resolve_element("r2").get();
    EXPECT_EQ(names(ep), r_tc);
    EXPECT_EQ(value_of(param(ep, "tc1")), 3e-3);
    EXPECT_EQ(value_of(param(ep, "tc2")), 1e-5);
    // the value is named `r`, whatever the deck's spelling of `R=`
    for (const char* path : {"r3", "r4"}) {
        ep = net.resolve_element(path).get();
        ASSERT_FALSE(ep.params.empty()) << path;
        EXPECT_EQ(ep.params[0].name, "r") << path;
    }
}

// A quoted expression in the place of the R, C or L value is the value, and
// a later `r=`, `c=` or `l=` is not used (golden `rcl_quoted_sticky_local`,
// `rcl_quoted_more`); a number there loses to the keyword (golden
// `elem_dup_kw`). Not probed: the numbers after a quoted value (TC1, TC2, as
// after a name), an L model after it, and a quoted value after a model name.
TEST(GoldenRcl, RclQuotedValue) {
    Net net = golden("rcl_quoted_more");
    for (const auto& [path, key, want] : std::vector<std::tuple<string, string, double>>{
             {"r14", "r", 2000.0},
             {"r15", "r", 2000.0},
             {"c1", "c", 2e-12},
             {"c2", "c", 2e-12},
             {"l1", "l", 2e-9},
             {"l2", "l", 2e-9},
         }) {
        const Resolved p = param_of(net, path, key);
        EXPECT_TRUE(p.has_value) << path;
        approx(p.value, want);
        EXPECT_TRUE(caveats_hold(p, "rcl_quoted_more")) << path << ": " << joined(p.caveats);
    }
    EXPECT_EQ(value(net, "r15", "tc1"), 0.004);
    // a quoted C or L value that goes on on a `+` line (golden
    // `rcl_quoted_plus`: `cap eff` 6.0000p, `ind eff` 6.0000n)
    net = golden("rcl_quoted_plus");
    approx(value(net, "c1", "c"), 6e-12);
    approx(value(net, "l1", "l"), 6e-9);
    net = golden("rcl_quoted_sticky_local");
    EXPECT_EQ(value(net, "r10", "r"), 2000.0);
    EXPECT_EQ(value(net, "r13", "r"), 5000.0);
    TempFolder folder;
    net = load_text(folder, "quoted_more",
                    "* t\n.param rval=2k lval=2n cval=2p\n.model lmod l level=3\n.model cmod "
                    "c\nv1 1 0 1\n"
                    "r1 1 0 'rval' 0.004 1e-5 r=5k\nl1 1 2 'lval' lmod 0.004 l=5n\nc1 1 0 cmod "
                    "'cval' c=5p\n.end\n");
    ElementParams ep = net.resolve_element("r1").get();
    EXPECT_EQ(value_of(param(ep, "r")), 2000.0);
    EXPECT_EQ(value_of(param(ep, "tc1")), 0.004);
    EXPECT_EQ(value_of(param(ep, "tc2")), 1e-5);
    EXPECT_TRUE(caveats_hold(param(ep, "r"), "not probed after a quoted expression"));
    ep = net.resolve_element("l1").get();
    EXPECT_EQ(value_of(param(ep, "l")), 2e-9);
    EXPECT_EQ(value_of(param(ep, "tc1")), 0.004);
    EXPECT_EQ(ep.model, "lmod");
    const Resolved c = param_of(net, "c1", "c");
    EXPECT_EQ(value_of(c), 2e-12);
    EXPECT_TRUE(caveats_hold(c, "after a model name")) << joined(c.caveats);
    // a quoted value that goes on on a `+` line, as `param_text` reads it
    // (golden `rcl_quoted_plus` pins the forms that HSPICE accepts); a `$`
    // inside the quotes is not a comment, and HSPICE rejects the deck
    // (golden `rcl_quoted_dollar`)
    net = load_text(folder, "quoted_plus",
                    "* t\n.param rval=2k\nv1 1 0 1\nr3 1 0 'rval\n+ *3' r=5k\nr4 1 0 'rval $ "
                    "c\n+ *2' tc1=0.004 r=5k\n.end\n");
    EXPECT_EQ(value(net, "r3", "r"), 6000.0);
    EXPECT_TRUE(contains(unresolved(param_of(net, "r4", "r")), "`$` inside quotes"));
    EXPECT_EQ(value(net, "r4", "tc1"), 0.004);
}

// The element `scale=` multiplies the R, C and L value (golden
// `src_delay_scale`, `elem_scale_cl`); `.option scale` multiplies the sizes of
// a line with a card (kit `scale_rc`), not an inductor's inductance.
TEST(GoldenRcl, ElementScale) {
    Net net = golden("elem_scale_cl");
    const Json exp = expected("elem_scale_cl");
    for (const auto& [group, key, eff] : std::vector<std::tuple<string, string, string>>{
             {"capacitors", "c", "cap_eff"}, {"inductors", "l", "ind_eff"}}) {
        ASSERT_EQ(exp["extra"][group].kind(), Json::Kind::Object) << group;
        for (const auto& [name, want] : exp["extra"][group].members()) {
            const Resolved v = param_of(net, name, key);
            EXPECT_TRUE(v.has_value) << name;
            approx(v.value, want[eff].number().value_or(0));
            EXPECT_TRUE(caveats_hold(v, "scale=3")) << name << ": " << joined(v.caveats);
        }
    }
    Resolved r = param_of(golden("src_delay_scale"), "r6", "r");
    EXPECT_EQ(value_of(r), 2000.0);
    EXPECT_TRUE(std::any_of(r.chain.begin(), r.chain.end(),
                            [](const ChainStep& s) { return same_letters(s.name, "scale"); }));
    // with TC1 at 125, the TC caveat uses the scaled value; with a model
    // card, the value is still multiplied (neither probed)
    TempFolder folder;
    net = load_text(folder, "scale_tc",
                    "* t\n.temp 125\n.model rm r\nv1 1 0 1\nr1 1 0 1k scale=2 tc1=0.004\nr2 1 0 "
                    "rm 1k scale=2\n.end\n");
    r = param_of(net, "r1", "r");
    EXPECT_EQ(value_of(r), 2000.0);
    EXPECT_TRUE(caveats_hold(r, "= 2800 ")) << joined(r.caveats);
    ElementParams ep = net.resolve_element("r2").get();
    r = param(ep, "r");
    EXPECT_EQ(value_of(r), 2000.0);
    EXPECT_EQ(ep.model, "rm");
    EXPECT_TRUE(caveats_hold(r, "model")) << joined(r.caveats);
    net = load_text(folder, "scale_more",
                    "* t\n.option scale=1e-6\n.model rm r rsh=1\nv1 1 0 1\nr1 1 0 1k scale=sx\n"
                    "l1 1 2 3n\nr2 2 0 1k l=2 w=1\nr3 2 0 rm l=2 w=1\n.end\n");
    EXPECT_TRUE(contains(unresolved(param_of(net, "r1", "r")), "scale"));
    r = param_of(net, "l1", "l");
    EXPECT_TRUE(r.caveats.empty()) << joined(r.caveats);
    ep = net.resolve_element("r2").get();
    EXPECT_EQ(value_of(param(ep, "l")), 2.0);
    EXPECT_TRUE(param(ep, "l").caveats.empty()) << joined(param(ep, "l").caveats);
    ep = net.resolve_element("r3").get();
    EXPECT_EQ(value_of(param(ep, "l")), 2e-6);
    EXPECT_EQ(value_of(param(ep, "w")), 1e-6);
    EXPECT_TRUE(caveats_hold(param(ep, "l"), "option scale"));
}

// `.option scale` multiplies the sizes of a MOSFET, an area by its square (kit
// `scale_mosfet`); `dtemp=` on a line with TC1 gives the TC caveat at TNOM too;
// a duplicate `.subckt` on the
// path gives a caveat (HSPICE rejects the deck, golden `dup_subckt`).
TEST(GoldenRcl, ScaleDtempAndDuplicateCaveats) {
    TempFolder folder;
    Net net = load_text(folder, "scale",
                        "* t\n.option scale=1e-6\n.model nch nmos level=1\nv1 1 0 1\n"
                        "m1 1 1 0 0 nch w=2 l=1 m=2 ad=3\nr1 1 0 1k tc1=1e-3 dtemp=10\nr2 1 0 1k "
                        "tc1=1e-3\n.end\n");
    ElementParams ep = net.resolve_element("m1").get();
    EXPECT_EQ(value_of(param(ep, "w")), 2e-6);
    EXPECT_EQ(value_of(param(ep, "l")), 1e-6);
    EXPECT_EQ(value_of(param(ep, "ad")), 3 * 1e-6 * 1e-6);
    EXPECT_EQ(param(ep, "ad").chain.front().value, 3.0);
    EXPECT_EQ(joined(param(ep, "ad").caveats),
              "`.option scale` (" + folder.file("scale/main.sp") +
                  ":2) multiplies the value as written (3), here by its square: HSPICE's "
                  "effective value is 3e-12");
    EXPECT_EQ(value_of(param(ep, "m")), 2.0);
    EXPECT_TRUE(param(ep, "m").caveats.empty());
    const Resolved r = param_of(net, "r1", "r");
    EXPECT_TRUE(caveats_hold(r, "DTEMP 10") && caveats_hold(r, "= 1010 ")) << joined(r.caveats);
    EXPECT_TRUE(param_of(net, "r2", "r").caveats.empty());
    net = load_text(folder, "dup",
                    "* t\n.subckt inv a b\nr1 a b 1k\n.ends\n.subckt inv a b\nr1 a b "
                    "2k\n.ends\nx1 1 0 inv\n.end\n");
    ep = net.resolve_element("x1.r1").get();
    // the last definition (design.md decision "Duplicate subckt")
    EXPECT_EQ(value_of(param(ep, "r")), 2000.0) << "the last definition";
    EXPECT_TRUE(any_holds(ep.caveats, "more than once")) << joined(ep.caveats);
}
