// Lines of the elements with any number of nodes:
//     T1 in ref out ref [umod] z0=50 td=1n          an ideal line; `umod` is a U card
//     U1 in1 ... ref out1 ... ref umod l=1          a line with loss
//     W1 in1 ... ref out1 ... ref n=2 l=1 rlgcmodel=wmod    also with keys between the nodes
//     S1 n1 ... [ref] mname=smod                    S parameters
//     B1 n1 ... file='chip.ibs' model='out'         a buffer of an IBIS file
//     N1 n1 ...                                     a dummy device of the TMI
//     L1 a 0 b 0 reluctance=(1,1,1e9, 2,2,1e9)      inductors with a matrix, also in a file:
//                                                   L1 a 0 b 0 reluctance file='l.dat'
//     L1 a 0 b 0 transformer_nt=(1,2)               an ideal transformer
#include <algorithm>
#include <initializer_list>
#include <string>

#include "element/families.h"
#include "element/shared.h"
#include "scan/items.h"
#include "scan/separators.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// Words and `key=value` items, up to the end of the line. Only a W line has words after a
// key (decks `w_forms`, `sline_words_after`, `tline_words_after`).
bool read_items(Cursor& c, bool words_after_keys, std::initializer_list<ListKey> lists,
                Multiport& e, Failure& failure) {
    for (;;) {
        Cursor at = c;
        KeyValue kv;
        Span word;
        if (!read_node_sep(at)) break;
        if (std::any_of(lists.begin(), lists.end(),
                        [&](ListKey list) { return read_list(at, list, e.params); })) {
            c = at;
            continue;
        }
        if (read_key_value(at, kv)) {
            e.params.push_back(kv);
        } else if ((words_after_keys || e.params.empty()) && read_name(at, word) &&
                   !eq_follows(at)) {
            e.nodes.push_back(word);
        } else {
            break;
        }
        c = at;
    }
    read_trailing_delims(c);
    return !e.nodes.empty() || failure.syntax(c);
}

const KeyValue* find_key(const Cursor& c, const Multiport& e, string_view name) {
    for (const KeyValue& kv : e.params) {
        if (equals_ignore_case(text_at(c, kv.key), name)) return &kv;
    }
    return nullptr;
}

bool needs(const Cursor& c, const Multiport& e, string_view element, string_view key,
           Failure& failure) {
    return find_key(c, e, key) != nullptr || failure.set(messages::missing_key(element, key));
}

// The last word is the model name
void take_model_word(Multiport& e) {
    e.model = e.nodes.back();
    e.nodes.pop_back();
}

// The value of `name=`, when it can be the name of a card (`mname=str(s)` cannot)
void take_model_key(const Cursor& c, string_view name, Multiport& e) {
    for (std::size_t k = 0; k < e.params.size(); ++k) {
        const KeyValue& kv = e.params[k];
        if (!equals_ignore_case(text_at(c, kv.key), name)) continue;
        if (!is_name_word(text_at(c, kv.value.text()))) return;
        e.model_key = kv.key;
        e.model = kv.value.text();
        e.params.erase(e.params.begin() + static_cast<std::ptrdiff_t>(k));
        return;
    }
}

// (decks `tline_*`)
bool check_t(const Cursor& c, Multiport& t, Failure& failure) {
    if (t.nodes.size() == 5) take_model_word(t);
    if (t.nodes.size() != 4) {
        return failure.set(messages::node_count("a T line", "4", t.nodes.size()));
    }
    if (t.model.len > 0) return true;
    return needs(c, t, "a T line with no model", "z0", failure) &&
           (find_key(c, t, "td") != nullptr || find_key(c, t, "f") != nullptr ||
            failure.set(messages::missing_key("a T line with no model", "td` or `f")));
}

// (decks `uline_*`; the elaborator compares the nodes with those of the card)
bool check_u(const Cursor& c, Multiport& u, Failure& failure) {
    if (u.nodes.size() < 5) {
        return failure.set(messages::node_count("a U line with a model name", "4 or more",
                                                u.nodes.size() - 1));
    }
    take_model_word(u);
    return needs(c, u, "a U line", "l", failure);
}

