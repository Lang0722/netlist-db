#include "query/rejects.h"

#include "query/show.h"
#include "query/text.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// The number that `text` is: a sign, then one number
bool signed_number(string_view text, double& value) {
    text = trim_end(trim_start(text));
    double sign = 1;
    if (!text.empty() && (text[0] == '-' || text[0] == '+')) {
        if (text[0] == '-') sign = -1;
        text.remove_prefix(1);
    }
    if (!whole_number(text, value)) return false;
    value *= sign;
    return true;
}

} // namespace

bool m_not_positive(const Database& db, const Element& e, View<ParamDef> params, Sym m,
                    string& text) {
    if (e.kind == ElemKind::Vsource || e.kind == ElemKind::Isource || e.kind == ElemKind::Other) {
        return false;
    }
    for (const ParamDef& p : params) {
        if (p.name != m) continue;
        string written = p.has_text ? span_text(db, p.text) : string();
        double value = p.num;
        if (!p.has_num && !(p.has_text && signed_number(written, value))) return false;
        if (!(value <= 0)) return false;
        text = p.has_text ? std::move(written) : plain_text(value);
        return true;
    }
    return false;
}

} // namespace spice::query
