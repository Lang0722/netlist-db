#include "parse/records.h"

#include "command_names.h"
#include "scan/items.h"
#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/values.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// ------------------------------------------------------------------ model

struct ModelTypeName {
    string_view name;
    ModelType type;
};

constexpr ModelTypeName kModelTypes[] = {
    {"amp", ModelType::Amp},   {"c", ModelType::C},       {"core", ModelType::Core},
    {"d", ModelType::D},       {"l", ModelType::L},       {"njf", ModelType::Njf},
    {"nmos", ModelType::Nmos}, {"npn", ModelType::Npn},   {"opt", ModelType::Opt},
    {"pjf", ModelType::Pjf},   {"pmos", ModelType::Pmos}, {"pnp", ModelType::Pnp},
    {"r", ModelType::R},       {"u", ModelType::U},       {"w", ModelType::W},
    {"s", ModelType::S},
};

ModelType model_type_of(string_view word) {
    for (const ModelTypeName& known : kModelTypes) {
        if (equals_ignore_case(word, known.name)) return known.type;
    }
    return ModelType::Unknown;
}

// ------------------------------------------------------------------- data

// A separator of a `.data` block
using DataSep = bool (*)(Cursor&);

// Between the items of a `.data` block that ends with `.enddata`: white
// space, comments and line breaks. Its rows do not need a `+` at their
// start (HSPICE reads them up to `.enddata`).
bool read_enddata_sep(Cursor& c) {
    string_view s = c.rest;
    std::size_t at = 0;
    bool line_start = false;
    while (at < s.size()) {
        char ch = s[at];
        if (is_space(ch)) {
            ++at;
        } else if (ch == '\n') {
            ++at;
            line_start = true;
        } else if (ch == '+' && line_start) {
            ++at;
            line_start = false;
        } else if (ch == '*' || ch == '$') {
            at += line_len(s.substr(at));
        } else {
            break;
        }
    }
    if (at == 0) return false;
    c.skip_lines(at);
    return true;
}

// Whether `.enddata` closes the `.data` block that `text` follows: whether
// the first line that is a `.data` or an `.enddata` (after spaces, tabs
// and `+`) is the `.enddata`. `.daa` counts as a `.data` here
// (docs/KNOWN_ISSUES.md, item 4), though it is no short form of it (see
// `canonical_command`).
bool has_enddata(string_view text) {
    while (!text.empty()) {
        string_view line = take_line(text);
        std::size_t at = line.find_first_not_of(" \t+");
        if (at == kNotFound || line[at] != '.') continue;
        string_view word = line.substr(at + 1);
        word = word.substr(0, key_run_len(word));
        if (is_one_of(word, {"endd", "endda", "enddat", "enddata"})) return true;
        if (is_one_of(word, {"da", "dat", "daa", "data"})) return false;
    }
    return false;
}

// `.enddata`, or one of its short forms
bool read_enddata(Cursor& c) {
    Cursor at = c;
    Span word;
    if (!at.eat('.') || !read_key(at, word)) return false;
    if (command_of(text_at(c, word)) != "enddata") return false;
    c = at;
    return true;
}

// A separator and a name
bool read_sep_name(Cursor& c, DataSep sep, Span& name) {
    Cursor at = c;
    if (!sep(at) || !read_name(at, name)) return false;
    c = at;
    return true;
}

// `FILE='path'` or `OUT='path'` (`key`), after a separator
bool read_data_path(Cursor& c, DataSep sep, string_view key, Span& path) {
    Cursor at = c;
    Span name;
    if (!read_sep_name(at, sep, name) || !equals_ignore_case(text_at(c, name), key)) return false;
    if (!read_equal(at, [&](Cursor& value) { return read_path(value, path); })) return false;
    c = at;
    return true;
}

// `pname=column`, after a separator: not `FILE=` or `OUT=`
bool read_data_column(Cursor& c, DataSep sep, std::pair<Span, std::size_t>& column) {
    Cursor at = c;
    Span name;
    if (!read_sep_name(at, sep, name)) return false;
    string_view text = text_at(c, name);
    if (equals_ignore_case(text, "file") || equals_ignore_case(text, "out")) return false;
    std::size_t number = 0;
    if (!read_equal(at, [&](Cursor& value) { return read_integer(value, number); })) return false;
    column = {name, number};
    c = at;
    return true;
}

