// What the queries answer: plain data, ready to be shown or written as
// JSON (json.h). An answer holds texts, not Syms or indexes: it stays
// valid without the database.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "query/hier.h"

namespace spice::query {

// A line of a file
struct Loc {
    std::string file; // as the parser opened it
    std::uint32_t line = 0; // from 1
};

// A name and its value as the deck writes it
struct NameText {
    std::string name;
    std::string text; // on one line, without quotes
};

// ---------------------------------------------------------------- errors

// A query that cannot be answered
struct QueryError {
    enum class Kind {
        NotFound,         // nothing has the name that was asked for
        BadArgument,      // an argument has a value that the query does not accept
        SourceChanged,    // a file must be read again, and it changed since the load
        SourceUnreadable, // a file must be read again, and it cannot be read
        OverLimit,        // the answer needs more than a limit of the load holds
    };
    Kind kind = Kind::BadArgument;
    std::string message;
    // NotFound: what was looked for (`net in `top``), the name that was
    // asked, and the names that are close. The message says all three.
    std::string what;
    std::string name;
    std::vector<std::string> suggestions;
};

// The name of a kind in answers: `not_found`, `bad_argument`, ...
const char* kind_name(QueryError::Kind kind);

// Sets `error` to "no `what` named `name`", with the names that are close.
// Returns false, as the query does.
bool not_found(QueryError& error, std::string_view what, std::string_view name,
               std::vector<std::string> suggestions);
// Sets `error` to a bad argument. Returns false.
bool bad_argument(QueryError& error, std::string message);
// Gives the "not found" error `error` the suggestions `suggestions` in
// place of its own.
void suggest_instead(QueryError& error, std::vector<std::string> suggestions);
// Sets `error` to an error of kind `kind` with no suggestion. Returns
// false.
bool query_failed(QueryError& error, QueryError::Kind kind, std::string message);

// ----------------------------------------------------------------- pages

// Which part of a list to answer
struct Page {
    static constexpr std::size_t kDefaultLimit = 50;

