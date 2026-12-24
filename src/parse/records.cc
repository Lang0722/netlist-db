#include "parse/records.h"

#include <algorithm>
#include <string_view>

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
    {"s", ModelType::S},       {"sp", ModelType::Sp},
};

ModelType model_type_of(string_view word) {
    for (const ModelTypeName& known : kModelTypes) {
        if (equals_ignore_case(word, known.name)) return known.type;
    }
    return ModelType::Unknown;
}

// One more value of the list that the last item of `params` starts
bool read_list_value(Cursor& c, std::vector<KeyValue>& params) {
    if (params.empty()) return false;
    KeyValue item = params.back();
    Cursor at = c;
    if (!read_node_sep(at) || !read_assigned_value(at, item.value)) return false;
    params.push_back(item);
    c = at;
    return true;
}

// ------------------------------------------------------------------- data

// Whether `line` starts with a command: a number can start with a `.` too
bool starts_command(string_view line) {
    return line.size() > 1 && line[0] == '.' && is_ascii_letter(line[1]);
}

// Between the items of a `.data` block: white space, commas, comments and line breaks, with or
// without a `+`. False at the end of the block, which is the next command.
bool read_data_sep(Cursor& c) {
    const string_view s = c.rest();
    std::size_t at = 0;
    bool line_start = false;
    for (; at < s.size(); ++at) {
        const char ch = s[at];
        if (ch == '\n') {
            line_start = true;
        } else if (ch == '+' && line_start) {
            line_start = false;
        } else if (ch == '*' || ch == '$') {
            at += line_len(s.substr(at)) - 1;
        } else if (!is_space(ch) && ch != ',') {
            break;
        }
    }
    if (at == 0 || at == s.size() || (line_start && starts_command(s.substr(at)))) return false;
    c.skip_lines(at);
    return true;
}

// A separator and a name
bool read_sep_name(Cursor& c, Span& name) {
    Cursor at = c;
    if (!read_data_sep(at) || !read_name(at, name)) return false;
    c = at;
    return true;
}

// `FILE='path'` or `OUT='path'` (`key`), after a separator
bool read_data_path(Cursor& c, string_view key, Span& path) {
    Cursor at = c;
    Span name;
    if (!read_sep_name(at, name) || !equals_ignore_case(text_at(c, name), key)) return false;
    if (!read_equal(at, [&](Cursor& value) { return read_path(value, path); })) return false;
    c = at;
    return true;
}

// `pname=column`, after a separator: not `FILE=` or `OUT=`
bool read_data_column(Cursor& c, std::pair<Span, std::size_t>& column) {
    Cursor at = c;
    Span name;
    if (!read_sep_name(at, name)) return false;
    string_view text = text_at(c, name);
    if (equals_ignore_case(text, "file") || equals_ignore_case(text, "out")) return false;
    std::size_t number = 0;
    if (!read_equal(at, [&](Cursor& value) { return read_integer(value, number); })) return false;
    column = {name, number};
    c = at;
    return true;
}

// The `FILE=` items of a `.data MER` or `.data LAM` block, each with its
// column numbers, and its `OUT=` item
bool read_data_files(Cursor& c, Data& data) {
    Cursor at = c;
    for (;;) {
        Cursor item = at;
        DataFile file;
        if (!read_data_path(item, "file", file.file)) break;
        std::pair<Span, std::size_t> column;
        while (read_data_column(item, column)) file.columns.push_back(column);
        if (file.columns.empty()) break;
        data.files.push_back(std::move(file));
        at = item;
    }
    if (data.files.empty()) return false;
    Span out;
    if (read_data_path(at, "out", out)) data.out = out;
    c = at;
    return true;
}

// The rows of a `.data` block written in the netlist, at `c` after its
// first parameter name: the other parameter names, up to the first number
// (or `DATAFORM`, after which the values are expressions), then the values
void read_inline_data(Cursor& c, Data& data) {
    bool dataform = false;
    for (Cursor at = c; !dataform && read_data_sep(at); c = at) {
        Cursor number_end = at;
        double number = 0;
        Span name;
        if (read_number(number_end, number) || !read_name(at, name)) break;
        dataform = equals_ignore_case(text_at(c, name), "dataform");
        if (!dataform) data.params.push_back(name);
    }
    data.kind = dataform ? Data::Kind::Expressions : Data::Kind::Numbers;
    for (Cursor at = c; read_data_sep(at); c = at) {
        if (dataform) {
            Value value;
            if (!read_value(at, value)) break;
            data.expressions.push_back(value);
        } else {
            double number = 0;
            if (!read_number(at, number)) break;
            data.numbers.push_back(number);
        }
    }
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

bool takes_lists_and_words(ModelType type) {
    return type == ModelType::W || type == ModelType::S || type == ModelType::Sp;
}

bool read_model(Cursor& c, Model& model, Failure& failure) {
    Cursor at = c;
    Model m;
    // (binned model names have dots: `nch.1`)
    if (!read_after_sep(at, [&](Cursor& word) { return read_name(word, m.name); }) ||
        !read_after_sep(at, [&](Cursor& word) { return read_key(word, m.type_text); })) {
        return failure.syntax(at);
    }
    m.type = model_type_of(text_at(c, m.type_text));
    read_each(at, m.params, read_key_value);
    if (takes_lists_and_words(m.type)) {
        while (read_list_value(at, m.params)) read_each(at, m.params, read_key_value);
    }
    read_trailing_delims(at); // optional
    model = std::move(m);
    c = at;
    return true;
}

std::size_t data_end(string_view text) {
    return std::min(first_later_line(text, starts_command), text.size());
}

bool read_data(Cursor& c, Data& data, Failure& failure) {
    Cursor at = c;
    Data d;
    // (the name is on the `.data` line)
    if (!read_item_sep(at) || !read_key(at, d.name)) return failure.syntax(c);
    const Cursor after_name = at;
    Span first;
    if (!read_sep_name(at, first)) return failure.syntax(after_name);
    const string_view kind = text_at(c, first);
    const bool merge = equals_ignore_case(kind, "mer");
    if (merge || equals_ignore_case(kind, "lam")) {
        d.kind = merge ? Data::Kind::Merge : Data::Kind::Laminate;
        const Cursor after_kind = at;
        if (!read_data_files(at, d)) return failure.syntax(after_kind);
    } else {
        d.params.push_back(first);
        read_inline_data(at, d);
    }
    if (Cursor word = at; read_data_sep(word)) {
        if (d.kind != Data::Kind::Numbers) return failure.syntax(word);
        return failure.at_place(messages::data_value(text_at(c, d.name)), word);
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
    read_each(at, names, read_name);
    Cursor next;
    bool ends = statement_ends(at, next);
    if (names.size() == 2 && ends) {
        connect = Connect{names[0], names[1]};
        c = next;
        return true;
    }
    return failure.set(messages::connect_nodes(names.size(), !ends));
}

} // namespace spice
