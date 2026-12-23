#include "parse/analysis.h"

#include <algorithm>
#include <iterator>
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

// ---------------------------------------------------------------- sweeps

// `start stop step` in this order, each with or without its key. With the keys,
// in any order: `stop=1 start=0 step=0.1`.
bool read_steps(Cursor& c, std::vector<Value>& values) {
    constexpr string_view kKeys[] = {"start", "stop", "step"};
    constexpr std::size_t kCount = std::size(kKeys);
    Cursor at = c;
    std::vector<Value> found(kCount);
    for (std::size_t word = 0; word < kCount; ++word) {
        std::size_t place = word;
        KeyValue kv;
        if (read_key_value_word(at, kv)) {
            const string_view key = text_at(at, kv.key);
            place = 0;
            while (place < kCount && !equals_ignore_case(key, kKeys[place])) ++place;
            if (place == kCount) return false;
        } else if (!read_value_word(at, kv.value)) {
            return false;
        }
        if (found[place].is_set()) return false;
        found[place] = kv.value;
    }
    values = std::move(found);
    c = at;
    return true;
}

// `lin`, `dec`, `oct` or `poi`
bool read_type(Cursor& c, Sweep::Kind& kind) {
    if (read_keyword(c, "lin")) kind = Sweep::Kind::Lin;
    else if (read_keyword(c, "dec")) kind = Sweep::Kind::Dec;
    else if (read_keyword(c, "oct")) kind = Sweep::Kind::Oct;
    else if (read_keyword(c, "poi")) kind = Sweep::Kind::Points;
    else return false;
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

// The `key=value` words after `monte=` or `optimize=` whose key is one of `keys`
void read_params(Cursor& c, std::initializer_list<string_view> keys,
                 std::vector<KeyValue>& params) {
    for (;;) {
        Cursor at = c;
        KeyValue kv;
        if (!read_key_value_word(at, kv) || !is_one_of(text_at(at, kv.key), keys)) return;
        params.push_back(kv);
        c = at;
    }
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
        read_params(c, {"firstrun"}, s.params);
    } else if (read_keyed(c, "optimize", [&](Cursor& at) { return read_name(at, s.name); })) {
        s.kind = Sweep::Kind::Optimize;
        read_params(c, {"results", "model"}, s.params);
    } else if (!read_data_sweep(c, s) && !read_variable(c, s)) {
        return false;
    }
    sweep = std::move(s);
    return true;
}

// The outer loops. Each is after `sweep`, which a second variable of `.dc` and
// `optimize=` do not need.
void read_outer_sweeps(Cursor& c, Analysis& analysis) {
    for (;;) {
        Cursor at = c;
        const bool after_keyword = read_keyword(at, "sweep");
        Sweep sweep;
        if (!read_sweep(at, sweep)) return;
        const bool needs_keyword = analysis.kind != Analysis::Kind::Dc &&
                                   sweep.kind != Sweep::Kind::Optimize;
        if (needs_keyword && !after_keyword) return;
        analysis.sweeps.push_back(std::move(sweep));
        c = at;
    }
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
    read_outer_sweeps(c, dc);
    return true;
}

bool read_ac(Cursor& c, Analysis& ac) {
    Cursor at = c;
    Sweep frequencies;
    const bool has_points =
        read_type(at, frequencies.kind)
            ? read_typed_points(at, frequencies.kind, frequencies.values)
            : read_data_sweep(at, frequencies);
    if (!has_points) return false;
    c = at;
    ac.sweeps.push_back(std::move(frequencies));
    read_outer_sweeps(c, ac);
    return true;
}

// `step stop [step stop ...]` or `step= stop=`, and between them `start=`, `uic`
// and options; or `data=`
bool read_tran(Cursor& c, Analysis& tran) {
    Sweep data;
    if (read_data_sweep(c, data)) {
        tran.sweeps.push_back(std::move(data));
        read_outer_sweeps(c, tran);
        return true;
    }
    Value step;
    Value stop;
    for (;;) {
        Cursor at = c;
        KeyValue kv;
        Value value;
        if (read_keyword(at, "sweep")) break;
        if (read_keyword(at, "uic")) {
            tran.uic = true;
        } else if (read_key_value_word(at, kv)) {
            const string_view key = text_at(at, kv.key);
            if (equals_ignore_case(key, "step")) step = kv.value;
            else if (equals_ignore_case(key, "stop")) stop = kv.value;
            else if (is_one_of(key, {"start", "runlvl", "tempvec"})) tran.params.push_back(kv);
            else break;
        } else if (read_value_word(at, value)) {
            tran.values.push_back(value);
        } else {
            break;
        }
        c = at;
    }
    if (step.is_set() || stop.is_set()) {
        if (!step.is_set() || !stop.is_set() || !tran.values.empty()) return false;
        tran.values = {step, stop};
    }
    read_outer_sweeps(c, tran);
    const std::size_t count = tran.values.size();
    return count == 3 || (count >= 2 && count % 2 == 0);
}

} // namespace

bool is_analysis(string_view command) { return is_one_of(command, {"op", "dc", "ac", "tran"}); }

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
    } else {
        analysis.kind = Analysis::Kind::Tran;
        complete = read_tran(at, analysis);
    }
    read_trailing_delims(at); // optional: `(sweep k 1 3 1)`
    Cursor next;
    const bool ends = statement_ends(at, next);
    if (!ends || !complete) {
        return failure.at_place(messages::unread_analysis(command), ends ? at : next);
    }
    c = next;
    return true;
}

} // namespace spice
