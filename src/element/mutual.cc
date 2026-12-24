// K lines:
//     K1 L1 L2 0.9              also K=0.9
//     K1 L1 L2 IDEAL            the coupling 1, also K=IDEAL
//     K1 L1 [L2 L3 ...] core    `core` is a card of the type CORE
#include <algorithm>
#include <vector>

#include "element/families.h"
#include "element/shared.h"
#include "scan/items.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

// `ideal` is a number, also with a parameter of this name (deck `k_ideal_param`)
Value coupling_of(const Cursor& c, const Value& value) {
    const bool is_ideal = !value.quoted() && equals_ignore_case(text_at(c, value.text()), "ideal");
    return is_ideal ? Value::number(1, value.text()) : value;
}

} // namespace

bool read_mutual_inductor(Cursor& c, MutualInductor& k, Failure& failure) {
    const Cursor after_name = c;
    Cursor before_last = c; // before the last name
    for (Cursor at = c;; c = at) {
        Span name;
        const bool good = read_after_sep(at, [&](Cursor& text) { return read_name(text, name); });
        if (!good || eq_follows(at)) break;
        k.inductors.push_back(name);
        before_last = c;
    }
    std::vector<Value> words;
    Cursor end = c;
    read_args(end, {}, words, k.params);
    if (words.empty() && find_key(c, k.params, "k") == nullptr && !k.inductors.empty()) {
        // the last name is not an inductor
        k.inductors.pop_back();
        k.params.clear();
        end = before_last;
        read_args(end, {}, words, k.params);
    }
    c = end;
    const auto is_coupling = [&](const KeyValue& kv) {
        return equals_ignore_case(text_at(c, kv.key), "k");
    };
    for (const KeyValue& kv : k.params) {
        if (is_coupling(kv)) k.key = coupling_of(c, kv.value); // the last one counts
    }
    k.params.erase(std::remove_if(k.params.begin(), k.params.end(), is_coupling), k.params.end());
    // The coupling is given once: as `K=` or as one word
    if (words.size() != (k.key.is_set() ? 0u : 1u)) return failure.syntax(after_name);
    if (!words.empty()) k.word = coupling_of(c, words[0]);
    const bool can_be_core = k.word.is_expr() && !k.word.quoted();
    if (k.inductors.size() == 2 || (can_be_core && !k.inductors.empty())) return true;
    return failure.set(messages::bad_inductors("a K", "a coupling is between two inductors"));
}

} // namespace spice
