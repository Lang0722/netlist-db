#include "parse/analysis.h"

#include <utility>

#include "messages.h"
#include "scan/items.h"
#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/values.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// ----------------------------------------------------------------- words

// What `read` reads, after spaces, a `+` line, `(`, `)` or `,`: decks have
// `(sweep k 1 3 1)` and `poi 3 (1,2,3)`
template <class Reader>
bool read_word(Cursor& c, Reader read) {
    Cursor at = c;
    if (!read_node_sep(at) || !read(at)) return false;
    c = at;
    return true;
}

bool read_keyword(Cursor& c, string_view keyword) {
    return read_word(c, [&](Cursor& at) {
        Span word;
        return read_name(at, word) && equals_ignore_case(text_at(at, word), keyword);
    });
}

bool read_value_word(Cursor& c, Value& value) {
    return read_word(c, [&](Cursor& at) { return read_value(at, value); });
}

bool read_key_value_word(Cursor& c, KeyValue& kv) {
    return read_word(c, [&](Cursor& at) { return read_key_value(at, kv); });
}

// `key=` and what `read` reads
template <class Reader>
bool read_keyed(Cursor& c, string_view key, Reader read) {
    return read_word(c, [&](Cursor& at) {
        Span word;
        return read_key(at, word) && equals_ignore_case(text_at(at, word), key) &&
               read_equal(at, read);
    });
}

// The `key=value` words whose key is one of `keys`; no keys: any key
void read_params(Cursor& c, std::initializer_list<string_view> keys,
                 std::vector<KeyValue>& params) {
    for (;;) {
        Cursor at = c;
        KeyValue kv;
        if (!read_key_value_word(at, kv)) return;
        if (keys.size() > 0 && !is_one_of(text_at(at, kv.key), keys)) return;
        params.push_back(kv);
        c = at;
    }
}

// The values of the `key=value` words with a key of `keys`. HSPICE takes them by their
// places, whatever the key: `stop=2 step=0.5 start=1` is `2 0.5 1` (deck `dc_keys_order`).
std::vector<Value> read_keyed_numbers(Cursor& c, std::initializer_list<string_view> keys) {
    std::vector<KeyValue> params;
    read_params(c, keys, params);
    std::vector<Value> numbers;
    for (const KeyValue& kv : params) numbers.push_back(kv.value);
    return numbers;
}

// ---------------------------------------------------------------- sweeps

// `start stop step`: all three with a key, or none
bool read_steps(Cursor& c, std::vector<Value>& values) {
    constexpr std::size_t kCount = 3;
    Cursor at = c;
    std::vector<Value> found = read_keyed_numbers(at, {"start", "stop", "step"});
    if (found.empty()) {
        Value value;
        while (found.size() < kCount && read_value_word(at, value)) found.push_back(value);
    }
    if (found.size() != kCount) return false;
    values = std::move(found);
    c = at;
    return true;
}

// `lin`, `dec`, `oct` or `poi`
bool read_type(Cursor& c, Sweep::Kind& kind) {
    if (read_keyword(c, "lin"))
        kind = Sweep::Kind::Lin;
    else if (read_keyword(c, "dec"))
        kind = Sweep::Kind::Dec;
    else if (read_keyword(c, "oct"))
        kind = Sweep::Kind::Oct;
    else if (read_keyword(c, "poi"))
        kind = Sweep::Kind::Points;
    else
        return false;
    return true;
}

// After the type `kind`: `np start stop`, or for `poi` `np p1 p2 ...`
bool read_typed_points(Cursor& c, Sweep::Kind kind, std::vector<Value>& values) {
    Cursor at = c;
    std::size_t count = 3;
    if (kind == Sweep::Kind::Points &&
        !read_word(at, [&](Cursor& np) { return read_integer(np, count); })) {
        return false;
    }
    std::vector<Value> found;
    Value value;
    while (found.size() < count && read_value_word(at, value)) found.push_back(value);
    if (found.empty() || found.size() < count) return false;
    values = std::move(found);
    c = at;
    return true;
}

bool read_run(Cursor& c, Value& run) {
    const Cursor start = c;
    std::size_t number = 0;
    if (!read_integer(c, number)) return false;
    run = Value::number(static_cast<double>(number), span_between(start, c));
    return true;
}