    std::size_t limit = kDefaultLimit; // 0 gives no item, only the total
    // The `next_cursor` of the page before (a decimal offset), when
    // `has_cursor`; else this is the first page
    bool has_cursor = false;
    std::string cursor;
};

// One page of a list
template <class T>
struct Paged {
    std::vector<T> items;
    std::size_t total = 0; // the items of the whole list
    // The cursor of the next page, when `has_next`; else this is the last
    // page
    bool has_next = false;
    std::string next_cursor;
};

// The items [first, last) of a list: one page of it
struct PageRange {
    std::size_t first = 0;
    std::size_t last = 0;
    std::size_t total = 0;
};

// Sets `range` to the page `page` of a list of `total` items. False, with
// `error`, for a cursor that is not an offset.
bool page_range(std::size_t total, const Page& page, PageRange& range, QueryError& error);

// A page with the size and the cursor of `range`, and no items yet
template <class T>
Paged<T> paged(const PageRange& range, const Page& page) {
    Paged<T> result;
    result.items.reserve(range.last - range.first);
    result.total = range.total;
    result.has_next = page.limit > 0 && range.last < range.total;
    if (result.has_next) result.next_cursor = std::to_string(range.last);
    return result;
}

// --------------------------------------------------------------- answers

// The order of the answer of `list_subckts`
enum class SubcktSort {
    Name,    // by qualified name, in any letter case
    Copies,  // most copies first; the definitions with no number last
    Devices, // most devices (in the definition itself) first
};

// Sets `sort` to the order that `text` names: `name`, `copies` or
// `devices`, in any letter case.
bool read_subckt_sort(std::string_view text, SubcktSort& sort, QueryError& error);

// One definition in the answer of `list_subckts`
struct SubcktRow {
    std::string name; // the qualified name (`outer>cell`)
    std::size_t ports = 0;
    // The devices of the definition itself: its element lines that are
    // not X lines
    std::size_t devices = 0;
    // The X lines of the deck that call this definition on some instance
    // path from the root. An X line in a definition that the root does
    // not reach counts when it binds to this definition where that
    // definition was checked. No number when the hierarchy was not
    // analysed (diagnostic `hierarchy_too_large`).
    bool has_x_lines = false;
    std::size_t x_lines = 0;
    // The instances in the expanded hierarchy (0: not used). `m` is not
    // multiplied in. When there is no number, `copies_note` says why.
    bool has_copies = false;
    std::uint64_t copies = 0;
    // Why `copies` has no number (no top-level instances, a call cycle,
    // an overflow, a definition that is not used), or a caveat on it.
    // Empty: nothing to say.
    std::string copies_note;
    Loc loc;
};

// An X line that calls a definition: one item of the answer of
// `instances_of`
struct InstanceRef {
    std::string parent;   // the qualified name of the definition that holds the line
    std::string instance; // the name of the X line
    Loc loc;
    std::vector<NameText> overrides; // the parameters of the line, but for `m`
    // The `m` of the line as the deck writes it, when `has_m`. It is
    // reported, never multiplied into the copies.
    bool has_m = false;
    std::string m;
    // The instances of the definition that this line makes in the
    // expanded hierarchy: the copies of the parent on the instance paths
    // where the line binds to the definition (0 in a parent that the root
    // does not reach).
    bool has_copies = false;
    std::uint64_t copies = 0;
    // What makes the answer less certain: a second definition of the
    // subckt or of the parent, `m` <= 0, a name of more than one line
    std::vector<std::string> caveats;
};

// A `.connect node1 node2` statement: HSPICE evaluates the two nodes as
// one node. The joined net keeps `node1` of its first statement.
struct ConnectStatement {
    std::string node1; // as the deck writes it
    std::string node2;
    Loc loc;
    // The `.alter` block (from 1) that holds the statement: it joins the
    // nodes in the later runs only. 0: the first run.
    std::uint32_t alter = 0;
    // The statement is in a branch of an `.if` block. HSPICE applies it
    // only when it takes the branch.
    bool in_if = false;
};

// The devices of one type in a definition
struct DeviceGroup {
    std::string type; // `resistor`, `mosfet`, ..., or the letter of a type with no reader
    std::size_t count = 0;
    std::vector<std::string> models; // each once, in the order of their first use
};

// The X lines of a definition that call one subckt name
struct ChildCall {
    std::string subckt; // as the X lines write it
    std::size_t x_lines = 0;
    // The hierarchy was analysed (else diagnostic `hierarchy_too_large`):
    // the two fields below have values.
    bool analysed = false;
    // The qualified names of the definitions that these lines bind to on
    // the instance paths from the root. HSPICE binds an X line along the
    // instance path, so one line can bind to different definitions on
    // different paths. In a definition that the root does not reach: the
    // bindings in the contexts where it was checked.
    std::vector<std::string> binds_to;
    // On some instance path from the root (or in some context where the
    // definition was checked), no definition of the name is visible.
    bool unresolved = false;
};

// One element line, in brief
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
    // The parasitic R and C lines in them (not in `devices_by_type`, nor
    // in `elements`)
    std::uint64_t resistors = 0;
    std::uint64_t capacitors = 0;
};

