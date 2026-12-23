// Lines of the elements with any number of nodes:
//     T1 in ref out ref [umod] z0=50 td=1n          an ideal line; `umod` is a U card
//     U1 in1 ... ref out1 ... ref umod l=1          a line with loss
//     W1 in1 ... ref out1 ... ref n=2 l=1 rlgcmodel=wmod    also with keys between the nodes
//     S1 n1 ... [ref] mname=smod                    S parameters
//     B1 n1 ... file='chip.ibs' model='out'         a buffer of an IBIS file
//     N1 n1 ...                                     a dummy device of the TMI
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
bool read_items(Cursor& c, bool words_after_keys, ListKey list, Multiport& e, Failure& failure) {
    for (;;) {
        Cursor at = c;
        KeyValue kv;
        Span word;
        if (!read_node_sep(at)) break;
        if (read_list(at, list, e.params)) {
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

} // namespace

bool read_multiport(Cursor& c, Multiport& e, Failure& failure) {
    const char letter = ascii_lower(text_at(c, e.name).front());
    const ListKey list = letter == 't' ? ListKey{"ic", 4} : ListKey{};
    if (!read_items(c, letter == 'w', list, e, failure)) return false;
    switch (letter) {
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
