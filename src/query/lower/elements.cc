// The lowering of the element lines: each line into its definition, the
// MOSFET line read again with the models of the deck, the last value of a
// repeated parameter, and the checks of the value texts and of the points
// of a PWL.
//
// The names of a line are interned in the order pins, model, parameters,
// and the name of the element last (see lowering.h).
#include <algorithm>
#include <unordered_set>

#include "element/shared.h"
#include "messages.h"
#include "query/lower/lowering.h"
#include "scan/number.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice::query {

namespace {

using std::string;
using std::string_view;

// The most nodes that HSPICE reads on a MOSFET line
constexpr std::size_t kMosMaxNodes = 7;

// A word after the model name of a MOSFET line, as the parser reads a
// value there: a number, but a number with an operator after it is an
// expression.
Value word_value(string_view file_text, Span word) {
    string_view text = text_of(file_text, word);
    ScannedNumber number;
    if (scan_number(text, number) && !starts_with_any(text.substr(number.len), "*/+-")) {
        return Value::number(number.value);
    }
    return Value::expr(word);
}

// The parser does not know the models, so it reads the last word of a
// MOSFET line as the model. HSPICE reads the first word after the fourth
// node that names a model of the deck (`models`) as the model: the words
// before it are nodes, and the words after it are the first values.
// `M1 d g s b nch lp wp` has the model `nch`, L=lp and W=wp
// (golden/NOTES.md, the words before the model name of a MOSFET; decks
// `q_positional_names`, `q_positional_mix`, `q_two_model_words`).
//
// When no word after the fourth node names a model but the fourth word
// does, the line has three nodes: `M1 d g 0 nch lp` has the model `nch`
// and L=lp, as the model selector reads it.
//
// Sets `reread` to the line `m` read so. False when no such word names a
// model: the reading of the parser stands.
bool reread_mosfet(const Mosfet& m, string_view file_text,
                   const std::unordered_set<string>& models, Mosfet& reread) {
    auto names_model = [&](Span word) {
        return models.count(ascii_lower(text_of(file_text, word))) != 0;
    };
    auto model_word = std::find_if(m.extra_nodes.begin(), m.extra_nodes.end(), names_model);
    bool among_nodes = model_word != m.extra_nodes.end();
    bool three_nodes =
        !among_nodes && !names_model(m.model) && m.nb.is_set() && names_model(m.nb);
    if (!among_nodes && !three_nodes) return false;

    reread = m;
    std::vector<Span> values; // the words after the model, then the model word of the parser
    if (among_nodes) {
        values.assign(model_word + 1, m.extra_nodes.end());
        reread.model = *model_word;
        reread.extra_nodes.assign(m.extra_nodes.begin(), model_word);
    } else {
        values = m.extra_nodes;
        reread.model = m.nb;
        reread.nb = Span::none();
        reread.extra_nodes.clear();
    }
    values.push_back(m.model);
    reread.positional.clear();
    for (Span word : values) {
        reread.positional.push_back(TextValue{word, word_value(file_text, word)});
    }
    reread.positional.insert(reread.positional.end(), m.positional.begin(), m.positional.end());
    return true;
}

// Whether the value of `param` is written as `key=value` in `file_text`
bool written_as_key(const ParamDef& param, string_view file_text) {
    return param.has_text && after_eq(file_text, param.text.start);
}

// Removes from `params[start..]` (the parameters of one element line) each
// parameter that a later one with the same name overrides: the last value
// of a name wins (golden `elem_dup_kw`).
void keep_last(std::vector<ParamDef>& params, std::size_t start) {
    const std::size_t count = params.size() - start;
    if (count < 2) return;
    const ParamDef* line = params.data() + start;
    // Most lines have a few parameters and no repeated name: nothing to do
    if (count <= 16) {
        bool repeated = false;
        for (std::size_t i = 0; i < count && !repeated; ++i) {
            for (std::size_t k = i + 1; k < count && !repeated; ++k) {
                repeated = line[i].name == line[k].name;
            }
        }
        if (!repeated) return;
    }
    std::unordered_set<std::uint32_t> later; // the names after the parameter being read
    std::vector<bool> overridden(count, false);
    for (std::size_t i = count; i-- > 0;) {
        overridden[i] = !later.insert(line[i].name.index).second;
    }
    std::size_t kept = start;
    for (std::size_t i = 0; i < count; ++i) {
        if (!overridden[i]) params[kept++] = params[start + i];
    }
    params.resize(kept);
}

// The text of a value of a line, and the line that it is on
struct ValueText {
    TextRef text;
    LocIdx loc;
};

// The value texts among `params[start..]` that `quote_check` reads: those
// with a line end or a `$`
std::vector<ValueText> texts_to_check(const std::vector<ParamDef>& params, std::size_t start,
                                      string_view file_text) {
    std::vector<ValueText> texts;
    for (std::size_t k = start; k < params.size(); ++k) {
        const ParamDef& p = params[k];
        if (!p.has_text) continue;
        string_view value = file_text.substr(p.text.start, p.text.end - p.text.start);
        if (value.find_first_of("\n$") != string_view::npos) {
            texts.push_back(ValueText{p.text, p.loc});
        }
    }
    return texts;
}

// The number that all of `text` reads as, when it has no letters after
// its scale factor or unit: `2u` and `1e-6`, not `2umos`.
bool exact_number(string_view text, double& value) {
    ScannedNumber number;
    if (!scan_number(text, number) || !number.exact || number.len != text.size()) return false;
    value = number.value;
    return true;
}

} // namespace