// The answer of `subckt_info`: one definition
struct SubcktInfo {
    std::string name; // the qualified name (`outer>cell`)
    Loc loc;
    std::vector<std::string> ports;
    std::vector<NameText> defaults; // of the `.subckt` line
    std::vector<NameText> params;   // the `.param` statements of the body (first run)
    // The `.param` functions of the body (first run): `f(a,b)` and its body
    std::vector<NameText> funcs;
    std::vector<DeviceGroup> devices_by_type; // not the X lines; most first
    std::vector<ChildCall> children;          // in the order of the first line of each
    // As in `SubcktRow`
    bool has_x_lines = false;
    std::size_t x_lines = 0;
    bool has_copies = false;
    std::uint64_t copies = 0;
    std::string copies_note;
    // What makes the answer less certain (a second definition of the
    // name, element names of more than one line)
    std::vector<std::string> caveats;
    // The element lines of the first run, in order, without the parasitic
    // R and C of an included DSPF
    Paged<ElementBrief> elements;
    // The parasitics of an included DSPF whose `*|NET` blocks are in this
    // definition, when `has_parasitics`
    bool has_parasitics = false;
    DefParasitics parasitics;
    // The `.connect` statements of the body, in the order of the deck,
    // with those of `.alter` blocks
    std::vector<ConnectStatement> connects;
};

// A pin of an element and the net on it
struct PinNet {
    // `d g s b` (MOSFET), `c b e s` (BJT), `p n` (diode), `1 2` (two
    // pins), `e1`, `e2`, ... (the nodes of a MOSFET after the 4th), the
    // name of the port (X line), or `n1`, `n2`, ... (a type with no
    // reader, or an X line with no port names: see the caveats)
    std::string role;
    std::string net; // the node as the line writes it
    // The net that HSPICE uses for this pin when a `.connect` statement
    // of the definition joins `net` to a node that HSPICE keeps (`0` for
    // ground): that node. `net_info` gives one net for `net` and for it.
    // Empty otherwise, and then not in the JSON.
    std::string joined_net;
};

// The answer of `element_info`: one element, as its line writes it
struct ElementInfo {
    std::string path; // the instance path, in lower case
    std::string kind; // `resistor`, `mosfet`, `instance`, ..., or a letter
    std::string def;  // the qualified name of the definition that holds the element
    std::vector<PinNet> pins; // in the order of the line
    std::string model;        // empty: none
    std::string callee;       // the subckt name of an X line, as written; empty: none
    // The qualified name of the definition that the X line binds to on
    // this path; empty when no definition is visible
    std::string binds_to;
    // The parameters as written (`r` for the value of an R line, `dc` for
    // a source, the overrides of an X line, ...). An R, C or L line is
    // read as HSPICE reads the words after its nodes, as `resolve_element`
    // does: `R1 1 0 rval 0.004` with no `.model rval` is `r=rval`,
    // `tc1=0.004`, with no model.
    std::vector<NameText> params;
    Loc loc;
    std::vector<std::string> caveats; // what makes the answer less certain
};

// The answer of `subckt_text`: the text of a definition, as its file
// writes it
struct SubcktText {
    std::string name; // the qualified name (`outer>cell`)
    Loc loc;          // the file, and the line of the `.subckt` (or `.macro`)
    std::uint32_t first_line = 0; // the line number of the first line of this page
    // A page of the lines, from the `.subckt` line to the `.ends` line,
    // without line ends. The lines of nested definitions are among them.
    Paged<std::string> lines;
    // What the text does not show (the text of `.include` and `.lib`
    // files), or a definition with no `.ends`
    std::vector<std::string> caveats;
};

// ---------------------------------------------------------------- overview

// One problem or note about the loaded deck: one item of the answer of
// `diagnostics`
struct DiagnosticRow {
    std::string level; // `error`, `warning` or `info`
    std::string code;  // a short fixed name of the kind of problem (`syntax_error`, ...)
    std::string message;
    bool has_loc = false;
    Loc loc;
};

// How the `*|I` records of a back-annotated DSPF fit the netlist, in
// `DspfFile::instance_pins`
struct DspfPins {
    std::size_t records = 0; // the `*|I` records of the `*|NET` blocks
    // Those whose instance path names an element below the scope and
    // whose pin names a terminal of it (the diagnostics
    // `dspf_path_instance_missing`, `dspf_device_missing` and
    // `dspf_pin_unknown` give the others)
    std::size_t resolved = 0;
};

