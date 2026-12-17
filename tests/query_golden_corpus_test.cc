// Every case of the golden corpus: the R value of every resistor and the
// values of every source equal HSPICE's.
#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "query_golden.h"

using namespace query_golden;
using std::string;

namespace {

// `text` has a line that holds `a` and `b`
bool line_holds(const string& text, const string& a, const string& b) {
    for (const string& line : lines_of(text)) {
        if (contains(line, a) && contains(line, b)) return true;
    }
    return false;
}

string shown_value(const Reply<ElementParams>& reply, std::string_view name) {
    if (!reply.ok) return "error: " + reply.error.message;
    if (!has_param(reply.answer, name)) return "no parameter";
    const Resolved r = param(reply.answer, name);
    return r.has_value ? std::to_string(r.value) : "unresolved: " + r.unresolved;
}

} // namespace

// The R value of every resolved resistor of every golden case equals the
// `.op` value (times the instance `m`: `.op` prints R/m). A case is skipped
// only when HSPICE rejects it (`extra.rejected`, with a NOTES.md line that
// says REJECTED), and a resistor only when its `.op` value is
// temperature-adjusted (`extra.skip_value_check`, with a NOTES.md line for
// the case).
TEST(GoldenCorpus, AllResistors) {
    const string notes = read_file(repo("golden/NOTES.md"));
    std::vector<string> failures;
    std::size_t loaded = 0, rejected = 0, checked = 0, skipped = 0;
    const std::vector<string> all = golden_cases();
    for (const string& name : all) {
        const string dir = repo("golden/cases/" + name);
        const Json exp = json_file(dir + "/expected.json");
        const Json& extra = exp["extra"];
        if (!extra["rejected"].is_null()) {
            EXPECT_TRUE(line_holds(notes, "`" + name + "`", "REJECTED"))
                << name << ": `extra.rejected` with no NOTES.md line that says REJECTED";
            ++rejected;
            continue;
        }
        EXPECT_EQ(exp["resistors"].type(), Json::Type::Array) << name;
        const std::vector<const Json*> resistors = exp["resistors"].array();
        std::vector<string> skip;
        for (const Json* s : extra["skip_value_check"].array()) {
            EXPECT_TRUE(s->string()) << name << ": a skipped path that is not a string";
            skip.push_back(s->string().value_or(""));
        }
        if (!skip.empty()) {
            EXPECT_TRUE(line_holds(notes, "`" + name + "`", "skip_value_check"))
                << name << ": `skip_value_check` with no NOTES.md line that gives the reason";
        }
        for (const string& s : skip) {
            EXPECT_TRUE(std::any_of(resistors.begin(), resistors.end(),
                                    [&](const Json* r) { return (*r)["path"].string() == s; }))
                << name << ": skipped path `" << s << "` is not a resistor of the case";
        }
        LoadError error;
        const Net net = try_load(options_for(dir + "/deck.sp"), error);
        if (!net.loaded()) {
            failures.push_back(name + ": load: " + error.message);
            continue;
        }
        ++loaded;
        for (const Json* r : resistors) {
            const string path = (*r)["path"].string().value_or("");
            EXPECT_TRUE((*r)["path"].string() && (*r)["value"].number()) << name;
            if (std::find(skip.begin(), skip.end(), path) != skip.end()) {
                ++skipped;
                continue;
            }
            const double want =
                (*r)["value"].number().value_or(0) * (*r)["m"].number().value_or(1.0);
            const Reply<ElementParams> got = net.resolve_element(path);
            if (got.ok && has_param(got.answer, "r") && param(got.answer, "r").has_value &&
                close_golden(param(got.answer, "r").value, want)) {
                ++checked;
            } else {
                failures.push_back(name + ": " + path + ": want " + std::to_string(want) +
                                   ", got " + shown_value(got, "r"));
            }
        }
    }
    EXPECT_TRUE(failures.empty()) << failures.size() << " mismatches:\n" << joined(failures, "\n");
    EXPECT_EQ(loaded + rejected, all.size()) << "every case dir is covered";
    // 738 after the 8b-G probes; new cases only add to it
    EXPECT_GE(checked, 738u) << "only " << checked << " resistors checked";
    EXPECT_EQ(skipped, 20u)
        << "only the temperature-adjusted res_tc_positional r1-r4, rcl_param_tc r1, r3, "
           "rcl_tc_kw_after r4, r5, rcl_kw_after_more r7-r9 and tc_tnom_dtemp r1-r5, the output "
           "variables of rcl_output_var r1, r2 and the `.prot` names of prot_param r1, r2 are "
           "skipped";
}

// The `dc`, `ac` and `acphase` of every source in `extra.sources` equal
// HSPICE's (`op_value` where `.op` differs from `.option list`): with no DC
// value, a function gives its value at t=0 (golden `src_fn_nodc`,
// `src_sin_t0`, `pwl_*`), and an AC magnitude with no phase gives phase 0
// (`src_ac_default_phase`).
TEST(GoldenCorpus, Sources) {
    std::vector<string> failures;
    std::size_t checked = 0;
    for (const string& name : golden_cases()) {
        const string dir = repo("golden/cases/" + name);
        const Json exp = json_file(dir + "/expected.json");
        const Json& extra = exp["extra"];
        if (extra["sources"].type() != Json::Type::Object) continue;
        if (!extra["rejected"].is_null()) continue;
        const Net net = load(dir + "/deck.sp");
        for (const auto& entry : extra["sources"].object()) {
            const string& source = entry.first;
            const Json& s = entry.second;
            const Reply<ElementParams> ep = net.resolve_element(source);
            if (!ep.ok) {
                failures.push_back(name + ": " + source + ": " + ep.error.message);
                continue;
            }
            auto check = [&](const string& key, double want) {
                const bool has = has_param(ep.answer, key) && param(ep.answer, key).has_value;
                const double got = has ? param(ep.answer, key).value : 0;
                if (has && (close_golden(got, want) || got == want)) {
                    ++checked;
                } else {
                    failures.push_back(name + ": " + source + "." + key + ": want " +
                                       std::to_string(want) + ", got " + shown_value(ep, key));
                }
            };
            const std::optional<double> dc =
                s["op_value"].number() ? s["op_value"].number() : s["dc"].number();
            EXPECT_TRUE(dc) << name << ": " << source << ": no DC value";
            check("dc", dc.value_or(0));
            if (const std::optional<double> m = s["ac_mag"].number()) check("ac", *m);
            if (const std::optional<double> p = s["ac_phase"].number()) check("acphase", *p);
        }
    }
    EXPECT_TRUE(failures.empty()) << joined(failures, "\n");
    EXPECT_GE(checked, 40u) << "only " << checked << " source values checked";
}
