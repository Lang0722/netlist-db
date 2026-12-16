// M lines: 3 to 7 nodes, the model name, then values, `OFF` and
// `key=value` parameters in the order of the line.
//
//     M1 d g s b nch l=1u w=2u
//     M1 d g s b nch 1u 2u            l and w by their place
//     M1 d g s e p b t soi w=1u       more than 4 nodes (BSIM-SOI)
//
// The numbers after the model name are `l w ad as pd ps nrd nrs`, in that
// order. See split_model.h for how the model name is found.
//
// Values, `OFF` and `key=value` parameters can mix after the model name,
// and each takes a place: `M1 d g 0 0 n w=2u 1u 3u` has W=1u, because
// `w=2u` takes the place of L and `1u` is at the place of W. A place that
// a parameter takes holds an empty value in `positional`. This keeps the
// order of the line for the readers of the tree, which choose among the
// values of one name. The parser cannot choose, because it does not know
// the models.
//
// `(`, `)` and `,` separate the values, also after `key=`: `w=(2u + 3u)`
// has W=2u, and `w=(2u+3u)` has W=5u, because a space ends a word. A comma
// ends the value of a parameter (`l=1u,3u` has W=3u), but not of `ic=`.
// A lone `+` takes a place and gives no value.
//
// Only too few nodes are an error here: in `M1 d g s b nch pl pw` the
// parser has `nch` and `pl` in the place of nodes, and the readers that
// know the models count the nodes.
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

// The value after `key=`. `(` and `)` only separate words here, so the
// value is the first word in them: `w=(2u + 3u)` is 2u. A conditional
// value whose condition is in parentheses is one value, `l=(a>b)?1u:2u`,
// which the element line then rejects, as HSPICE does.
bool read_mos_value(Cursor& c, Value& value) {
    if (!c.starts_with('(')) return read_group_value(c, value);
    if (read_conditional_value(c, value)) return true;
    Cursor at = c;
    if (!read_mos_sep(at) || !read_group_value(at, value)) return false;
    c = at;
    return true;
}

bool is_ic(const Cursor& line, Span key) { return equals_ignore_case(text_at(line, key), "ic"); }

// `key=value`. The value of `ic=` can be a list: `ic=1,2,3`.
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

// One item after the model name: a parameter or a value
struct MosItem {
    bool is_param = false;
    KeyValue param;
    TextValue value;
};

bool read_mos_item(const Cursor& line, Cursor& c, MosItem& item) {
    // A `+` here is a word: `read_mos_sep` stops at a `+` only then. It
    // takes a place and gives no value, as in `l=1u (2u + 3u)`.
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

// A value without quotes that reads as one number becomes that number
// (see `plain_word`).
void read_as_plain_word(const Cursor& line, Value& value) {
    if (!value.is_expr() || is_quoted(line, value.as_expr())) return;
    double number = 0;
    if (plain_word(text_at(line, value.as_expr()), number)) value = Value::number(number);
}

// The rest of a MOSFET line after the words before the first parameter:
// values and parameters, each at its place.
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
            // The places that parameters took hold an empty value.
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
    // The words up to the first `key=`: the nodes, the model name and the
    // values after it.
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
        read_mos_sep(c); // (no word comes after it)
        return failure.syntax(c);
    }
    // The last word is the first key when `=` comes after it.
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