// One DSPF file, in `Summary::dspf`
struct DspfFile {
    std::string file; // the path, as the deck names it
    // `included` (read as netlist text: the DSPF is the deck, or a file
    // that it includes) or `sim_dspf` (`.option sim_dspf`: only its
    // `*|NET` blocks are read, to give parasitics to the nets of a
    // pre-layout netlist)
    std::string mode;
    // The scope of `.option sim_dspf="<scope> <file>"` as written: an
    // instance path (one name can leave out the `X` of the instance: `top`
    // for `xtop`), else a subckt name (every instance of it). Empty: the
    // top level, or an included DSPF.
    std::string scope;
    std::string subckt;   // the definition that gets the parasitics; empty: the top level
    std::size_t nets = 0; // the `*|NET` blocks
    // The parasitic resistors and capacitors of the blocks
    std::uint64_t resistors = 0;
    std::uint64_t capacitors = 0;
    // The `*|NET` blocks that give no parasitics: a name with no divider
    // that is no net of that definition (diagnostic `dspf_net_unmatched`),
    // or a path below it that names no instance or no net (diagnostics
    // `dspf_path_instance_missing`, `dspf_path_net_missing`)
    std::size_t unmatched_nets = 0;
    // The `*|NET` blocks whose name is a path below the scope that names a
    // net of an instance there (`XB0/mid`)
    std::size_t nets_below = 0;
    // `sim_dspf`: the `*|NET` blocks that HSPICE does not expand, because
    // a `*|I` record of the block names an element that is not there
    // (diagnostics `dspf_path_instance_missing`, `dspf_device_missing`).
    // Their nets get only the total capacitance of the `*|NET` line.
    std::size_t nets_not_expanded = 0;
    // `sim_dspf`: how its `*|I` records fit the netlist. Given when a name
    // of the file holds its divider or a record does not resolve.
    bool has_instance_pins = false;
    DspfPins instance_pins;
};

// The answer of `summary`: an overview of the loaded deck
struct Summary {
    // The files read (a file read as a whole and as `.lib` sections
    // counts once)
    std::size_t files = 0;
    // The `.subckt` and `.macro` definitions of the first run, the nested
    // ones and the second definitions of a name too
    std::size_t definitions = 0;
    std::size_t alter_definitions = 0; // the definitions of `.alter` blocks
    // `top-level`, `subckt:<name>` (the top that the load named) or `none`
    // (no element line at the top level)
    std::string root;
    std::size_t top_level_instances = 0; // the X lines of the top level (first run)
    // The totals of the expanded hierarchy of the first run, when
    // `has_expanded`: the devices by type and the subckt instances. `m` is
    // not multiplied in.
    bool has_expanded = false;
    std::vector<TypeTotal> expanded_devices;
    std::uint64_t expanded_instances = 0;
    // Why there are no totals, or the caveats on them, joined by `; `.
    // Empty: nothing to say.
    std::string expanded_note;
    // The parasitic R and C of included DSPF files in the expanded
    // hierarchy, by type (not in `expanded_devices`). Empty: none.
    std::vector<TypeTotal> expanded_parasitics;
    std::string parhier; // `.option parhier` of the first run: `global` or `local`
    std::size_t diagnostics_count = 0; // of all levels
    std::size_t errors = 0;            // the `error` diagnostics
    std::size_t alter_runs = 0;        // the `.alter` blocks: the runs after the first one
    // The DSPF files: the included ones (a file with a `*|DSPF` line in
    // its first 50 lines) and those of `.option sim_dspf`
    std::vector<DspfFile> dspf;
    // The `.connect` statements of the top level, in the order of the
    // deck, with those of `.alter` blocks
    std::vector<ConnectStatement> top_level_connects;
};

// -------------------------------------------------------------- parameters

