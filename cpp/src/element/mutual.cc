// K lines: the two coupled inductors and the coupling, as a value or as
// the `K=` parameter.
//
//     K1 L1 L2 0.9
//     K1 L1 L2 K=0.9
#include "element/families.h"
#include "element/shared.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

bool read_mutual_inductor(const Cursor& line, Cursor& c, MutualInductor& k, Failure& failure) {
    const Cursor after_name = c;
    auto inductor = [&](Span& name) {
        return read_after_sep(c, [&](Cursor& at) { return read_name(at, name); });
    };
    if (!inductor(k.l1) || !inductor(k.l2)) return failure.syntax(c);

    std::vector<TextValue> positional;
    read_args(c, positional, k.params);

    // The first `K=` parameter is the coupling, not a parameter.
    bool keyed = false;
    for (std::size_t at = 0; at < k.params.size(); ++at) {
        if (!equals_ignore_case(text_at(line, k.params[at].key), "k")) continue;
        k.coupling = k.params[at].value;
        k.params.erase(k.params.begin() + static_cast<std::ptrdiff_t>(at));
        keyed = true;
        break;
    }
    // The coupling is given once: as `K=`, or as one value.
    if (keyed ? !positional.empty() : positional.size() != 1) return failure.syntax(after_name);
    if (!keyed) k.coupling = positional[0].value;
    return true;
}

} // namespace spice