// `list(1:3 7)` or `list 7`: the first and the last run of each range
bool read_run_list(Cursor& c, std::vector<Value>& runs) {
    Cursor at = c;
    Span word;
    if (!read_key(at, word) || !equals_ignore_case(text_at(at, word), "list")) return false;
    std::vector<Value> found;
    Value first;
    while (read_word(at, [&](Cursor& number) { return read_run(number, first); })) {
        Value last = first;
        if (at.eat(':') && !read_run(at, last)) return false;
        found.push_back(first);
        found.push_back(last);
    }
    if (found.empty()) return false;
    runs = std::move(found);
    c = at;
    return true;
}

// `data=name`
bool read_data_sweep(Cursor& c, Sweep& sweep) {
    if (!read_keyed(c, "data", [&](Cursor& at) { return read_name(at, sweep.name); })) return false;
    sweep.kind = Sweep::Kind::Data;
    return true;
}

// A parameter, a source or `temp`, with its values
bool read_variable(Cursor& c, Sweep& sweep) {
    Cursor at = c;
    auto read_swept_name = [&](Cursor& word) {
        return !is_ascii_digit(word.peek()) && read_name(word, sweep.name);
    };
    if (!read_word(at, read_swept_name)) return false;
    const bool has_points = read_type(at, sweep.kind)
                                ? read_typed_points(at, sweep.kind, sweep.values)
                                : read_steps(at, sweep.values);
    if (!has_points) return false;
    c = at;
    return true;
}

// A variable, or `data=`, `monte=` or `optimize=`
bool read_sweep(Cursor& c, Sweep& sweep) {
    Sweep s;
    Value count;
    if (read_keyed(c, "monte", [&](Cursor& at) { return read_run_list(at, s.values); })) {
        s.kind = Sweep::Kind::Runs;
    } else if (read_keyed(c, "monte", [&](Cursor& at) { return read_value(at, count); })) {
        s.kind = Sweep::Kind::Monte;
        s.values.push_back(count);
        read_params(c, {}, s.params); // HSPICE ignores one that it does not know
    } else if (read_keyed(c, "optimize", [&](Cursor& at) { return read_name(at, s.name); })) {
        s.kind = Sweep::Kind::Optimize;
        read_params(c, {"results", "model"}, s.params);
    } else if (!read_data_sweep(c, s) && !read_variable(c, s)) {
        return false;
    }
    sweep = std::move(s);
    return true;
}

// The one outer loop. It is after `sweep`, which a second variable of `.dc` and
// `optimize=` do not need.
void read_outer_sweep(Cursor& c, Analysis& analysis) {
    Cursor at = c;
    const bool after_keyword = read_keyword(at, "sweep");
    Sweep sweep;
    if (!read_sweep(at, sweep)) return;
    const bool needs_keyword =
        analysis.kind != Analysis::Kind::Dc && sweep.kind != Sweep::Kind::Optimize;
    if (needs_keyword && !after_keyword) return;
    analysis.sweeps.push_back(std::move(sweep));
    c = at;
}

// -------------------------------------------------------------- analyses
//
// Each reader moves `c` over the words that it knows, and returns whether they
// make the analysis complete.

// `format time format time ... [interpolation]`. The first letters of a format are
// enough (`cur`).
bool read_op(Cursor& c, Analysis& op) {
    auto read_format = [](Cursor& at) {
        Span word;
        if (!read_key(at, word)) return false;
        for (string_view format :
             {"all", "brief", "current", "debug", "none", "voltage", "interpolation"}) {
            if (starts_with_ignore_case(format, text_at(at, word))) return true;
        }
        return false;
    };
    for (;;) {
        Value time;
        if (read_word(c, read_format)) continue;
        if (!read_value_word(c, time)) return true;
        op.values.push_back(time);
    }
}

bool read_dc(Cursor& c, Analysis& dc) {
    Sweep first;
    if (!read_sweep(c, first)) return false;
    dc.sweeps.push_back(std::move(first));
    read_outer_sweep(c, dc);
    return true;
}

