// M lines: 3 to 7 nodes, the model name (split_model.h), then values
// (`l w ad as pd ps nrd nrs`), `OFF` and `key=value` parameters mixed.
//     M1 d g s b nch l=1u w=2u
//     M1 d g s b nch 1u 2u            l and w by their place
//     M1 d g s e p b t soi w=1u       more than 4 nodes (BSIM-SOI)
//
// Each item after the model name takes a place: `n w=2u 1u 3u` has W=1u. A
// place a parameter takes holds an empty value in `positional`, so readers
// that know the models can choose among the values of one name.
// Only too few nodes are an error here: in `M1 d g s b nch pl pw` only the
// readers that know the models can tell `nch` and `pl` are not nodes.
// Rules measured on HSPICE: golden/NOTES.md, "Rules that the code now follows".
#include <string_view>
#include <vector>

#include "element/families.h"
#include "element/shared.h"
#include "element/split_model.h"
#include "scan/items.h"
#include "scan/separators.h"
#include "scan/values.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

constexpr string_view kElement = "a MOSFET";

// `(` and `)` only separate words here: `w=(2u + 3u)` is 2u. `l=(a>b)?1u:2u`
// is one value, which the element line then rejects, as HSPICE does.
bool read_mos_value(Cursor& c, Value& value) {
    if (!c.starts_with('(')) return read_group_value(c, value);
    if (read_conditional_value(c, value)) return true;
    Cursor at = c;
    if (!read_mos_sep(at) || !read_group_value(at, value)) return false;
    c = at;
    return true;
}

bool is_ic(const Cursor& line, Span key) { return equals_ignore_case(text_at(line, key), "ic"); }

// The value of `ic=` can be a list: `ic=1,2,3`
bool read_mos_key_value(const Cursor& line, Cursor& c, KeyValue& kv) {
    Cursor at = c;
    KeyValue item;
    if (!read_name(at, item.key)) return false;
    bool ic = is_ic(line, item.key);
    bool has_value = read_equal(at, [&](Cursor& value) {
        return ic ? read_assigned_value(value, item.value) : read_mos_value(value, item.value);
    });
    if (!has_value) return false;
    kv = item;
    c = at;
    return true;
}

struct MosItem {
    bool is_param = false;
    KeyValue param;
    TextValue value;
};

bool read_mos_item(const Cursor& line, Cursor& c, MosItem& item) {
    // `read_mos_sep` stops at a `+` only when it is a word: it takes a place
    // and gives no value, as in `l=1u (2u + 3u)`
    if (c.starts_with('+')) {
        Span word = span_at(c, 1);
        item.is_param = false;
        item.value = TextValue{word, Value::expr(word)};
        c.skip(1);
        return true;
    }
    if (read_mos_key_value(line, c, item.param)) {
        item.is_param = true;
        return true;
    }
    item.is_param = false;
    if (read_text_value(c, item.value)) return true;
    Span word;
    if (!read_name(c, word)) return false;
    item.value = TextValue{word, Value::expr(word)};
    return true;
}

void read_as_plain_word(const Cursor& line, Value& value) {
    if (!value.is_expr() || value.quoted()) return;
    double number = 0;
    Span text = value.text();
    if (plain_word(text_at(line, text), number)) value = Value::number(number, text);
}

// The values and parameters after the first parameter, each at its place
void read_mixed_args(const Cursor& line, Cursor& c, std::vector<TextValue>& positional,
                     std::vector<KeyValue>& params) {
    std::size_t place = positional.size();
    bool after_ic = false; // the values after `ic=` belong to it
    Cursor end = c;
    Cursor at = c;
    read_mos_sep(at); // optional before the first item
    for (;;) {
        const Cursor item_start = at;
        MosItem item;
        if (!read_mos_item(line, at, item)) break;
        if (item.is_param) {
            after_ic = is_ic(line, item.param.key);
            read_as_plain_word(line, item.param.value);
            params.push_back(item.param);
            ++place;
        } else if (!after_ic) {
            // The places parameters took hold an empty value
            Span hole = span_at(item_start, 0);
            positional.resize(place, TextValue{hole, Value::expr(hole)});
            read_as_plain_word(line, item.value.value);
            positional.push_back(item.value);
            ++place;
        }
        end = at;
        if (!read_mos_sep(at)) break;
    }
    read_trailing_delims(end); // optional
    c = end;
}

} // namespace

bool read_mosfet(const Cursor& line, Cursor& c, Mosfet& m, Failure& failure) {
    // The nodes, the model name and the values up to the first `key=`
    std::vector<Span> words;
    Cursor last_word_start = c;
    for (;;) {
        Cursor at = c;
        if (!read_mos_sep(at)) break;
        const Cursor word_start = at;
        Span word;
        if (!read_name(at, word)) break;
        words.push_back(word);
        last_word_start = word_start;
        c = at;
    }
    if (words.empty()) {
        read_mos_sep(c); // no word comes after it
        return failure.syntax(c);
    }
    // The last word is the first key when `=` comes after it
    Cursor after_words = c;
    skip_optional_sep(after_words);
    if (after_words.starts_with('=')) {
        words.pop_back();
        c = last_word_start;
    }

    ModelSplit split;
    if (!split_model(line, words, kElement, messages::kNoNames, 4, split, failure)) return false;
    m.positional = std::move(split.positional);
    if (!nothing_follows(c.rest)) read_mixed_args(line, c, m.positional, m.params);

    std::vector<Span>& nodes = split.nodes;
    if (nodes.size() < 3) {
        return failure.set(messages::node_count(kElement, "3 to 7", nodes.size()));
    }
    m.nd = nodes[0];
    m.ng = nodes[1];
    m.ns = nodes[2];
    if (nodes.size() > 3) m.nb = nodes[3];
    if (nodes.size() > 4) m.extra_nodes.assign(nodes.begin() + 4, nodes.end());
    m.model = split.model;
    return true;
}

} // namespace spice
