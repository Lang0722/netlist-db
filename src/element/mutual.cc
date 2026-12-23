// K lines:
//     K1 L1 L2 0.9
//     K1 L1 L2 K=0.9
#include <utility>
#include <vector>

#include "element/families.h"
#include "element/shared.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

bool read_mutual_inductor(Cursor& c, MutualInductor& k, Failure& failure) {
    const Cursor after_name = c;
    auto inductor = [&](Span& name) {
        return read_after_sep(c, [&](Cursor& at) { return read_name(at, name); });
    };
    if (!inductor(k.l1) || !inductor(k.l2)) return failure.syntax(c);

    std::vector<Value> positional;
    read_args(c, {}, positional, k.params);

    // The last `K=` is the coupling, and none is a parameter
    std::vector<KeyValue> others;
    for (const KeyValue& param : k.params) {
        if (equals_ignore_case(text_at(c, param.key), "k")) {
            k.coupling = param.value;
        } else {
            others.push_back(param);
        }
    }
    const bool keyed = others.size() != k.params.size();
    k.params = std::move(others);
    // The coupling is given once: as `K=` or as one value
    if (keyed ? !positional.empty() : positional.size() != 1) return failure.syntax(after_name);
    if (!keyed) k.coupling = positional[0];
    return true;
}

} // namespace spice