// How a step of the chain of a value defines its value
enum class StepKind : std::uint8_t {
    // A `name=value` on the X line that makes the instance (evaluated in
    // the scope of that instance; the overridden name itself is looked up
    // in the scope of the parent)
    InstanceOverride,
    LocalParam,    // a `.param` in the body of the definition of the instance
    SubcktDefault, // a default on the `.subckt` line of the definition of the instance
    GlobalParam,   // a `.param` of the top level
    ParamFunction, // a call of a `.param` function (`.param f(a,b)=...`)
    // A parameter of the element line itself (the R value, `w=`, an
    // override when the element is an X line, the `dc` of a source, ...)
    ElementParam,
    // A `key=value` of a `.model` card, evaluated in the scope of the
    // definition that holds the card
    ModelParam,
    // A value that HSPICE gives with no line in the deck for it, or from
    // a command: `temper` (the first `.temp` value, else 25), the default
    // AC phase 0, the DC value 0 of a source with none
    Builtin,
};

// One definition that took part in a value
struct ChainStep {
    StepKind kind = StepKind::Builtin;
    // The instance path (in lower case) of the scope that holds the
    // definition: empty for the top level; for an X-line override the
    // path of the instance that the line makes; for an element parameter
    // the path of the element; for the definition that the load named as
    // the top (and each one it is written inside), its name in
    // parentheses: `(outer>deep)`
    std::string scope;
    std::string name; // the name that the step defines (of the function, for a function)
    std::string text; // the value as written, on one line (a function: `f(a,b) = body`)
    // The value of this step, when it has one
    bool has_value = false;
    double value = 0;
    // The line of the definition; a Builtin value can have no line in the
    // deck
    bool has_loc = false;
    Loc loc;
};

// The value of one parameter, or why it has none
struct Resolved {
    std::string name; // in its first spelling in the deck
    // The value. There is none exactly when `unresolved` says why: no
    // guessed number is ever given.
    bool has_value = false;
    double value = 0;
    // Why there is no value: a name that is not defined, a cycle, a form
    // that HSPICE rejects, a value that comes from a model card, ...
    std::string unresolved;
    // The definitions that gave the value, depth first: the definition of
    // the name itself, then the definitions of the names that its text
    // uses, each once. The winner of a name comes before the names it
    // uses, so the last step is the deepest definition that was used.
    std::vector<ChainStep> chain;
    // What makes the value less certain: the nominal value of a
    // statistical function, `temper`, a change of an `.alter` block, a
    // sweep, ...
    std::vector<std::string> caveats;
};

// The answer of `resolve_element`
struct ElementParams {
    std::string path; // the instance path, in lower case
    // `resistor`, `mosfet`, `instance`, ..., or the letter of a type with
    // no reader
    std::string kind;
    // The model name; empty when the line has none. For R, C and L it
    // follows the reading of the words after the nodes (a word is a model
    // only when a `.model` card of that name is visible, golden
    // `res_model`).
    std::string model;
    // The parameters: `r`, `c` or `l` for the value of an R, C or L line;
    // `dc` (first), the function, `ac` and `acphase` of a source; then
    // every other parameter of the line in order, each once (the last
    // value of a name wins)
    std::vector<Resolved> params;
    // What makes the answer less certain, for the element as a whole
    std::vector<std::string> caveats;
};

// The `.model` card of an element, in `ModelParams::card`
struct ModelCard {
    std::string name; // in its first spelling (`nch.1` for a bin)
    std::string type; // as the card writes it (`nmos`, `r`, ...)
    // The qualified name of the definition that holds the card (`(top
    // level)` for the top level)
    std::string def;
    // The instance path, in lower case, of the scope where the parameters
    // of the card are evaluated: the instance of `def` on the path of the
    // element (written as `ChainStep::scope`)
    std::string scope;
    Loc loc;
    std::size_t params_total = 0; // the `key=value` items of the card
};

