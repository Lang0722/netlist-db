// The values of an element line, by kind, each with its name and where it is
// written: the one reader of them, for the elaboration and for the answers
// about an element. Which word of an R, C, L or M line is its model depends
// on the cards on the instance path of the line, so the line is read there.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "elab/rcl_line.h"
#include "models/mos_line.h"
#include "models/selector.h"
#include "spice/circuit.h"
#include "spice/eval.h"
#include "spice/netlist.h"

namespace spice {

struct ElementValue {
    enum class Form : std::uint8_t {
        Place,       // by its place, or after its word (`DC 1`): named by its place
        Key,         // `key=value`: named by its key as written
        Argument,    // an argument of the function of a V or I line, named by the function
        ArgumentKey, // `key=value` among them; a bare `R` is `R=0`
    };
    std::string_view name;
    ValueRef value;
    Span text; // where the value is written (an expression without its quotes)
    Form form = Form::Place;

    bool in_function() const { return form == Form::Argument || form == Form::ArgumentKey; }
};

// Of two values with one name, the later one counts (decks `elem_dup_kw`,
// `mos_kw_and_positional`).
struct ElementValues {
    // By the kind of the line, in this order:
    //   R, C, L     `r`, `c` or `l`; the numbers after it (`rcl_places`); the
    //               keys, each once (its last)
    //   V, I, P     `dc`, `ac`, `acphase`; the arguments of the function; the
    //               keys among them; the keys
    //   M           by place `l`, `w` (`w`, `l` with `.option wl`), `ad`, `as`,
    //               `pd`, `ps`, `nrd`, `nrs`; the keys
    //   D           `area`, `pj`; the keys
    //   Q, J        `area`; the keys
    //   X           the keys: the values passed and `m`
    //   E, F, G, H  the `gain` (linear), each `coefficient` (poly) or each
    //               `point`, x then y (pwl); the keys
    //   K           `k`; the keys
    //   other       the keys
    std::vector<ElementValue> values;
    // The model name, or the core of a K line; empty when the line has none
    std::string_view model;
    // R, C, L: its words as HSPICE reads them. No `r` (`c`) in `values` with
    // `rcl.model_after_value`.
    RclReading rcl;
    // V, I, P: the transient function (`pulse`) and the text of its arguments
    Span function = Span::none();
    Span function_text = Span::none();
    // E, F, G, H
    ControlledSourceDevice::Form form = ControlledSourceDevice::Form::Linear;
    // E, G: the controlling nodes, by pairs. F, H: the controlling voltage
    // sources. K: its inductors
    std::vector<Span> controls;
};

// The values of `line` at the end of `path`. `out` is cleared first; its
// lists keep their memory for the next line.
void element_values(const ElementLine& line, const InstancePath& path, const Selector& selector,
                    ElementValues& out);

// The values of an M line as `mos` reads it; `wl`: `.option wl`.
void mosfet_values(const MosLine& mos, bool wl, ElementValues& out);
// The name of the value `place` after the model of such a line, or empty: HSPICE reads eight
std::string_view mosfet_value_name(std::size_t place, bool wl);

// Whether `name` is a list, of which each number is one value: the `poly` of a C or L line, the
// `reluctance` and the `transformer_nt` of an L line, the `hb`, `hbac` and `snac` of a V, I or
// P line. Another name counts once in a line, and
// its last value is the one that HSPICE uses.
bool is_list_name(std::string_view name);

// Whether the value of the key `name` of `line` can be a word that is no parameter
// (`power=dbm` of a P line, `nodemap=i1o1` of a W line, `noise data=table` of an E line).
// On a T or U line, and for `l` and `m` of a W line, it is a number (decks
// `tline_undefined`, `wline_undefined`).
bool can_be_word(const ElementLine& line, std::string_view name);

// What `.option scale` multiplies the value `name` of a line by: the `scale` for a length, its
// square for an area, 1 for the others. `card` is the model card of the line, or null. HSPICE
// scales the sizes of an M line, of an R or C line with a card, and of a D line with a card of
// level 3 (decks `scale_*`), and the L and W of a J line (decks `jfet_scale*`).
double scale_factor(double scale, RecordKind kind, const Item<Model>* card, std::string_view name);

} // namespace spice
