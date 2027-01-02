// What the queries answer: plain data for display or JSON (json.h). Answers
// hold texts, not Syms or indexes, so they outlive the database.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "query/page.h"
#include "spice/output_plan.h"

namespace spice::dspf {
struct ReadError;
}

namespace spice::query {

struct Loc {
    std::string file;       // as the parser opened it
    std::uint32_t line = 0; // from 1
};

// A name and its value as written
struct NameText {
    std::string name;
    std::string text; // on one line, without quotes
};

// ---------------------------------------------------------------- errors

struct QueryError {
    enum class Kind {
        NotFound,
        BadArgument,
        SourceChanged,    // a file to read again changed since the load
        SourceUnreadable, // a file to read again cannot be read
        OverLimit,        // the answer needs more than a limit of the load holds
    };
    Kind kind = Kind::BadArgument;
    std::string message;
    // NotFound: what was looked for (`net in `top``), the name asked, and the
    // close names; the message says all three.
    std::string what;
    std::string name;
    std::vector<std::string> suggestions;
};

// `not_found`, `bad_argument`, ...
const char* kind_name(QueryError::Kind kind);

// The next four set `error` and return false, as the query does.
// "no `what` named `name`", with the close names
bool not_found(QueryError& error, std::string_view what, std::string_view name,
               std::vector<std::string> suggestions);
bool bad_argument(QueryError& error, std::string message);
bool query_failed(QueryError& error, QueryError::Kind kind, std::string message);
// The DSPF `path` cannot be read again: `source_changed` when it changed
// since the load, else `source_unreadable`
bool dspf_unread(QueryError& error, std::string_view path, const dspf::ReadError& why);

// --------------------------------------------------------------- answers

// The order of `list_subckts`
enum class SubcktSort {
    Name,    // by qualified name, in any letter case
    Copies,  // most copies first; the definitions with no number last
    Devices, // most devices (in the definition itself) first
};

// `name`, `copies` or `devices`, in any letter case
bool read_subckt_sort(std::string_view text, SubcktSort& sort, QueryError& error);

// One definition in `list_subckts`
struct SubcktRow {
    std::string name; // the qualified name (`outer>cell`)
    std::size_t ports = 0;
    // Element lines of the definition itself that are not X lines
    std::size_t devices = 0;
    // X lines that bind to it on some path from the root, or where an
    // unreached definition was checked
    std::size_t x_lines = 0;
    // Instances in the expanded hierarchy (0: not used), `m` not multiplied in
    bool has_copies = false;
    std::uint64_t copies = 0;
    // Why `copies` has no number, or a caveat on it
    std::string copies_note;
    Loc loc;
};

// An X line that calls a definition, in `instances_of`
struct InstanceRef {
    std::string parent;   // the qualified name of the definition that holds the line
    std::string instance; // the name of the X line
    Loc loc;
    std::vector<NameText> overrides; // the parameters of the line, but for `m`
    // As written; never multiplied into the copies
    bool has_m = false;
    std::string m;
    // The copies of the parent on the paths where the line binds to the
    // definition (0 in an unreached parent)
    bool has_copies = false;
    std::uint64_t copies = 0;
    // A second definition of the subckt or parent, `m` <= 0, a name of more
    // than one line
    std::vector<std::string> caveats;
};

// A `.connect node1 node2` statement
struct ConnectStatement {
    std::string node1; // as written
    std::string node2;
    Loc loc;
    std::uint32_t alter = 0; // the `.alter` block, from 1; 0: the first run
    bool in_if = false;
};

struct DeviceGroup {
    std::string type; // `resistor`, `mosfet`, ..., or the letter of a type with no reader
    std::size_t count = 0;
    std::vector<std::string> models; // each once, in the order of their first use
};

// The X lines of a definition that call one subckt name
struct ChildCall {
    std::string subckt; // as the X lines write it
    std::size_t x_lines = 0;
    // Qualified names of the definitions these lines bind to on the paths
    // from the root (one line can bind differently on different paths), or
    // where an unreached definition was checked
    std::vector<std::string> binds_to;
    // On some path (or checked context) no definition of the name is visible
    bool unresolved = false;
};

struct ElementBrief {
    std::string name;
    std::string kind;   // `resistor`, `mosfet`, `instance`, ..., or a letter
    std::string model;  // empty: none
    std::string callee; // the subckt name of an X line, as written; empty: none
    Loc loc;
};

// The DSPF parasitics of one definition, in `SubcktInfo::parasitics`
struct DefParasitics {
    std::size_t nets = 0; // the `*|NET` blocks
    // Not in `devices_by_type` nor `elements`
    std::uint64_t resistors = 0;
    std::uint64_t capacitors = 0;
};

// The answer of `subckt_info`
struct SubcktInfo {
    std::string name; // the qualified name (`outer>cell`)
    Loc loc;
    std::vector<std::string> ports;
    std::vector<NameText> defaults; // of the `.subckt` line
    std::vector<NameText> params;   // the `.param` statements of the body (first run)
    // `f(a,b)` and its body (first run)
    std::vector<NameText> funcs;
    std::vector<DeviceGroup> devices_by_type; // not the X lines; most first
    std::vector<ChildCall> children;          // in order of their first line
    // As in `SubcktRow`
    std::size_t x_lines = 0;
    bool has_copies = false;
    std::uint64_t copies = 0;
    std::string copies_note;
    std::vector<std::string> caveats;
    // First run, in order, without the parasitics of an included DSPF
    Paged<ElementBrief> elements;
    // Of an included DSPF whose `*|NET` blocks are in this definition
    bool has_parasitics = false;
    DefParasitics parasitics;
    // In deck order, with those of `.alter` blocks
    std::vector<ConnectStatement> connects;
};

// A pin of an element and the net on it
struct PinNet {
    // `d g s b`, `c b e s`, `p n`, `1 2`, `e1`... (MOSFET nodes after the 4th),
    // the port name (X line), or `n1`... (no reader or no port names)
    std::string role;
    std::string net; // as written
    // The node HSPICE keeps when `.connect` joins `net` to it (`0` for
    // ground); empty otherwise, and then not in the JSON
    std::string joined_net;
};

// The answer of `element_info`: one element, as written
struct ElementInfo {
    std::string path;         // the instance path, in lower case
    std::string kind;         // `resistor`, `mosfet`, `instance`, ..., or a letter
    std::string def;          // the qualified name of the definition that holds the element
    std::vector<PinNet> pins; // in the order of the line
    std::string model;        // empty: none
    std::string callee;       // the subckt name of an X line, as written; empty: none
    // The definition the X line binds to on this path; empty when none is visible
    std::string binds_to;
    // As written; R, C and L words read as `resolve_element` does
    // (`R1 1 0 rval 0.004` with no `.model rval`: `r=rval`, `tc1=0.004`)
    std::vector<NameText> params;
    Loc loc;
    std::vector<std::string> caveats;
};

// The answer of `subckt_text`: the text of a definition, as written
struct SubcktText {
    std::string name;             // the qualified name (`outer>cell`)
    Loc loc;                      // of the `.subckt` (or `.macro`) line
    std::uint32_t first_line = 0; // of this page
    // From `.subckt` to `.ends`, without line ends, nested definitions too
    Paged<std::string> lines;
    // What the text does not show (included files), or a missing `.ends`
    std::vector<std::string> caveats;
};

// A value of a device: a number, or a text that has none: an expression that only a simulator
// computes (its names are those of the instance), or a word (`kind=fast`)
struct DeviceValue {
    std::string name; // in lower case
    bool is_number = true;
    double number = 0;
    std::string text;
    std::vector<double> list; // of a list (`poly`): its numbers, and `number` is the first one
};

// A device of the flat circuit, as the circuit has it (spice/circuit.h)
struct DeviceRow {
    std::string path; // `x1.xinv.m3`, in lower case
    std::string kind; // as in `ElementInfo`; `instance`: an X line that makes no instance
    // The full names of its nodes in lower case, in the order of the line: the pins with one
    // name are joined
    std::vector<std::string> nodes;
    std::vector<std::string> pins; // on each of the nets that were asked: `s, b`
    // Its model card, for a MOSFET the bin; for an `instance` the subckt. Empty: none
    std::string model;
    std::string model_type; // `nmos`; empty: the deck has no card of the model
    double m = 1;           // of the line, times those of the instances above
    std::vector<DeviceValue> params;
    // V, I, P: the function of time (`pulse`; empty: none). E, F, G, H: the form, `linear`,
    // `poly`, `pwl`, `behavioral`, `laplace`, ... (ControlledSource::Form of spice/tree.h)
    std::string function;
    std::string form;
    // The arguments of the function; the numbers of the form
    std::vector<double> values;
    std::size_t denominator = 0; // `laplace`, `pole`, `ztrans`: where it starts in `values`
    // F, H: the voltage sources that control it. K: its inductors. Empty: not found
    std::vector<std::string> controls;
};

// The answer of `devices`
struct Devices {
    std::vector<std::string> nets; // the full names of those that were asked
    Paged<DeviceRow> devices;
    std::vector<std::string> caveats;
};

// ---------------------------------------------------------------- overview

// One item of `diagnostics`
struct DiagnosticRow {
    std::string level; // `error`, `warning` or `info`
    std::string code;  // `syntax_error`, ...
    std::string message;
    bool has_loc = false;
    Loc loc;
};

// How the `*|I` records of a back-annotated DSPF fit the netlist, in
// `DspfFile::instance_pins`
struct DspfPins {
    std::size_t records = 0; // the `*|I` records of the `*|NET` blocks
    // Those whose path names an element below the scope and whose pin is a
    // terminal of it (diagnostics `dspf_path_instance_missing`,
    // `dspf_device_missing`, `dspf_pin_unknown` give the others)
    std::size_t resolved = 0;
};

// One DSPF file, in `Summary::dspf`
struct DspfFile {
    std::string file; // as the deck names it
    // `included` (read as netlist text) or `sim_dspf` (only its `*|NET`
    // blocks give parasitics to a pre-layout netlist)
    std::string mode;
    // The scope of `.option sim_dspf="<scope> <file>"` as written: an
    // instance path (`top` may stand for `xtop`) or a subckt name. Empty: the
    // top level, or an included DSPF.
    std::string scope;
    std::string subckt;   // the definition that gets the parasitics; empty: the top level
    std::size_t nets = 0; // the `*|NET` blocks
    std::uint64_t resistors = 0;
    std::uint64_t capacitors = 0;
    // Blocks that give no parasitics (diagnostics `dspf_net_unmatched`,
    // `dspf_path_instance_missing`, `dspf_path_net_missing`)
    std::size_t unmatched_nets = 0;
    // Blocks named by a path to a net of an instance below the scope (`XB0/mid`)
    std::size_t nets_below = 0;
    // `sim_dspf`: blocks HSPICE does not expand, as a `*|I` record names a
    // missing element; their nets get only the `*|NET` total capacitance.
    std::size_t nets_not_expanded = 0;
    // `sim_dspf`: given when a name holds the divider or a record does not resolve
    bool has_instance_pins = false;
    DspfPins instance_pins;
};

// The answer of `summary`
struct Summary {
    std::size_t files = 0; // a file read whole and as `.lib` sections counts once
    // Of the first run, nested ones and second definitions of a name too
    std::size_t definitions = 0;
    std::size_t alter_definitions = 0;
    // `top-level`, `subckt:<name>` (the top the load named) or `none`
    std::string root;
    std::size_t top_level_instances = 0; // X lines of the top level (first run)
    // Of the first run, `m` not multiplied in
    bool has_expanded = false;
    std::map<std::string, std::uint64_t> expanded_devices; // by type: `resistor`, `mosfet`, ...
    std::uint64_t expanded_instances = 0;
    // Why there are no totals, or their caveats, joined by `; `
    std::string expanded_note;
    // Of included DSPF files, by type (not in `expanded_devices`)
    std::map<std::string, std::uint64_t> expanded_parasitics;
    std::map<std::string, std::uint64_t> analyses; // of the first run, by kind: `dc`, `tran`, ...
    std::string parhier;               // `.option parhier` of the first run: `global` or `local`
    std::size_t diagnostics_count = 0; // of all levels
    std::size_t errors = 0;
    // What the deck names and does not have, each once (diagnostics
    // `file_unreadable`, `unresolved_subckt`, `unresolved_model`)
    std::size_t missing_files = 0;
    std::size_t missing_subckts = 0;
    std::size_t missing_models = 0;
    std::size_t alter_runs = 0; // the runs after the first one
    // Included (a `*|DSPF` line in the first 50 lines) and `.option sim_dspf`
    std::vector<DspfFile> dspf;
    // In deck order, with those of `.alter` blocks
    std::vector<ConnectStatement> top_level_connects;
};

// -------------------------------------------------------------- parameters

// How a step of the chain of a value defines it
enum class StepKind : std::uint8_t {
    // On the X line of the instance: evaluated in that instance, except the
    // overridden name itself, looked up in the parent
    InstanceOverride,
    LocalParam,    // a `.param` in the body of the instance's definition
    SubcktDefault, // a default on the `.subckt` line
    GlobalParam,   // a top-level `.param`
    // The first value that a sweep or a `.data` block gives to a parameter that
    // no `.param` defines
    Sweep,
    ParamFunction, // a call of a `.param` function
    ElementParam,  // on the element line itself (R value, `w=`, `dc`, ...)
    ModelParam,    // a `.model` item, evaluated in the card's definition
    // Given by HSPICE or a command: `temper` (first `.temp`, else 25), AC
    // phase 0, DC 0 of a source with none
    Builtin,
};

// One definition that took part in a value
struct ChainStep {
    StepKind kind = StepKind::Builtin;
    // The lower-case instance path of the scope of the definition: empty for
    // the top level; for an override, the instance the line makes; for an
    // element parameter, the element; for the definition the load named as
    // top (and those around it), its name in parentheses: `(outer>deep)`
    std::string scope;
    std::string name; // the name the step defines (the function's, for a function)
    std::string text; // as written, on one line (a function: `f(a,b) = body`)
    bool has_value = false;
    double value = 0;
    bool has_loc = false;
    Loc loc;
};

// The value of one parameter, or why it has none
struct Resolved {
    std::string name; // as first spelled
    // None exactly when `unresolved` says why: no number is ever guessed.
    bool has_value = false;
    double value = 0;
    std::string unresolved;
    // The definitions that gave the value, depth first, each once: a name's
    // winner before the names its text uses.
    std::vector<ChainStep> chain;
    // Statistical nominal values, `temper`, `.alter` changes, sweeps, ...
    std::vector<std::string> caveats;
};

// The answer of `resolve_element`
struct ElementParams {
    std::string path; // the instance path, in lower case
    std::string kind; // `resistor`, `mosfet`, `instance`, ..., or a letter
    // Empty when none. For R, C and L a word is a model only when a card of
    // that name is visible (deck `res_model`).
    std::string model;
    // `r`, `c` or `l`; or `dc`, the function, `ac`, `acphase` of a source;
    // then the other parameters in order, each once (the last value wins)
    std::vector<Resolved> params;
    std::vector<std::string> caveats; // for the element as a whole
};

struct ModelCard {
    std::string name; // in its first spelling (`nch.1` for a bin)
    std::string type; // as written (`nmos`, `r`, ...)
    std::string def;  // the definition that holds the card (`(top level)`)
    // Where its parameters are evaluated: the instance of `def` on the
    // element's path (as `ChainStep::scope`)
    std::string scope;
    Loc loc;
    std::size_t params_total = 0; // the `key=value` items of the card
};

// One range of a bin that holds a MOSFET, in `BinChoice::ranges`
struct BinRange {
    // `l`, `w` (of one finger, W/NF, unless `WNFLAG=0` on the line or
    // `.option wnflag=0`), `nfin` or `wsheet` (level 72)
    std::string name;
    double value = 0; // the MOSFET's size
    // `lmin`/`lmax`..., after `.option scalm` (not fin counts):
    // `min <= value < max`, with 2e-15 relative tolerance below a limit
    double min = 0;
    double max = 0;
};

// How the card of a MOSFET was chosen, as models/selector.h does
struct BinChoice {
    // `exact` (the line's model name), `bin` (the first `name.N` in deck order
    // that holds the MOSFET), or empty; each level of the path is tried, from
    // the MOSFET's up.
    std::string by;
    // L and W (default `.option defl`, `defw`) times `.option scale`, and NF
    // (default 1). None when one of the size values cannot be computed.
    bool has_size = false;
    double l = 0;
    double w = 0;
    double nf = 0;
    std::vector<BinRange> ranges; // for `by` = `bin`
    // Bins of the name that do not hold the MOSFET: at levels below the
    // card's, and before it at its level
    std::size_t bins_passed = 0;
};

// The answer of `resolve_model`
struct ModelParams {
    std::string path;  // of the element, in lower case
    std::string kind;  // `mosfet`, `resistor`, `diode`, ...
    std::string model; // the model name of the line, as written
    // The card used on this path; none exactly when `unresolved` says why
    bool has_card = false;
    ModelCard card;
    std::string unresolved;
    // For a MOSFET, also when no card was found
    bool has_selection = false;
    BinChoice selection;
    // The card's items in order, evaluated where the card is defined; or the
    // names asked for (a name the card does not set has no value)
    Paged<Resolved> params;
    std::vector<std::string> caveats;
};

// ------------------------------------------------------------------- nets

// Which nodes `net_info` lists
enum class NetView : std::uint8_t {
    // With an included DSPF: every node of the `*|NET` block, no parasitics
    Logical,
    // The nodes as written, with the parasitic R and C
    Physical,
};

// `logical` or `physical`, in any letter case
bool read_net_view(std::string_view text, NetView& view, QueryError& error);

// The parasitics of one `*|NET` block
struct Parasitics {
    std::string file; // as the deck names it
    // On the `*|NET` line (farads)
    bool has_total_cap = false;
    double total_cap = 0;
    // Ohms; no sum when a value is not a number. 0 for a block HSPICE does
    // not expand (a `*|I` record names a missing element).
    std::uint64_t r_count = 0;
    bool has_r_sum = false;
    double r_sum = 0;
    // Farads, as `r_sum`. For a block HSPICE does not expand: the one
    // capacitor of `total_cap` it writes instead.
    std::uint64_t c_count = 0;
    bool has_c_sum = false;
    double c_sum = 0;
    std::uint32_t pins = 0; // `*|P` and `*|I` lines
    std::vector<std::string> caveats;
    // The block is of another level: its name as written (`XB0/mid`, or the
    // top-most name of a net that ports join) and that level's path (empty:
    // the root)
    bool from_other_level = false;
    std::string dspf_net;
    std::string dspf_scope;
};

// One pin on a net, in `net_info`
struct Conn {
    std::string element; // as written
    std::string kind;    // `resistor`, `mosfet`, `instance`, ..., or a letter
    // As `PinNet::role`, the port name taken from the definition bound on
    // this path
    std::string pin_role;
    std::string callee; // the subckt name of an X line, as written; empty: none
    // As written; physical view only
    std::string node;
};

// The answer of `net_info`: the pins on one net of one instance
struct NetInfo {
    std::string scope; // the instance path of the scope, in lower case (empty: the root)
    std::string def;   // the qualified name of the definition of the scope
    std::string net;   // as first spelled
    bool is_port = false;
    bool is_global = false; // a `.global` name: the same net at every level
    // `0`, `gnd`, `gnd!`, `ground`, any case: one net at every level
    bool is_ground = false;
    // An element with no reader may touch the net, or a load error hides nodes
    // of a line of the definition: the list can miss pins.
    bool connectivity_incomplete = false;
    std::vector<std::string> incomplete_due_to; // those elements
    std::size_t total = 0;                      // the pins on the net in this scope
    Paged<Conn> connections;                    // in line order
    // From an included DSPF of the definition or a `sim_dspf` file
    bool has_parasitics = false;
    Parasitics parasitics;
    std::vector<std::string> caveats;
};

// Which way `trace_net` follows a net
enum class TraceDir : std::uint8_t {
    Down, // from a net into the instances whose X lines have a pin on it
    Up,   // from a port of the scope to the net of the parent on that pin
    Both, // both, from every net reached
};

// `down`, `up` or `both`, in any letter case
bool read_trace_dir(std::string_view text, TraceDir& direction, QueryError& error);

// One step of a net through a port, in `trace_net`
struct Hop {
    std::string from_scope;
    std::string from_net;
    std::string via_instance; // the instance whose port the step goes through
    std::string to_scope;
    std::string to_net;
    bool up = false;         // to the parent; else down, into an instance
    std::uint32_t depth = 0; // steps from the start net
    // As `NetInfo::connectivity_incomplete`, for `to_net` in `to_scope`
    bool connectivity_incomplete = false;
};

// The answer of `trace_net`: where a net goes through ports
struct NetTrace {
    std::string scope;
    std::string net;
    Paged<Hop> hops; // nearest first
    // Stopped at its step limit before its depth; `hops.total` counts the
    // steps found.
    bool truncated = false;
    // As `NetInfo::connectivity_incomplete`, for any net of the trace
    bool connectivity_incomplete = false;
    std::vector<std::string> incomplete_due_to; // as instance paths
    std::vector<std::string> caveats;
};

// ---------------------------------------------------------------- signals
//
// The names in these answers are full names from the root, in lower case. What differs only in the
// numbers of its names is one row (patterns.h): `x{i}.y` with the range `i=0..31`; a name alone has
// the ranges in it: `x{0..31}.y`.

// Which way `trace_signal` goes from a net
enum class SignalDir : std::uint8_t {
    Back,    // to what decides it
    Forward, // to what follows it
};

// `back` or `forward`, in any letter case
bool read_signal_dir(std::string_view text, SignalDir& direction, QueryError& error);
// Whether a trace goes on through each register: `through`, or `stop` (empty: the same)
bool read_register_rule(std::string_view text, bool& goes_through, QueryError& error);

// One step of a signal: a net, and what gives it its voltage
struct SignalRow {
    std::uint32_t step = 0; // from 1; resistors and sources between two nets do not count
    std::string net;
    // The instance that is the step, with its subckt `cell` and the port `pin` on the net. Or the
    // instance that has the devices of the step (empty: the root), which are of the type `through`:
    // `transistors`, `pass transistor`, `resistor`, ...
    std::string by;
    std::string cell;
    std::string pin;
    std::string through;
    // The net follows `from` only through a state. Made of transistors, the state is on the nets
    // `holds` too.
    bool is_register = false;
    std::vector<std::string> holds;
    bool inverts = false;
    // The pins that the signal comes in by, with their nets: of `cell`, or of the devices
    // (`m3.g`). Forward and on the way to a net only that of the signal
    std::vector<std::pair<std::string, std::string>> from;
    std::string range;     // `i=0..31, j=0..7`; empty for one step
    std::size_t count = 1; // the steps that are in the row
};

// Where a trace ends, by the kind of the end
struct SignalEnds {
    // `register`, `source` (a V or I line), `port` (of the root), `supply` (the signal switches
    // it), `undriven`, `constant` (its gates are on supplies), `inside` (it goes into a cell, and
    // no pin of it follows it), `unread`, `unknown` (the deck does not have the subckt), `depth`
    std::string end;
    std::size_t count = 0;
    std::vector<std::string> at; // pins, sources or nets, as patterns: `x{0..31}.xff.d`
};

// The answer of `trace_signal`
struct SignalTraceInfo {
    std::string net;
    // `back`, `forward`, or `path`: from `net` to the net `to`
    std::string direction;
    std::string to;
    bool is_found = false; // `path`: there is a way
    // `path`: whether `to` goes down when `net` goes up, where that is known
    bool has_sense = false;
    bool inverts = false;
    Paged<SignalRow> steps;    // nearest first; on a path in its order
    std::size_t all_steps = 0; // that are in the rows of all pages
    std::vector<SignalEnds> ends;
    std::vector<std::string> supplies; // of the transistors of the steps, without the ground
    bool truncated = false;            // it stopped before its end: there are too many steps
    std::vector<std::string> caveats;
};

// The pins of one kind on a net: of the devices of one model, or of the instances of a small cell
// (one that is a single step of `trace_signal`, as a gate)
struct NetPins {
    std::string kind;  // `mosfet`, `resistor`, ...; of a small cell empty
    std::string model; // or the subckt; empty for none
    std::string pin;
    std::uint64_t count = 0;
    std::string first;   // one of them: `x1.m3`
    bool drives = false; // of a small cell: the pin is an output
};

// A line of one level with pins on the net: a device, or an instance that has some in it
struct NetPart {
    std::string name;  // of many lines that no few ranges name, the first one
    std::string kind;  // of a device; empty for an instance
    std::string model; // or the subckt
    // `vdd`; `s, b` or `a[{0..7}]` for more than one. None for the subckt that an extraction has
    // for the wires of the net: its pins are pieces of it
    std::string pin;
    std::uint64_t pins = 0; // of devices, in each one of the row
    std::string range;      // empty for one line, and for many that `name` is the first of
    std::size_t count = 1;  // the lines that are in the row
};

// The answer of `net_summary`
struct NetSummary {
    std::string net;
    std::string supply; // `power` or `ground`; empty: a signal
    // Other names of the net where it is named, as patterns: what joins them is a wire
    std::vector<std::string> names;
    std::uint64_t pins = 0;  // of devices, in the instance asked and below
    std::uint64_t wires = 0; // the resistors that are a wire of the net; they are not in `pins`
    bool has_outside = false;
    std::uint64_t outside = 0;    // the pins outside of the instance asked
    std::vector<NetPins> devices; // the most pins first
    std::vector<NetPins> cells;
    std::string level;    // the instance whose lines are `parts`; empty: the root
    Paged<NetPart> parts; // the most pins first
    std::vector<std::string> caveats;
};

// Pins with their nets. Of a bus, one pair: `d[{0..7}]` and `n{8..15}`
struct PinGroup {
    // Of the ports of a cell `in`, `out`, `inout`, `supply` or `unused` (no device is on it in
    // there); of the pins of a device `pins`
    std::string role;
    std::vector<std::pair<std::string, std::string>> pins;
};

// A line of a level: an instance of a cell, or a device
struct LevelLine {
    std::string name;
    std::string kind;              // of a device; empty for an instance
    std::string model;             // or the subckt
    std::uint64_t transistors = 0; // in an instance
    std::vector<PinGroup> pins;
    // The sizes and the value of a device, computed; the parameters of an instance as written
    std::vector<DeviceValue> params;
    std::string range;
    std::size_t count = 1; // the lines that are in the row
};

// The lines of a level of one cell or model
struct LevelKind {
    std::string kind; // as in LevelLine
    std::string model;
    std::size_t count = 0;
    std::uint64_t transistors = 0; // in each instance
};

// The answer of `level_info`. The names of `lines` are those in the instance; `ports` have the
// full names of the nets outside
struct LevelInfo {
    std::string path; // empty: the root
    std::string cell;
    std::uint64_t transistors = 0; // in it and below
    std::size_t nets = 0;          // its own, without the ports
    std::vector<PinGroup> ports;
    std::vector<LevelKind> kinds; // the largest first
    // Left out of `lines`: what an extraction wrote of the wires
    std::size_t wire_resistors = 0;
    std::size_t wire_capacitors = 0;
    // The instances with the most transistors first, then the devices
    Paged<LevelLine> lines;
    std::size_t all_lines = 0; // that are in the rows of all pages
    std::vector<std::string> caveats;
};

// What a loop of an analysis changes
struct LoopTarget {
    std::string kind; // `parameter`, `source`, `temperature`, `frequency`, `time` or `run`
    std::string name; // as written; of a source its instance path; empty: the line has none
};

// One loop of an analysis
struct LoopRow {
    // How the line writes the points: `step`, `lin`, `dec`, `oct`, `poi`, `data`, `monte`,
    // `list` (`monte=list(...)`) or `optimize`
    std::string kind;
    std::vector<LoopTarget> changes;
    std::uint64_t points = 0; // 0: the netlist does not say it (`optimize`, rows in files)
    // The values at the first and at the last point, one for each of `changes`
    std::vector<double> first;
    std::vector<double> last;
    // The values at each point, where the deck lists them: `poi`, `data`, `list`
    std::vector<std::vector<double>> rows;
    // `data`: the block
    std::string block;
    Loc block_loc;
};

// An `.op`, `.dc`, `.ac` or `.tran` line
struct AnalysisRow {
    struct Interval {
        double step = 0;
        double stop = 0;
    };