// One range of a bin that holds a MOSFET, in `BinChoice::ranges`
struct BinRange {
    // `l` (the length), `w` (the width of one finger, W/NF, unless
    // `WNFLAG=0` on the line, else `.option wnflag=0`), `nfin` or `wsheet`
    // (level 72)
    std::string name;
    double value = 0; // the size of the MOSFET that the range holds
    // The limits of the bin (`lmin` and `lmax`, ...), after `.option
    // scalm` (not the fin counts): `min <= value < max`, where a value at
    // most 2e-15 (relative) below a limit counts as on it
    double min = 0;
    double max = 0;
};

// How the card of a MOSFET was chosen, in `ModelParams::selection`: as
// the model selector chooses it (models/selector.h)
struct BinChoice {
    // `exact`: a card with the model name of the line; `bin`: the first
    // bin `name.N` (in the order of the deck) whose ranges hold the
    // MOSFET; empty when no card was found. Each level of the instance
    // path is tried, from the one of the MOSFET up to the top level.
    std::string by;
    // The length and the width of the MOSFET (`.option defl` and `defw`
    // when the line has none), times `.option scale`, and its number of
    // fingers (`NF`, 1 when the line has none). A value that cannot be
    // computed has none, and neither have the ones after it.
    bool has_l = false;
    double l = 0;
    bool has_w = false;
    double w = 0;
    bool has_nf = false;
    double nf = 0;
    std::vector<BinRange> ranges; // of the bin, for `by` = `bin`
    // The bins of the name that do not hold the MOSFET: at the levels
    // below the one of the card, and before it at its level
    std::size_t bins_passed = 0;
};

// The answer of `resolve_model`
struct ModelParams {
    std::string path;  // the instance path of the element, in lower case
    std::string kind;  // `mosfet`, `resistor`, `diode`, ...
    std::string model; // the model name of the line, as written
    // The card that the element uses on this path. There is none exactly
    // when `unresolved` says why: no card of the name on the instance
    // path, no bin that holds the MOSFET, a bin without its limits, a
    // size or a limit with no value.
    bool has_card = false;
    ModelCard card;
    std::string unresolved;
    // For a MOSFET: how its card was chosen (its size, also when no card
    // was found)
    bool has_selection = false;
    BinChoice selection;
    // The `key=value` items of the card, in the order of the card, each as
    // written and evaluated where the card is defined, with its chain; or
    // the items of the names asked for (a name that the card does not set
    // has no value)
    Paged<Resolved> params;
    // What makes the answer less certain, as a whole: the scope rule of a
    // card, the path, the changes of `.alter` blocks, `.option scalm`, ...
    std::vector<std::string> caveats;
};

// ------------------------------------------------------------------- nets

// Which nodes `net_info` lists
enum class NetView : std::uint8_t {
    // The logical net: in a definition with an included DSPF, every node
    // of its `*|NET` block, without the parasitic R and C
    Logical,
    // The nodes as written, with the parasitic R and C
    Physical,
};

// Sets `view` to the view that `text` names: `logical` or `physical`, in
// any letter case.
bool read_net_view(std::string_view text, NetView& view, QueryError& error);

// The parasitics of one DSPF net (`*|NET` block), in `NetInfo::parasitics`
struct Parasitics {
    std::string file; // the DSPF file, as the deck names it
    // The total capacitance on the `*|NET` line (farads)
    bool has_total_cap = false;
    double total_cap = 0;
    // The parasitic resistors of the block, and the sum of their values
    // (ohms; there is no sum when a value was not read as a number, see
    // `caveats`). 0 for a block that HSPICE does not expand (a `*|I`
    // record of it names an element that is not there; see `caveats`).
    std::uint64_t r_count = 0;
    bool has_r_sum = false;
    double r_sum = 0;
    // The parasitic capacitors of the block, and the sum of their values
    // (farads; as `r_sum`). For a block that HSPICE does not expand: the
    // one capacitor that it writes instead, of `total_cap`.
    std::uint64_t c_count = 0;
    bool has_c_sum = false;
    double c_sum = 0;
    std::uint32_t pins = 0; // the `*|P` (port) and `*|I` (instance pin) lines of the block
    std::vector<std::string> caveats; // what makes these numbers less certain
    // When the block is not that of the net asked at the level asked
    // (`from_other_level`): the name of the block as the file writes it (a
    // path below the scope of a `.option sim_dspf`, `XB0/mid`, or the
    // top-most name of a net that ports join across levels), and the
    // instance path of the level that the file has the block at (empty:
    // the root).
    bool from_other_level = false;
    std::string dspf_net;
    std::string dspf_scope;
};