// The `FILE=` items of a `.data MER` or `.data LAM` block, each with its
// column numbers, and its `OUT=` item, up to `.enddata`
bool read_data_files(Cursor& c, DataSep sep, Data& data) {
    Cursor at = c;
    for (;;) {
        Cursor item = at;
        DataFile file;
        if (!read_data_path(item, sep, "file", file.file)) break;
        std::pair<Span, std::size_t> column;
        while (read_data_column(item, sep, column)) file.columns.push_back(column);
        if (file.columns.empty()) break;
        data.files.push_back(std::move(file));
        at = item;
    }
    if (data.files.empty()) return false;
    Span out;
    if (read_data_path(at, sep, "out", out)) data.out = out;
    if (!sep(at) || !read_enddata(at)) return false;
    c = at;
    return true;
}

// The rows of a `.data` block written in the netlist, at `c` after its
// first parameter name: the other parameter names, up to the first number
// (or `DATAFORM`, after which the values are expressions), then the
// values, up to `.enddata`. Never fails.
void read_inline_data(Cursor& c, DataSep sep, Data& data) {
    Cursor end = c;
    bool dataform = false;
    for (;;) {
        Cursor at = end;
        if (!sep(at)) break;
        double number = 0;
        Cursor number_end = at;
        if (at.starts_with('.') || read_number(number_end, number)) break;
        Span name;
        if (!read_name(at, name)) break;
        end = at;
        if (equals_ignore_case(text_at(c, name), "dataform")) {
            dataform = true;
            break;
        }
        data.params.push_back(name);
    }
    data.kind = dataform ? Data::Kind::Expressions : Data::Kind::Numbers;
    for (;;) {
        Cursor at = end;
        if (!sep(at)) break;
        if (read_enddata(at)) {
            end = at;
            break;
        }
        if (dataform) {
            Value value;
            if (!read_value(at, value)) break;
            data.expressions.push_back(value);
        } else {
            double number = 0;
            if (!read_number(at, number)) break;
            data.numbers.push_back(number);
        }
        end = at;
    }
    c = end;
}

// ----------------------------------------------------------- .ic, .nodeset

// A node: `V(node)` or `node`, but not the `subckt=` keyword
bool read_voltage_node(Cursor& c, Span& node) {
    if (read_probe(c, 'v', node)) return true;
    Cursor at = c;
    if (!read_name(at, node) || equals_ignore_case(text_at(c, node), "subckt")) return false;
    c = at;
    return true;
}

// `V(node)=value`, `node=value` or `node value`
bool read_node_voltage(Cursor& c, NodeVoltage& voltage) {
    Cursor at = c;
    if (!read_voltage_node(at, voltage.node)) return false;
    skip_optional_sep(at);
    at.eat('=');
    skip_optional_sep(at);
    if (!read_value(at, voltage.value)) return false;
    c = at;
    return true;
}

// `subckt=name`
bool read_subckt_name(Cursor& c, Span& name) {
    Cursor at = c;
    Span keyword;
    if (!read_name(at, keyword) || !equals_ignore_case(text_at(c, keyword), "subckt")) return false;
    skip_optional_sep(at);
    if (!at.eat('=')) return false;
    skip_optional_sep(at);
    if (!read_name(at, name)) return false;
    c = at;
    return true;
}

} // namespace

bool read_model(Cursor& c, Model& model, Failure& failure) {
    Cursor at = c;
    Model m;
    // (binned model names have dots: `nch.1`)
    if (!read_after_sep(at, [&](Cursor& word) { return read_name(word, m.name); }) ||
        !read_after_sep(at, [&](Cursor& word) { return read_key(word, m.type_text); })) {
        return failure.syntax(at);
    }
    m.type = model_type_of(text_at(c, m.type_text));
    for (;;) {
        Cursor next = at;
        KeyValue kv;
        if (!read_node_sep(next) || !read_key_value(next, kv)) break;
        m.params.push_back(kv);
        at = next;
    }
    read_trailing_delims(at); // optional
    model = std::move(m);
    c = at;
    return true;
}

