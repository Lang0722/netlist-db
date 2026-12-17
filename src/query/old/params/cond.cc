#include "query/old/params/cond.h"

#include <string_view>

#include "query/old/expr/parse.h"
#include "query/old/params/budget.h"
#include "query/old/params/resolver.h"
#include "text/chars.h"

namespace spice::query::old {

namespace {

using std::string_view;

// `text` without the quotes around it (`'p>0'`, `"p>0"`)
string_view unquoted(string_view text) {
    text = trim_end(trim_start(text));
    for (char quote : {'\'', '"'}) {
        if (text.size() < 2 || text.front() != quote || text.back() != quote) continue;
        string_view inner = text.substr(1, text.size() - 2);
        if (inner.find(quote) == string_view::npos) return inner;
    }
    return text;
}

// Whether the expression `text` names a parameter (or cannot be read)
bool names_a_parameter(string_view text) {
    Expr expr;
    ExprError error;
    return !parse_expr(text, expr, error) || !free_names(expr).empty();
}

Taken branch_taken(const IfBranch& branch, Resolver& top_level) {
    bool unknown = false;
    for (const IfCondition& condition : branch.conditions) {
        string_view text = unquoted(condition.text);
        if (branch.def != kRoot && names_a_parameter(text)) {
            unknown = true;
            continue;
        }
        Evaluated evaluated =
            top_level.eval_text(text, 0, {}, Statistical::Rejected, Text::body());
        if (!evaluated.value.ok) {
            unknown = true;
        } else if ((evaluated.value.number != 0) != condition.wanted) {
            return Taken::No;
        }
    }
    return unknown ? Taken::Unknown : Taken::Yes;
}

} // namespace

std::vector<Taken> branches_taken(const Database& db) {
    std::vector<Taken> taken(db.if_branches.size(), Taken::Unknown);
    if (taken.empty()) return taken;
    const bool done = on_big_stack([&] {
        Resolver top_level(db, {Scope{}});
        for (std::size_t b = 0; b < taken.size(); ++b) {
            taken[b] = branch_taken(db.if_branches[b], top_level);
        }
    });
    if (!done) taken.assign(taken.size(), Taken::Unknown);
    return taken;
}

} // namespace spice::query::old
