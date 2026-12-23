// Q, J and D lines:
//     Q1 c b e [s] qmod [area] [OFF] params
//     J1 d g s [b] jmod [area] [OFF] params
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
    ListKey list;
};
constexpr Form kBjt = {"a BJT", 3, 4, "3 or 4", messages::kBjtNames, {"ic", 2}};
constexpr Form kJfet = {"a JFET", 3, 4, "3 or 4", messages::kJfetNames, {"ic", 2}};
constexpr Form kDiode = {"a diode", 2, 2, "2", messages::kDiodeNames, {}};

// False with the error in `failure`; `e` has the nodes and the model then too, if they are known.
// A number can be an expression in quotes: `D1 a k dmod '2*a'`.
bool read_line(Cursor& c, const Form& form, ModelElement& e, Failure& failure) {
    std::vector<Span> words;
    std::vector<Value> expressions;
    if (!read_words(c, words, failure)) return false;
    read_args(c, form.list, expressions, e.params);
    if (e.params.empty() && expressions.empty() && !words_end(c, failure)) return false;

    ModelSplit line;
    const bool good =
        split_model(c, words, form.element, false, form.max_nodes, line, failure);
    const std::size_t nodes = line.nodes.size();
    if (nodes >= form.min_nodes) {
        e.nodes = std::move(line.nodes);
        e.model = line.model;
        e.positional = std::move(line.positional);
    }
    if (!good) return false;
    // (HSPICE rejects a number after a key on a D line, and uses it for nothing on the others)
    if (!expressions.empty() && !e.params.empty() &&
        expressions.back().text().start > e.params.front().key.start) {
        return failure.at_word(messages::trailing_text(), expressions.back().text());
    }
    e.positional.insert(e.positional.end(), expressions.begin(), expressions.end());
    if (e.positional.size() > form.numbers.count) {
        return failure.at_word(messages::too_many_values(form.element, e.positional.size(),
                                                         form.numbers, "its model name"),
                               e.positional[form.numbers.count].text());
    }
    if (nodes >= form.min_nodes && nodes <= form.max_nodes) return true;
    return failure.set(messages::node_count(form.element, form.node_count, nodes));
}

} // namespace

bool read_bjt(Cursor& c, ModelElement& q, Failure& failure) {
    return read_line(c, kBjt, q, failure);
}

bool read_jfet(Cursor& c, ModelElement& j, Failure& failure) {
    return read_line(c, kJfet, j, failure);
}

bool read_diode(Cursor& c, ModelElement& d, Failure& failure) {
    return read_line(c, kDiode, d, failure);
}

} // namespace spice
