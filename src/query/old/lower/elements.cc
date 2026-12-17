// The lowering of the element lines. Names are interned in the order pins,
// model, parameters, then the element name (see lowering.h).
#include <algorithm>
#include <unordered_set>

#include "element/shared.h"
#include "messages.h"
#include "query/old/lower/lowering.h"
#include "scan/number.h"
#include "text/chars.h"
#include "text/number_text.h"

namespace spice::query::old {

namespace {

using std::string;
using std::string_view;

constexpr std::size_t kMosMaxNodes = 7;

// As the parser reads a value after a MOSFET model name: a number followed
// by an operator is an expression.
Value word_value(string_view file_text, Span word) {
    string_view text = text_of(file_text, word);
    ScannedNumber number;
    if (scan_number(text, number) && !starts_with_any(text.substr(number.len), "*/+-")) {
        return Value::number(number.value, word);
    }
    return Value::expr(word);
}

// The parser takes the last word as the model. HSPICE takes the first word
// after the fourth node that names a model of the deck: `M1 d g s b nch lp
// wp` has the model `nch`, L=lp, W=wp (decks `q_positional_names`,
// `q_positional_mix`, `q_two_model_words`). Else, when the fourth word names
// a model, the line has three nodes (`M1 d g 0 nch lp`), as the model
// selector reads it. False when no word names a model: the parser stands.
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

bool written_as_key(const ParamDef& param, string_view file_text) {
    return param.has_text && after_eq(file_text, param.text.start);
}

// True when two parameters of `params[start..]` have one name
bool has_repeated_name(const std::vector<ParamDef>& params, std::size_t start) {
    for (std::size_t i = start; i < params.size(); ++i) {
        for (std::size_t k = i + 1; k < params.size(); ++k) {
            if (params[i].name == params[k].name) return true;
        }
    }
    return false;
}

// In the parameters `params[start..]` of one line, the last value of a name
// wins (golden `elem_dup_kw`).
void keep_last(std::vector<ParamDef>& params, std::size_t start) {
    // Most lines have a few parameters, all of different names: checked
    // pair by pair, with no allocation
    if (params.size() - start <= 16 && !has_repeated_name(params, start)) return;
    // From the last, a parameter is kept when no kept one has its name; the
    // kept ones gather at the end
    std::unordered_set<std::uint32_t> kept_names;
    std::size_t kept = params.size();
    for (std::size_t i = params.size(); i-- > start;) {
        if (kept_names.insert(params[i].name.index).second) params[--kept] = params[i];
    }
    params.erase(params.begin() + static_cast<std::ptrdiff_t>(start),
                 params.begin() + static_cast<std::ptrdiff_t>(kept));
}

struct ValueText {
    TextRef text;
    LocIdx loc;
};

// Those with a line end or a `$`: the ones `quote_check` can reject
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

// All of `text` is one number: `2u` and `1e-6`, not `2umos`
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

// Its pins and parameters start at the end of the lists of its definition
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

// Interns the name last (see lowering.h), keeps the last value of a repeated
// parameter, records `Def::rcl_ends`, and checks the value texts on the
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
    // The parser keeps no token of a value after the nodes that a `key=`
    // (the first parameter) replaces
    bool value_from_key = at.report && is_rcl && params.size() > first &&
                          written_as_key(params[first], file_text);
    keep_last(params, first);

    // The resolution of parameters reads these words after the nodes again
    bool read_again =
        is_rcl && (element.model != kNoSym ||
                   std::any_of(params.begin() + static_cast<std::ptrdiff_t>(first), params.end(),
                               [&](const ParamDef& p) { return written_as_key(p, file_text); }));
    if (read_again) {
        d.rcl_ends.emplace_back(static_cast<std::uint32_t>(d.elements.size()),
                                static_cast<std::uint32_t>(rcl_nodes_end));
        if (value_from_key) {
            // Also a value the parser did not keep (`R1 a b 'rval $ c' r=5k`):
            // check the rest of the statement as one text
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

// Such a line is skipped, with the parser's node count error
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

// HSPICE warns on an odd number of values (golden `pwl_r_param_last`), and
// drops a repeat time `R` (the last wins) that is not before the last time
// point (golden `pwl_repeat_key_only`, `pwl_repeat_key_mid`); checked only
// where both read as numbers. The values are kept as written.
void Lowering::pwl_warnings(const Source& line, LocIdx loc, const Place& at) {
    if (!line.func_name.is_set() || !equals_ignore_case(text(line.func_name, at), "pwl")) return;
    const string arguments = one_line(text(line.func_text, at), false);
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
        value.is_number() || (value.is_expr() && exact_number(text(value.text(), at), r));
    if (!r_is_number || !exact_number(last_time, last) || !(r >= last)) return;
    report(Level::Warning, "pwl_repeat_dropped",
           "the repeat time `R` of the PWL (" + exp_text(r) +
               " s) is not before its last time point `" + string(last_time) +
               "`, so HSPICE drops the repeat, with a warning (`delay greater than "
               "piece-wise`). `R` is kept as written. Line: `" +
               shown + "`",
           loc);
}

} // namespace spice::query::old