// ------------------------------------------------- one line of each type

void Lowering::element(const Passive& line, ElemKind kind, string_view key, const Place& at) {
    Element e = start_element(kind, line.name, at);
    pin(line.n1, at);
    pin(line.n2, at);
    if (line.model.is_set()) e.model = intern(line.model, at);
    rcl_value(line, key, at);
    positional({"tc1", "tc2"}, line.positional, at);
    key_values(line.params, at);
    finish_element(e, line.name, at, line.n2.end());
}

void Lowering::element(const Source& line, ElemKind kind, const Place& at) {
    Element e = start_element(kind, line.name, at);
    pin(line.n1, at);
    pin(line.n2, at);
    source_values(line, at);
    finish_element(e, line.name, at);
    pwl_warnings(line, e.loc, at);
}

void Lowering::element(const Mosfet& line, const Place& at) {
    Mosfet reread;
    const Mosfet& m = reread_mosfet(line, text(at), mos_.models, reread) ? reread : line;
    // (the nodes are counted on the line as it is read with the models)
    if (too_many_mos_nodes(m, at)) return;
    Element e = start_element(ElemKind::Mosfet, m.name, at);
    pin(m.nd, at);
    pin(m.ng, at);
    pin(m.ns, at);
    if (m.nb.is_set()) pin(m.nb, at);
    for (Span node : m.extra_nodes) pin(node, at);
    e.model = intern(m.model, at);
    mosfet_values(m, at);
    finish_element(e, m.name, at);
}

void Lowering::element(const Bjt& line, const Place& at) {
    Element e = start_element(ElemKind::Bjt, line.name, at);
    pin(line.nc, at);
    pin(line.nb, at);
    pin(line.ne, at);
    if (line.ns.is_set()) pin(line.ns, at);
    e.model = intern(line.model, at);
    positional({"area"}, line.positional, at);
    key_values(line.params, at);
    finish_element(e, line.name, at);
}

void Lowering::element(const Diode& line, const Place& at) {
    Element e = start_element(ElemKind::Diode, line.name, at);
    pin(line.nplus, at);
    pin(line.nminus, at);
    e.model = intern(line.model, at);
    positional({"area", "pj"}, line.positional, at);
    key_values(line.params, at);
    finish_element(e, line.name, at);
}

void Lowering::element(const SubcktCall& line, const Place& at) {
    Element e = start_element(ElemKind::Instance, line.name, at);
    for (Span node : line.nodes) pin(node, at);
    e.callee = intern(line.subckt, at);
    key_values(line.params, at);
    finish_element(e, line.name, at);
}

// An E, F, G or H line: the nodes only. The gain is no node, and an F or
// H line names its controlling sources, which are elements.
void Lowering::element(const ControlledSource& line, const Place& at) {
    Element e = start_element(ElemKind::Other, line.name, at);
    e.letter = ascii_lower(line.kind);
    pin(line.n1, at);
    pin(line.n2, at);
    for (const std::pair<Span, Span>& nodes : line.ctrl_nodes) {
        pin(nodes.first, at);
        pin(nodes.second, at);
    }
    key_values(line.params, at);
    finish_element(e, line.name, at);
}

// A K line names two inductors, which are elements, and no node.
void Lowering::element(const MutualInductor& line, const Place& at) {
    Element e = start_element(ElemKind::Other, line.name, at);
    e.letter = 'k';
    key_values(line.params, at);
    finish_element(e, line.name, at);
}

void Lowering::element(const OtherElement& line, const Place& at) {
    Element e = start_element(ElemKind::Other, line.name, at);
    e.letter = line.letter;
    for (Span node : line.nodes) pin(node, at);
    key_values(line.params, at);
    finish_element(e, line.name, at);
}

// ------------------------------------------------ the start and the end

// An element of type `kind` on the line of `name`, whose pins and
// parameters start at the end of the lists of its definition.
Element Lowering::start_element(ElemKind kind, Span name, const Place& at) {
    const Def& d = def(at);
    Element e;
    e.kind = kind;
    e.pins.start = static_cast<std::uint32_t>(d.pins.size());
    e.params.start = static_cast<std::uint32_t>(d.element_params.size());
    e.loc = loc(at, name.line);
    e.alter = alter_;
    return e;
}

