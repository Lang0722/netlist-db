// Q and D lines:
//     Q1 c b e [s] qmod [area] [OFF] params
//     D1 a k dmod [area [pj]] [OFF] params
// A line with more nodes has an error, and keeps them: extraction tools write the
// diode of a PDK with its substrate (`D1 a k sub dmod`).
#include "element/families.h"
#include "element/shared.h"
#include "element/split_model.h"
#include "scan/items.h"

namespace spice {

namespace {

// What a line of the family has
struct Form {
    std::string_view element; // in an error: `a diode`
    std::size_t min_nodes;
    std::size_t max_nodes;
    std::string_view node_count; // in an error: `3 or 4`
    messages::Names numbers;     // after the model name
};
constexpr Form kBjt = {"a BJT", 3, 4, "3 or 4", messages::kBjtNames};
constexpr Form kDiode = {"a diode", 2, 2, "2", messages::kDiodeNames};

// False with the error in `failure`; `line` has the nodes then too, if they are
// known. A number can be an expression in quotes: `D1 a k dmod '2*a'`.
bool read_line(Cursor& c, const Form& form, ModelSplit& line, std::vector<KeyValue>& params,
               Failure& failure) {
    std::vector<Span> words;
    std::vector<Value> expressions;
    if (!read_words(c, words, params, failure)) return false;
    if (params.empty()) read_args(c, expressions, params);
    if (params.empty() && expressions.empty() && !words_end(c, failure)) return false;

    if (!split_model(c, words, form.element, false, form.max_nodes, line, failure)) return false;
    for (const Value& value : expressions) {
        if (!gives_no_value(text_at(c, value.text()))) line.positional.push_back(value);
    }
    if (line.positional.size() > form.numbers.count) {
        return failure.at_word(
            messages::too_many_values(form.element, line.positional.size(), form.numbers,
                                      "its model name"),
            line.positional[form.numbers.count].text());
    }
    const std::size_t nodes = line.nodes.size();
    if (nodes >= form.min_nodes && nodes <= form.max_nodes) return true;
    return failure.set(messages::node_count(form.element, form.node_count, nodes));
}

} // namespace

bool read_bjt(Cursor& c, Bjt& q, Failure& failure) {
    ModelSplit line;
    const bool good = read_line(c, kBjt, line, q.params, failure);
    const std::vector<Span>& nodes = line.nodes;
    if (nodes.size() < 3) return false;
    q.nc = nodes[0];
    q.nb = nodes[1];
    q.ne = nodes[2];
    if (nodes.size() > 3) q.ns = nodes[3];
    if (nodes.size() > 4) q.extra_nodes.assign(nodes.begin() + 4, nodes.end());
    q.model = line.model;
    q.positional = std::move(line.positional);
    return good;
}

bool read_diode(Cursor& c, Diode& d, Failure& failure) {
    ModelSplit line;
    const bool good = read_line(c, kDiode, line, d.params, failure);
    const std::vector<Span>& nodes = line.nodes;
    if (nodes.size() < 2) return false;
    d.nplus = nodes[0];
    d.nminus = nodes[1];
    d.extra_nodes.assign(nodes.begin() + 2, nodes.end());
    d.model = line.model;
    d.positional = std::move(line.positional);
    return good;
}

} // namespace spice