// One pin on a net, in the answer of `net_info`
struct Conn {
    std::string element; // the element name, as written
    std::string kind;    // `resistor`, `mosfet`, `instance`, ..., or a letter
    // The pin: `d g s b` (MOSFET), `c b e s` (BJT), `p n` (diode), `1 2`
    // (two pins), `e1`, ... (the nodes of a MOSFET after the 4th), the
    // port name of the definition that an X line binds to on this path,
    // or `n1`, `n2`, ... (a type with no reader, or an X line with no
    // port names: see the caveats)
    std::string pin_role;
    std::string callee; // the subckt name of an X line, as written; empty: none
    // The node of the pin, as the deck spells it. Only in the physical
    // view; empty in the logical one.
    std::string node;
};

// The answer of `net_info`: the pins on one net of one instance
struct NetInfo {
    std::string scope; // the instance path of the scope, in lower case (empty: the root)
    std::string def;   // the qualified name of the definition of the scope
    std::string net;   // the net, as the deck first spells it
    bool is_port = false;   // a port of the definition
    bool is_global = false; // a `.global` name: the same net at every level
    // Ground (`0`, `gnd`, `gnd!`, `ground`, any letter case): one net at
    // every level
    bool is_ground = false;
    // An element of a type with no reader appears to touch the net, or a
    // load error skipped an element line of the definition: the list can
    // miss pins.
    bool connectivity_incomplete = false;
    std::vector<std::string> incomplete_due_to; // those elements
    std::size_t total = 0;                      // the pins on the net in this scope
    Paged<Conn> connections;                    // in the order of the lines
    // The DSPF parasitics of the net, when `has_parasitics`: its `*|NET`
    // block in an included DSPF of the definition, or in a `.option
    // sim_dspf` file for this scope
    bool has_parasitics = false;
    Parasitics parasitics;
    std::vector<std::string> caveats; // what makes the answer less certain
};

// Which way `trace_net` follows a net
enum class TraceDir : std::uint8_t {
    Down, // from a net into the instances whose X lines have a pin on it
    Up,   // from a port of the scope to the net of the parent on that pin
    Both, // both, from every net reached
};

// Sets `direction` to the one that `text` names: `down`, `up` or `both`,
// in any letter case.
bool read_trace_dir(std::string_view text, TraceDir& direction, QueryError& error);

// One step of a net through a port, in the answer of `trace_net`
struct Hop {
    std::string from_scope;
    std::string from_net;
    std::string via_instance; // the path of the instance whose port the step goes through
    std::string to_scope;
    std::string to_net;
    bool up = false;         // to the parent; else down, into an instance
    std::uint32_t depth = 0; // the number of steps from the start net
    // As `NetInfo::connectivity_incomplete`, for `to_net` in `to_scope`
    bool connectivity_incomplete = false;
};

// The answer of `trace_net`: where a net goes through ports
struct NetTrace {
    std::string scope;
    std::string net;
    Paged<Hop> hops; // nearest first
    // The trace stopped at its step limit before its depth (see the
    // caveats); `hops.total` counts the steps found.
    bool truncated = false;
    // As `NetInfo::connectivity_incomplete`, for a net of the trace (the
    // start net too)
    bool connectivity_incomplete = false;
    std::vector<std::string> incomplete_due_to; // those elements, as instance paths
    std::vector<std::string> caveats;           // what makes the answer less certain
};

} // namespace spice::query