    std::string kind; // `op`, `dc`, `ac` or `tran`
    std::string text; // the line, on one line
    Loc loc;
    std::vector<double> times; // op: the operating points after the one at 0
    // tran: the times of the results, from `start` on (none with `data=`: a loop has them)
    std::vector<Interval> intervals;
    double start = 0;
    bool uic = false;
    std::vector<LoopRow> loops; // the inner loop first
};

// A `.print`, `.probe`, `.plot` or `.graph` line
struct OutputRow {
    std::string command;                // `print`, ...
    std::string analysis;               // the one whose results it gives: `tran`
    std::vector<std::string> variables; // `v(a,b)`, `y=par('v(a)*2')`: a parameter is a number
    Loc loc;
};

// A `.meas` line
struct MeasureRow {
    struct Part {
        std::string kind; // `trig`, `targ`, `find`, `when`, `max`, `param`, ...
        std::vector<std::string> variables;
        std::vector<MeasureNumber> values;
    };

    std::string result; // its name
    std::string analysis;
    bool continuous = false; // `tran_cont`
    std::vector<Part> parts;
    std::string text; // the line, on one line
    Loc loc;
};

// The answer of `analyses`: what the first run of the deck simulates, prints and measures. Each
// list is in netlist order.
struct Analyses {
    std::vector<double> temperatures; // the deck runs at each of them
    Paged<AnalysisRow> analyses;
    Paged<OutputRow> outputs;
    Paged<MeasureRow> measures;
    // The lines that HSPICE rejects, which are not in the lists, or reads in a way of its own; what
    // it leaves out of an output line; the lines of the `.alter` blocks
    std::vector<std::string> caveats;
};

} // namespace spice::query
