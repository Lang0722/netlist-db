// An element line: its name, then the reader of its family (families.h).
#include "element/element.h"

#include <string_view>
#include <utility>
#include <vector>

#include "element/families.h"
#include "element/shared.h"
#include "scan/items.h"
#include "scan/lines.h"
#include "scan/number.h"
#include "scan/values.h"
#include "scan/words.h"
#include "text/chars.h"

namespace spice {

namespace {

using std::string_view;

// ------------------------------------------------- conditional values
//
// HSPICE reads a conditional value without quotes on an element line as one
// word: `w=2<3` is 2 (`ut3_r_number`), `r=a<b?1k:2k` is an error
// (`ut2_r_key`). X line values are read as on a `.param` line.

bool check_value(const Cursor& c, Value& value, Failure& failure) {
    if (!value.is_expr()) return true;
    Span span = value.text();
    string_view text = text_at(c, span);
    std::size_t at = conditional_operator_at(text);
    if (at == kNotFound || value.quoted()) return true;
    double number = 0;
    if (word_is_number(text, number)) {
        value = Value::number(number, span);
        return true;
    }
    Span from_operator(span.start + at, span.end(), span.line);
    return failure.at_word(messages::trailing_text(), from_operator);
}

bool check_params(const Cursor& c, std::vector<KeyValue>& params, Failure& failure) {
    for (KeyValue& kv : params) {
        if (!check_value(c, kv.value, failure)) return false;
    }
    return true;
}

bool check_values(const Cursor& c, Passive& e, Failure& failure) {
    for (Value& word : e.more_words) {
        if (!check_value(c, word, failure)) return false;
    }
    return check_params(c, e.params, failure) && check_value(c, e.key, failure) &&
           check_value(c, e.word, failure);
}
bool check_values(const Cursor& c, Source& e, Failure& failure) {
    return check_params(c, e.params, failure) && check_value(c, e.dc, failure) &&
           check_value(c, e.ac_mag, failure) && check_value(c, e.ac_phase, failure);
}
bool check_values(const Cursor& c, MutualInductor& e, Failure& failure) {
    return check_params(c, e.params, failure) && check_value(c, e.word, failure) &&
           check_value(c, e.key, failure);
}
bool check_values(const Cursor&, SubcktCall&, Failure&) { return true; }
// Mosfet, ModelElement, ControlledSource, Multiport: only parameters
template <class Element>
bool check_values(const Cursor& c, Element& e, Failure& failure) {
    return check_params(c, e.params, failure);
}

// ------------------------------------------------------------ the line

// Whether the reader of the family came as far as the nodes
bool has_nodes(const Passive& e) { return e.n2.len > 0; }
bool has_nodes(const Source& e) { return e.n2.len > 0; }
bool has_nodes(const ControlledSource& e) { return e.n2.len > 0; }
bool has_nodes(const SubcktCall& e) { return e.subckt.len > 0; }
bool has_nodes(const MutualInductor& e) { return e.word.is_set() || e.key.is_set(); }
bool has_nodes(const Multiport& e) { return !e.nodes.empty(); }
// Mosfet, ModelElement: the nodes are those before the model name
template <class Element>
bool has_nodes(const Element& e) {
    return e.model.len > 0;
}

// Reads the element `name` with `read`, the reader of its family, checks its values and
// that the statement ends with it, and adds it to `list` of `scope`.
template <class Element, class Reader>
bool read_element(Cursor& c, Scope& scope, Span name, RecordKind kind, std::vector<Element>& list,
                  Reader read, Failure& failure) {
    Element element;
    element.name = name;
    const bool good = read(c, element, failure) && check_values(c, element, failure) &&
                      end_statement(c, failure);
    if (good || has_nodes(element)) scope.add(kind, list, std::move(element), !good);
    return good;
}

} // namespace

bool read_lone_word(Cursor& c, Span& word) {
    Cursor at = c;
    if (starts_with_any(c.rest(), ")\"")) {
        at.skip(1);
        word = span_between(c, at);
    } else if (starts_with_any(c.rest(), "#[]") || !read_name(at, word)) {
        return false;
    }
    Cursor next;
    if (!statement_ends(at, next)) return false;
    c = next;
    return true;
}

bool read_element_line(Cursor& c, Scope& scope, Failure& failure) {
    char letter = ascii_lower(c.peek());
    Span name;
    if (read_lone_word(c, name)) {
        return failure.at_word(messages::word_alone(text_at(c, name)), name);
    }
    if (!read_name(c, name)) return failure.syntax(c);
    if (!is_ascii_letter(letter)) return failure.set(messages::syntax());

    const auto read = [&](RecordKind kind, auto& list, auto reader) {
        return read_element(c, scope, name, kind, list, reader, failure);
    };
    switch (letter) {
    case 'r': return read(RecordKind::Resistor, scope.resistors, read_resistor);
    case 'c': return read(RecordKind::Capacitor, scope.capacitors, read_capacitor);
    case 'l':
        if (!has_more_inductors(c)) {
            return read(RecordKind::Inductor, scope.inductors, read_inductor);
        }
        return read(RecordKind::Multiport, scope.multiports, read_inductors);
    case 'v': return read(RecordKind::VoltageSource, scope.voltage_sources, read_voltage_source);
    case 'i': return read(RecordKind::CurrentSource, scope.current_sources, read_current_source);
    case 'p': return read(RecordKind::Port, scope.port_elements, read_port);
    case 'm': return read(RecordKind::Mosfet, scope.mosfets, read_mosfet);
    case 'q': return read(RecordKind::Bjt, scope.bjts, read_bjt);
    case 'j': return read(RecordKind::Jfet, scope.jfets, read_jfet);
    case 'd': return read(RecordKind::Diode, scope.diodes, read_diode);
    case 'x': return read(RecordKind::SubcktCall, scope.subckt_calls, read_subckt_call);
    case 'k':
        return read(RecordKind::MutualInductor, scope.mutual_inductors, read_mutual_inductor);
    case 'e':
    case 'f':
    case 'g':
    case 'h':
        return read(RecordKind::ControlledSource, scope.controlled_sources,
                    [letter](Cursor& at, ControlledSource& source, Failure& why) {
                        source.kind = static_cast<char>(letter - 'a' + 'A');
                        return read_controlled_source(at, source, why);
                    });
    case 't': return read(RecordKind::Multiport, scope.multiports, read_t_line);
    case 'u': return read(RecordKind::Multiport, scope.multiports, read_u_line);
    case 'w': return read(RecordKind::Multiport, scope.multiports, read_w_line);
    case 's': return read(RecordKind::Multiport, scope.multiports, read_s_line);
    case 'b': return read(RecordKind::Multiport, scope.multiports, read_b_line);
    case 'n': return read(RecordKind::Multiport, scope.multiports, read_n_line);
    default: return failure.at_word(messages::unknown_element(text_at(c, name)), name);
    }
}

} // namespace spice