bool read_data(Cursor& c, Data& data, Failure& failure) {
    DataSep sep = has_enddata(c.rest) ? read_enddata_sep : read_item_sep;
    Cursor at = c;
    Data d;
    // (the name is on the `.data` line)
    if (!read_item_sep(at) || !read_key(at, d.name)) return failure.syntax(c);
    const Cursor after_name = at;
    Span first;
    if (!read_sep_name(at, sep, first)) return failure.syntax(after_name);
    string_view first_text = text_at(c, first);
    // a command, not a parameter
    if (starts_with(first_text, '.')) return failure.syntax(after_name);

    bool merge = equals_ignore_case(first_text, "mer");
    if (merge || equals_ignore_case(first_text, "lam")) {
        d.kind = merge ? Data::Kind::Merge : Data::Kind::Laminate;
        const Cursor after_kind = at;
        if (!read_data_files(at, sep, d)) return failure.syntax(after_kind);
    } else {
        d.params.push_back(first);
        read_inline_data(at, sep, d);
    }
    data = std::move(d);
    c = at;
    return true;
}

bool read_node_voltages(Cursor& c, std::vector<NodeVoltage>& out) {
    Cursor at = c;
    std::size_t first = out.size();
    NodeVoltage voltage;
    while (read_after_sep(at, [&](Cursor& item) { return read_node_voltage(item, voltage); })) {
        out.push_back(voltage);
    }
    if (out.size() == first) return false;
    Span subckt;
    if (read_after_sep(at, [&](Cursor& item) { return read_subckt_name(item, subckt); })) {
        for (std::size_t k = first; k < out.size(); ++k) out[k].subckt = subckt;
    }
    c = at;
    return true;
}

bool read_connect(Cursor& c, Connect& connect, Failure& failure) {
    Cursor at = c;
    std::vector<Span> names;
    for (;;) {
        Cursor next = at;
        Span name;
        if (!read_node_sep(next) || !read_name(next, name)) break;
        names.push_back(name);
        at = next;
    }
    Cursor next;
    bool ends = statement_ends(at, next);
    if (names.size() == 2 && ends) {
        connect = Connect{names[0], names[1]};
        c = next;
        return true;
    }
    return failure.set(messages::connect_nodes(names.size(), !ends));
}

// ---------------------------------------------------------------- .temp

namespace {

// A quoted expression, or a word up to a space or a comma. A `$` ends a word
// that starts as a number does (golden/NOTES.md: `.temp 50$room`, decks `t_*`).
bool read_temp_value(Cursor& c, Value& value) {
    Span inside;
    char first = c.peek();
    if ((first == '\'' || first == '"') && read_quoted(c, first, inside)) {
        value = Value::expr(inside, true);
        return true;
    }
    bool number_like = is_ascii_digit(first) || first == '.' || first == '+' || first == '-';
    std::size_t len = 0;
    while (len < c.rest.size()) {
        Char ch = first_char(c.rest.substr(len));
        if (is_whitespace(ch.code) || ch.code == ',' || (number_like && ch.code == '$')) break;
        len += ch.len;
    }
    if (len == 0) return false;
    Span word = span_at(c, len);
    Cursor number_end = c;
    double number = 0;
    bool is_number = read_number(number_end, number) && number_end.offset == word.end();
    value = is_number ? Value::number(number, word) : Value::expr(word);
    c.skip(len);
    return true;
}

} // namespace

void read_temp_values(Cursor c, std::vector<Value>& values) {
    // `.temp =75`
    skip_optional_sep(c);
    while (c.eat('=')) skip_optional_sep(c);
    for (;;) {
        read_list_sep(c); // optional
        Cursor next;
        Value value;
        if (statement_ends(c, next) || !read_temp_value(c, value)) return;
        values.push_back(value);
    }
}

} // namespace spice
