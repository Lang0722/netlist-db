// An element line: its name, then the reader of its family (families.h).
#include "element/element.h"

#include <string_view>
#include <utility>
#include <vector>

#include "element/families.h"
#include "element/shared.h"
#include "scan/items.h"
#include "scan/lines.h"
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
    if (plain_word(text, number)) {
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
    return check_params(c, e.params, failure) && check_value(c, e.dc.value, failure) &&
           check_value(c, e.ac_mag.value, failure) && check_value(c, e.ac_phase.value, failure);
}
bool check_values(const Cursor& c, MutualInductor& e, Failure& failure) {
    return check_params(c, e.params, failure) && check_value(c, e.coupling, failure);
}
bool check_values(const Cursor&, SubcktCall&, Failure&) { return true; }
// Mosfet, Bjt, Diode, ControlledSource, OtherElement: only parameters
template <class Element>
bool check_values(const Cursor& c, Element& e, Failure& failure) {
    return check_params(c, e.params, failure);
}

// ------------------------------------------------------------ the line

// Checks the values, requires the statement to end with the element, and
// adds it to `list` of `scope`
template <class Element>
bool finish(Cursor& c, Scope& scope, RecordKind kind, std::vector<Element>& list, Element& element,
            Failure& failure) {
    if (!check_values(c, element, failure)) return false;
    Cursor next;
    if (!statement_ends(c, next)) return failure.at_place(messages::trailing_text(), next);
    c = next;
    scope.add(kind, list, std::move(element));
    return true;
}

} // namespace

bool read_element_line(Cursor& c, Scope& scope, Failure& failure) {
    char letter = ascii_lower(c.peek());
    Span name;
    if (!read_name(c, name)) return failure.syntax(c);
    if (!is_ascii_letter(letter)) return failure.set(messages::syntax());

    switch (letter) {
    case 'r': {
        Passive r;
        r.name = name;
        return read_resistor(c, r, failure) &&
               finish(c, scope, RecordKind::Resistor, scope.resistors, r, failure);
    }
    case 'c': {
        Passive cap;
        cap.name = name;
        return read_capacitor(c, cap, failure) &&
               finish(c, scope, RecordKind::Capacitor, scope.capacitors, cap, failure);
    }
    case 'l': {
        Passive l;
        l.name = name;
        return read_inductor(c, l, failure) &&
               finish(c, scope, RecordKind::Inductor, scope.inductors, l, failure);
    }
    case 'v': {
        Source v;
        v.name = name;
        return read_source(c, "a voltage source", v, failure) &&
               finish(c, scope, RecordKind::VoltageSource, scope.voltage_sources, v, failure);
    }
    case 'i': {
        Source i;
        i.name = name;
        return read_source(c, "a current source", i, failure) &&
               finish(c, scope, RecordKind::CurrentSource, scope.current_sources, i, failure);
    }
    case 'm': {
        Mosfet m;
        m.name = name;
        return read_mosfet(c, m, failure) &&
               finish(c, scope, RecordKind::Mosfet, scope.mosfets, m, failure);
    }
    case 'q': {
        Bjt q;
        q.name = name;
        return read_bjt(c, q, failure) &&
               finish(c, scope, RecordKind::Bjt, scope.bjts, q, failure);
    }
    case 'd': {
        Diode d;
        d.name = name;
        return read_diode(c, d, failure) &&
               finish(c, scope, RecordKind::Diode, scope.diodes, d, failure);
    }
    case 'x': {
        SubcktCall x;
        x.name = name;
        return read_subckt_call(c, x, failure) &&
               finish(c, scope, RecordKind::SubcktCall, scope.subckt_calls, x, failure);
    }
    case 'e':
    case 'f':
    case 'g':
    case 'h': {
        ControlledSource source;
        source.name = name;
        source.kind = static_cast<char>(letter - 'a' + 'A');
        return read_controlled_source(c, source, failure) &&
               finish(c, scope, RecordKind::ControlledSource, scope.controlled_sources,
                      source, failure);
    }
    case 'k': {
        MutualInductor k;
        k.name = name;
        return read_mutual_inductor(c, k, failure) &&
               finish(c, scope, RecordKind::MutualInductor, scope.mutual_inductors, k, failure);
    }
    default: {
        OtherElement other;
        other.name = name;
        other.letter = letter;
        if (!read_nodes_params(c, other.nodes, other.params, failure)) return false;
        return finish(c, scope, RecordKind::OtherElement, scope.other_elements, other, failure);
    }
    }
}

} // namespace spice