// Adds `element`, whose pins and parameters are now in the lists of its
// definition: its name is interned (last, see lowering.h), the last value
// of a repeated parameter stays, an R, C or L line records the end of its
// nodes (`Def::rcl_ends`), and the texts of its values are checked on the
// first read of the file.
void Lowering::finish_element(Element element, Span name, const Place& at,
                              std::size_t rcl_nodes_end) {
    Def& d = def(at);
    std::vector<ParamDef>& params = d.element_params;
    const string_view file_text = text(at);
    const std::size_t first = element.params.start;
    const bool is_rcl = rcl_nodes_end != kNoNodesEnd;
    element.name = intern(name, at);

    // The texts to check, also one that a later `key=` replaces
    std::vector<ValueText> check;
    if (at.report) check = texts_to_check(params, first, file_text);
    // An R, C or L value from a `key=` (the first parameter): the parser
    // keeps no token of a value after the nodes that it replaces.
    bool value_from_key = at.report && is_rcl && params.size() > first &&
                          written_as_key(params[first], file_text);
    keep_last(params, first);

    // The resolution of parameters reads the words after the nodes of an
    // R, C or L line again when the line has a model word or a `key=value`.
    bool read_again =
        is_rcl && (element.model != kNoSym ||
                   std::any_of(params.begin() + static_cast<std::ptrdiff_t>(first), params.end(),
                               [&](const ParamDef& p) { return written_as_key(p, file_text); }));
    if (read_again) {
        d.rcl_ends.emplace_back(static_cast<std::uint32_t>(d.elements.size()),
                                static_cast<std::uint32_t>(rcl_nodes_end));
        if (value_from_key) {
            // Also the tokens that the parser does not keep: a quoted
            // value that a later `r=` replaces (`R1 a b 'rval $ c' r=5k`).
            // The rest of the statement holds every value text of the
            // line, so it is the one text to check.
            TextRange rest = statement_rest(file_text, rcl_nodes_end);
            check.assign(1, ValueText{TextRef{at.file, static_cast<std::uint32_t>(rest.start),
                                              static_cast<std::uint32_t>(rest.end)},
                                      element.loc});
        }
    }

    element.pins.end = static_cast<std::uint32_t>(d.pins.size());
    element.params.end = static_cast<std::uint32_t>(params.size());
    d.elements.push_back(element);
    for (const ValueText& value : check) quote_check(value.text, value.loc);
}

// Whether the MOSFET line `m` has more nodes than HSPICE reads: the line
// is skipped, with the node count error of the parser on the first read.
bool Lowering::too_many_mos_nodes(const Mosfet& m, const Place& at) {
    std::size_t found = 4 + m.extra_nodes.size();
    if (found <= kMosMaxNodes) return false;
    if (at.report) {
        Diagnostic error = messages::node_count("a MOSFET", "3 to 7", found);
        error.pos = Pos{m.name.start, m.name.line};
        parser_diagnostic(error, at);
    }
    return true;
}

// The warnings that HSPICE gives for the points of the PWL source `line`,
// which is on the line `loc`. The values are kept as written.
// - An odd number of values: the last time point has no value. HSPICE
//   uses a value for it, with the warning `missing terminal voltage`
//   (golden `pwl_r_param_last`).
// - A repeat time `R` (the last one, which wins) that is not before the
//   last time point: HSPICE drops the repeat, with the warning `delay
//   greater than piece-wise` (golden `pwl_repeat_key_only`;
//   `pwl_repeat_key_mid` keeps `R=1n` before the last point 2n). Only
//   where both read as numbers.
void Lowering::pwl_warnings(const Source& line, LocIdx loc, const Place& at) {
    if (!line.func_name.is_set() || !equals_ignore_case(text(line.func_name, at), "pwl")) return;
    const string arguments = one_line(text(line.func_args, at), false);
    const std::vector<string_view> values = pwl_values(arguments);
    const std::size_t count = values.size();
    const bool odd = count % 2 == 1;
    const string shown = line_at(text(at), line.func_name.start);
    if (odd) {
        report(Level::Warning, "pwl_odd_values",
               "the PWL has an odd number of values (" + std::to_string(count) +
                   "), so its last time point `" + string(values.back()) +
                   "` has no value. HSPICE uses a value for it, with a warning (`missing "
                   "terminal voltage`). The values are kept as written. Line: `" +
                   shown + "`",
               loc);
    }

    const KeyValue* repeat = nullptr;
    for (const KeyValue& param : line.params) {
        if (equals_ignore_case(text(param.key, at), "r")) repeat = &param;
    }
    if (repeat == nullptr || count < (odd ? 1u : 2u)) return;
    const string_view last_time = values[count - (odd ? 1 : 2)];
    const Value& value = repeat->value;
    double r = value.is_number() ? value.as_number() : 0;
    double last = 0;
    bool r_is_number =
        value.is_number() || (value.is_expr() && exact_number(text(value.as_expr(), at), r));
    if (!r_is_number || !exact_number(last_time, last) || !(r >= last)) return;
    report(Level::Warning, "pwl_repeat_dropped",
           "the repeat time `R` of the PWL (" + exp_text(r) +
               " s) is not before its last time point `" + string(last_time) +
               "`, so HSPICE drops the repeat, with a warning (`delay greater than "
               "piece-wise`). `R` is kept as written. Line: `" +
               shown + "`",
           loc);
}

} // namespace spice::query