// (decks `wline_*`)
bool check_w(const Cursor& c, Multiport& w, Failure& failure) {
    std::size_t models = find_key(c, w, "rlgcfile") != nullptr ? 1 : 0;
    for (const char* key : {"rlgcmodel", "umodel", "fsmodel", "tablemodel", "smodel"}) {
        if (find_key(c, w, key) == nullptr) continue;
        ++models;
        take_model_key(c, key, w);
    }
    if (models != 1) {
        return failure.set(messages::missing_key(
            "a W line", "rlgcmodel`, `umodel`, `fsmodel`, `tablemodel`, `smodel` or `rlgcfile"));
    }
    const KeyValue* n = find_key(c, w, "n");
    if (n == nullptr || !n->value.is_number() || !(n->value.as_number() >= 1)) {
        return failure.set(messages::missing_key("a W line", "n=<number of signal lines>"));
    }
    const double want = 2 * (n->value.as_number() + 1);
    if (static_cast<double>(w.nodes.size()) == want) return true;
    return failure.set(messages::node_count("a W line with this `n`",
                                            std::to_string(static_cast<std::size_t>(want)),
                                            w.nodes.size()));
}

constexpr string_view kReluctance = "reluctance", kTurns = "transformer_nt";

// (decks `l_reluctance*`, `l_nt_*`)
bool check_l(const Cursor& c, Multiport& l, Failure& failure) {
    // The keyword before `file=` is no node
    const bool has_file = equals_ignore_case(text_at(c, l.nodes.back()), kReluctance);
    if (has_file) l.nodes.pop_back();
    if (l.nodes.empty() || l.nodes.size() % 2 != 0) {
        return failure.set(messages::node_count("an L line with this key", "two for each inductor",
                                                l.nodes.size()));
    }
    if (has_file) return needs(c, l, "an L line with this word", "file", failure);
    const auto bad = [&](string_view what) {
        return failure.set(messages::bad_inductors("an L", what));
    };
    const std::size_t inductors = l.nodes.size() / 2;
    std::vector<Value> numbers;
    for (const KeyValue& kv : l.params) {
        const string_view key = text_at(c, kv.key);
        if (is_one_of(key, {kReluctance, kTurns})) numbers.push_back(kv.value);
    }
    if (find_key(c, l, kTurns) != nullptr) {
        return numbers.size() == inductors || bad("it needs one ratio for each two nodes");
    }
    if (numbers.size() % 3 != 0) return bad("its matrix needs a row, a column and a value each");
    for (std::size_t k = 0; k < numbers.size(); ++k) {
        if (k % 3 == 2 || !numbers[k].is_number()) continue;
        const double place = numbers[k].as_number();
        if (!(place >= 1 && place <= static_cast<double>(inductors))) {
            return bad("a row or column of its matrix is not one of its inductors");
        }
    }
    return true;
}

} // namespace

bool has_more_inductors(Cursor c) {
    Span word;
    while (read_node_sep(c) && read_name(c, word)) {
        if (is_one_of(text_at(c, word), {kReluctance, kTurns})) return true;
        if (eq_follows(c)) return false;
    }
    return false;
}

bool read_multiport(Cursor& c, Multiport& e, Failure& failure) {
    const char letter = ascii_lower(text_at(c, e.name).front());
    const bool good = letter == 't'   ? read_items(c, false, {{"ic", 4}}, e, failure)
                      : letter == 'l' ? read_items(c, false,
                                                   {{kReluctance, kNoLimit}, {kTurns, kNoLimit}},
                                                   e, failure)
                                      : read_items(c, letter == 'w', {}, e, failure);
    if (!good) return false;
    switch (letter) {
    case 'l': return check_l(c, e, failure);
    case 't': return check_t(c, e, failure);
    case 'u': return check_u(c, e, failure);
    case 'w': return check_w(c, e, failure);
    case 'b': return needs(c, e, "a B line", "file", failure);
    case 's':
        // (decks `sline_*`)
        if (!needs(c, e, "an S line", find_key(c, e, "fqmodel") ? "fqmodel" : "mname", failure)) {
            return false;
        }
        take_model_key(c, "mname", e);
        return true;
    default: return true;
    }
}

} // namespace spice