bool read_ac(Cursor& c, Analysis& ac) {
    Cursor at = c;
    Sweep frequencies;
    const bool has_points = read_type(at, frequencies.kind)
                                ? read_typed_points(at, frequencies.kind, frequencies.values)
                                : read_data_sweep(at, frequencies);
    if (!has_points) return false;
    c = at;
    ac.sweeps.push_back(std::move(frequencies));
    read_outer_sweep(c, ac);
    return true;
}

// A number of a `.tran` line, which is no `uic`, no `sweep` and no `key=`
bool read_tran_number(Cursor& c, Value& number) {
    Cursor at = c;
    KeyValue kv;
    if (read_keyword(at, "uic") || read_keyword(at, "sweep") || read_key_value_word(at, kv)) {
        return false;
    }
    return read_value_word(c, number);
}

// Whether the value has pairs: `(t1 x1 t2 x2 ...)`
bool has_pairs(const Cursor& c, const Value& value) {
    const Span text = value.written();
    Cursor in{c.text.substr(0, text.start + text.len), text.start, text.line};
    std::size_t count = 0;
    for (Value word; read_value_word(in, word);) ++count;
    return count > 0 && count % 2 == 0;
}

// `step stop [step stop ...]`, all with a key or none; then other keys, `uic` and the
// sweep, in this order. Or `data=`, and the sweep.
bool read_tran(Cursor& c, Analysis& tran) {
    Sweep data;
    if (read_data_sweep(c, data)) {
        tran.sweeps.push_back(std::move(data));
        read_outer_sweep(c, tran);
        return true;
    }
    tran.values = read_keyed_numbers(c, {"step", "stop"});
    if (tran.values.empty()) {
        Value number;
        while (read_tran_number(c, number)) tran.values.push_back(number);
    }
    tran.uic = read_keyword(c, "uic");
    KeyValue kv;
    for (Cursor at = c; !tran.uic && read_key_value_word(at, kv); at = c) {
        // (decks `tran_runlvl`, `tran_runlvl_one`)
        const bool needs_pairs = is_one_of(text_at(at, kv.key), {"runlvl", "tempvec"});
        if (needs_pairs && !has_pairs(at, kv.value)) return false;
        c = at;
        tran.params.push_back(kv);
        tran.uic = read_keyword(c, "uic");
    }
    read_outer_sweep(c, tran);
    return tran.values.size() >= 2;
}

// `t1 t2 ...`, with or without a `=` before them
bool read_temp(Cursor& c, Analysis& temp) {
    auto read_temperature = [&](Cursor& at) {
        Value value;
        // HSPICE stops at a group here: `(50 75)` (deck `temp_parens_two`)
        if (!read_value(at, value)) return false;
        const bool has_group = text_at(at, value.text()).find('(') != string_view::npos;
        if (has_group && !value.quoted()) return false;
        temp.values.push_back(value);
        return true;
    };
    if (!read_equal(c, read_temperature)) {
        Cursor at = c;
        if (!read_list_sep(at) || !read_temperature(at)) return false;
        c = at;
    }
    for (Cursor at = c; read_list_sep(at) && read_temperature(at);) c = at;
    return true;
}

} // namespace

bool is_analysis(string_view command) {
    return is_one_of(command, {"op", "dc", "ac", "tran", "temp"});
}

bool read_analysis(Cursor& c, string_view command, Analysis& analysis, Failure& failure) {
    Cursor at = c;
    bool complete = false;
    if (command == "op") {
        analysis.kind = Analysis::Kind::Op;
        complete = read_op(at, analysis);
    } else if (command == "dc") {
        analysis.kind = Analysis::Kind::Dc;
        complete = read_dc(at, analysis);
    } else if (command == "ac") {
        analysis.kind = Analysis::Kind::Ac;
        complete = read_ac(at, analysis);
    } else if (command == "temp") {
        analysis.kind = Analysis::Kind::Temp;
        complete = read_temp(at, analysis);
    } else {
        analysis.kind = Analysis::Kind::Tran;
        complete = read_tran(at, analysis);
    }
    if (complete) read_trailing_delims(at); // optional: `(sweep k 1 3 1)`
    Cursor next;
    const bool ends = statement_ends(at, next);
    if (!ends || !complete) {
        return failure.at_place(messages::unread_analysis(command), ends ? at : next);
    }
    c = next;
    return true;
}

} // namespace spice
