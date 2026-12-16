// The element line: this file reads the name of the element and hands the
// rest of the line to the reader of its family (families.h).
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
// A value of an element line that is a conditional value without quotes
// (`r=a<b?1k:2k`): HSPICE reads such a value as one word there. A word
// that starts with a number is that number (`w=2<3` is 2, see
// `plain_word`), and any other word makes the line an error. The values of
// an X line are not checked: they are read as on a `.param` line.

bool check_value(const Cursor& line, Value& value, Failure& failure) {
    if (!value.is_expr()) return true;
    Span span = value.as_expr();
    string_view text = text_at(line, span);
    std::size_t at = conditional_operator_at(text);
    if (at == kNotFound || is_quoted(line, span)) return true;
    double number = 0;
    if (plain_word(text, number)) {
        value = Value::number(number);
        return true;
    }
    Span from_operator(span.start + at, span.end(), span.line);
    return failure.at_word(messages::trailing_text(), from_operator);
}

bool check_params(const Cursor& line, std::vector<KeyValue>& params, Failure& failure) {
    for (KeyValue& kv : params) {
        if (!check_value(line, kv.value, failure)) return false;
    }
    return true;
}

bool check_values(const Cursor& line, Passive& e, Failure& failure) {
    return check_params(line, e.params, failure) && check_value(line, e.value, failure);
}
bool check_values(const Cursor& line, Source& e, Failure& failure) {
    return check_params(line, e.params, failure) && check_value(line, e.dc.value, failure) &&
           check_value(line, e.ac_mag.value, failure) &&
           check_value(line, e.ac_phase.value, failure);
}
bool check_values(const Cursor& line, MutualInductor& e, Failure& failure) {
    return check_params(line, e.params, failure) && check_value(line, e.coupling, failure);
}
bool check_values(const Cursor&, SubcktCall&, Failure&) { return true; }
// Mosfet, Bjt, Diode, ControlledSource, OtherElement: only parameters
template <class Element>
bool check_values(const Cursor& line, Element& e, Failure& failure) {
    return check_params(line, e.params, failure);
}

// ------------------------------------------------------------ the line

// The last steps of every element line: its values are checked, the
// statement must end where the element ends, and the element is added to
// `list`, a list of `scope`.
template <class Element>
bool finish(const Cursor& line, Cursor& c, Scope& scope, RecordKind kind,
            std::vector<Element>& list, Element& element, Failure& failure) {
    if (!check_values(line, element, failure)) return false;
    Cursor next;
    if (!statement_ends(c, next)) return failure.at_place(messages::trailing_text(), next);
    c = next;
    scope.add(kind, list, std::move(element));
    return true;
}

} // namespace

bool read_element_line(Cursor& c, Scope& scope, Failure& failure) {
    const Cursor line = c;
    Span name;
    if (!read_name(c, name)) return failure.syntax(c);
    // Element names start with a letter: anything else is not an element.
    if (!is_ascii_letter(line.peek())) return failure.set(messages::syntax());

    char letter = ascii_lower(line.peek());
    switch (letter) {
    case 'r': {
        Passive r;
        r.name = name;
        return read_resistor(line, c, r, failure) &&
               finish(line, c, scope, RecordKind::Resistor, scope.resistors, r, failure);
    }
    case 'c': {
        Passive cap;
        cap.name = name;
        return read_capacitor(line, c, cap, failure) &&
               finish(line, c, scope, RecordKind::Capacitor, scope.capacitors, cap, failure);
    }
    case 'l': {
        Passive l;
        l.name = name;
        return read_inductor(line, c, l, failure) &&
               finish(line, c, scope, RecordKind::Inductor, scope.inductors, l, failure);
    }
    case 'v': {
        Source v;
        v.name = name;
        return read_source(line, c, "a voltage source", v, failure) &&
               finish(line, c, scope, RecordKind::VoltageSource, scope.voltage_sources, v,
                      failure);
    }
    case 'i': {
        Source i;
        i.name = name;
        return read_source(line, c, "a current source", i, failure) &&
               finish(line, c, scope, RecordKind::CurrentSource, scope.current_sources, i,
                      failure);
    }
    case 'm': {
        Mosfet m;
        m.name = name;
        return read_mosfet(line, c, m, failure) &&
               finish(line, c, scope, RecordKind::Mosfet, scope.mosfets, m, failure);
    }
    case 'q': {
        Bjt q;
        q.name = name;
        return read_bjt(line, c, q, failure) &&
               finish(line, c, scope, RecordKind::Bjt, scope.bjts, q, failure);
    }
    case 'd': {
        Diode d;
        d.name = name;
        return read_diode(line, c, d, failure) &&
               finish(line, c, scope, RecordKind::Diode, scope.diodes, d, failure);
    }
    case 'x': {
        SubcktCall x;
        x.name = name;
        return read_subckt_call(line, c, x, failure) &&
               finish(line, c, scope, RecordKind::SubcktCall, scope.subckt_calls, x, failure);
    }
    case 'e':
    case 'f':
    case 'g':
    case 'h': {
        ControlledSource source;
        source.name = name;
        source.kind = static_cast<char>(letter - 'a' + 'A');
        return read_controlled_source(line, c, source, failure) &&
               finish(line, c, scope, RecordKind::ControlledSource, scope.controlled_sources,
                      source, failure);
    }
    case 'k': {
        MutualInductor k;
        k.name = name;
        return read_mutual_inductor(line, c, k, failure) &&
               finish(line, c, scope, RecordKind::MutualInductor, scope.mutual_inductors, k,
                      failure);
    }
    default: {
        // A letter with no reader of its own: its nodes and parameters
        // are kept as written.
        OtherElement other;
        other.name = name;
        other.letter = letter;
        if (!read_nodes_params(c, other.nodes, other.params, failure)) return false;
        return finish(line, c, scope, RecordKind::OtherElement, scope.other_elements, other,
                      failure);
    }
    }
}

} // namespace spice
