// The model that the queries read: a loaded deck, kept for many queries.
//
// The lowering (lower.h) builds it from the parse tree, and the parse
// tree is then dropped: the model keeps only the texts of the files, and
// points into them. It is made to be small, because an extracted netlist
// has tens of millions of element lines:
// - a name is a Sym (interner.h): names are compared as Syms, never as
//   texts, so letter case never counts;
// - a text (the value of a parameter, the body of a function) is a
//   TextRef, a byte range of the text of a file;
// - the pins and the parameters of the elements of a definition are in
//   two lists of that definition (`Def::pins`, `Def::element_params`), so
//   an element owns no memory of its own.
//
// "No value" is a value of the type, as for `Span` in the parse tree:
// `kNoSym`, `kNoDef`, and 0 for the `.alter` block of the first run.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "query/connect.h"
#include "query/dspf/files.h"
#include "query/flat_map.h"
#include "query/hier.h"
#include "query/ids.h"
#include "query/interner.h"
#include "query/kept.h"
#include "query/lazy.h"
#include "query/line_map.h"
#include "query/net_index.h"
#include "query/paths/elem_names.h"
#include "query/paths/flattened.h"
#include "query/rows.h"

namespace spice::query {

// One loaded file, or one `.lib` section of a file (its line numbers are
// those of the whole file).
struct File {
    std::string path; // as the parser opened it
    // The whole file, or the body of the section. Of an included DSPF:
    // the file without its parasitic lines (dspf/files.h).
    std::string text;
    // The line of the file of each line of `text`, for a text that left
    // lines out
    LineMap lines;
};

// The level of a diagnostic
enum class Level : std::uint8_t {
    Error,   // the deck is wrong, or HSPICE rejects it, or part of it is missing
    Warning, // the answers can be incomplete
    Info,    // what the loader did
};

// The name of a level in answers: `error`, `warning`, `info`
const char* level_name(Level level);

// A diagnostic of the load
struct Diag {
    Level level = Level::Error;
    const char* code = ""; // `duplicate_subckt`, `if_block`, ...
    std::string message;
    bool has_loc = false;
    LocIdx loc;
};

// A diagnostic with no line, and one of the line `loc`
Diag diag(Level level, const char* code, std::string message);
Diag diag(Level level, const char* code, std::string message, LocIdx loc);

// ------------------------------------------------------------ statements

// `name=value`: a `.param`, a default of a `.subckt` line, an override of
// an X line, a parameter of an element or an `.option`.
struct ParamDef {
    Sym name;
    // The value as written (an expression without its quotes), when
    // `has_text`. There is no text for a number whose text was not found
    // (then `num` is the value) and for an `.option` without a value.
    TextRef text;
    // The value when the text is one number (with its unit), when
    // `has_num`
    double num = 0;
    LocIdx loc;
    // The `.alter` block that holds the statement (from 1, in the order
    // of the deck); 0 for the first run
    std::uint32_t alter = 0;
    bool has_text = false;
    bool has_num = false;
};

// A function of `.param`: `.param f(a,b)='a*b'`
struct FuncDef {
    Sym name;
    std::vector<Sym> args;
    TextRef body;
    LocIdx loc;
    std::uint32_t alter = 0;
};

// One `key=value` of a `.model` card, in `Def::card_params`. A PDK
// library has millions of them, so this keeps 24 bytes of each: the file
// is the file of the card, and the `.alter` block is the card's
// (`card_param` gives the full form).
struct CardParam {
    Sym name;
    std::uint32_t line = 0; // the line of the key
    // The value as written: the bytes [start, end) of the file of the
    // card. `start == end` when the parser kept a number whose text was
    // not found: then `num` is the value.
    std::uint32_t start = 0;
    std::uint32_t end = 0;
    // The value when the text is one number; NaN when it is not (a deck
    // cannot write a NaN)
    double num = 0;
};
static_assert(sizeof(CardParam) == 24, "CardParam must stay 24 bytes");

// A `.model` card. The queries evaluate its parameters when asked.
struct ModelDef {
    Sym name;
    Sym kind; // the type of the model: `nmos`, `r`, ...
    LocIdx loc;
    std::uint32_t alter = 0;
    // The `level` parameter of the card (its last `level` key). HSPICE
    // rejects an L line whose `l` card is not `level=3`.
    enum class LevelKey : std::uint8_t { None, NotNumber, Number };
    LevelKey level_key = LevelKey::None;
    double level = 0; // when `level_key` is Number
    // The `key=value` items of the card, in order, in `Def::card_params`
    Range32 params;
};

// The compact form of `param`, a parameter of a card
CardParam compact(const ParamDef& param);
// The full form of `param`, a parameter of the card `card`
ParamDef card_param(const CardParam& param, const ModelDef& card);

// The `.option` items that choose the bin of a MOSFET, read as the model
// selector reads them (src/models/options.h): those of the top level of
// the first run.
struct BinOptions {
    double scale = 1.0; // multiplies L, W and the sheet width of a line
    double scalm = 1.0; // multiplies the limits of a bin
    double defl = 1e-4; // the L of a line with none
    double defw = 1e-4; // the W of a line with none
    bool wnflag = true; // the bins compare W/NF
};

// -------------------------------------------------------------- elements

// The type of an element line, from its first letter
enum class ElemKind : std::uint8_t {
    Resistor,
    Capacitor,
    Inductor,
    Vsource,
    Isource,
    Mosfet,
    Bjt,
    Diode,
    Instance, // an X line
    // A letter with no reader of its own (E, F, G, H, K, ...): see
    // `Element::letter`. Its list of nodes is not trusted.
    Other,
};

// The name of the type in answers: `resistor`, ..., `instance`, and the
// letter itself for Other (`other` when it is not a letter).
std::string_view kind_name(ElemKind kind, char letter);

// The role of a pin of an element, from the type of the element and the
// place of the pin on the line
struct PinRole {
    enum class Kind : std::uint8_t {
        Fixed, // `d g s b` of a MOSFET, `c b e s` of a BJT, `p n` of a diode, `1 2` of two pins
        Extra, // a node of a MOSFET after the 4th: `e1`, `e2`, ... (`number` from 1)
        Port,  // of an X line: the port `number` (from 0) of the definition it binds to
        Node,  // of a letter with no reader: `n1`, `n2`, ... (`number` from 1)
    };
    Kind kind = Kind::Node;
    const char* fixed = ""; // Fixed: the name
    std::uint32_t number = 0;
};

// The role of the pin `index` of an element of type `kind`
PinRole pin_role(ElemKind kind, std::size_t index);

// One element line
struct Element {
    Sym name; // with its letter
    ElemKind kind = ElemKind::Other;
    char letter = '?';  // Other: the first letter of the name, in lower case
    Sym model = kNoSym; // the model name (R, C, L, M, Q, D)
    // The subckt name of an X line. It is not bound to a definition here:
    // HSPICE binds it along the instance path.
    Sym callee = kNoSym;
    Range32 pins; // the nodes, in `Def::pins` (see `pin_role`)
    // The parameters, in `Def::element_params`:
    // - R, C, L: the value as `r`, `c`, `l` (one bare name after the nodes
    //   stays here as written: it can be a parameter or a model, which
    //   the resolution of parameters decides), and the numbers after it
    //   as `tc1`, `tc2`;
    // - V, I: the DC value as `dc`, a source function by its name as
    //   written (`PULSE`, `pwl`) with its arguments as written, the AC
    //   magnitude and phase as `ac` and `acphase`;
    // - M, Q, D: the numbers after the model name by their names (`l`,
    //   `w`, ...; `area`; `area`, `pj`);
    // - then every `key=value` in order (the overrides of an X line).
    // A name is here once: its last value wins, and the value of R, C, L
    // keeps the text of the `r=`, `c=`, `l=` that wins.
    Range32 params;
    LocIdx loc;
    std::uint32_t alter = 0;
};
static_assert(sizeof(Element) <= 56, "Element must stay small: a deck has millions of them");

// A `.connect node1 node2` statement: HSPICE reads the two nodes as one.
struct ConnectDef {
    static constexpr std::uint32_t kNoBranch = UINT32_MAX;

    Sym node1;
    Sym node2;
    LocIdx loc;
    std::uint32_t alter = 0;
    // The branch of an `.if` block that holds the statement: an index in
    // `Database::if_branches`, or kNoBranch
    std::uint32_t branch = kNoBranch;

    bool in_if() const { return branch != kNoBranch; }
};

// One condition of a branch: the text in the parentheses of an `.if` or
// `.elseif` line, and whether it must be true (the branch of the line) or
// false (an earlier branch of the block).
struct IfCondition {
    std::string text;
    bool wanted = true;
};

// A branch of an `.if` block (with the blocks around it) that holds a
// `.connect` statement. It is taken when each condition is as wanted.
struct IfBranch {
    DefId def;                           // the definition that holds the block
    std::vector<IfCondition> conditions; // the outermost block first
};

// Whether HSPICE takes a branch of an `.if` block. Unknown: the queries
// cannot tell (params/cond.h).
enum class Taken : std::uint8_t { Unknown, Yes, No };

// ----------------------------------------------------------- definitions

// A definition: the top level (`kRoot`) or a `.subckt` or `.macro`
struct Def {
    Sym name; // empty for the root
    std::vector<Sym> ports;
    std::vector<ParamDef> defaults; // of the `.subckt` line
    std::vector<ParamDef> params;   // the `.param` statements of the body
    std::vector<FuncDef> funcs;
    std::vector<ModelDef> models;
    std::vector<CardParam> card_params; // of `models`
    std::vector<Element> elements;
    // The `.connect` statements of the body, in the order of the deck,
    // with those of `.alter` blocks
    std::vector<ConnectDef> connects;
    // For the R, C and L lines with a model word or a `key=value`: the
    // index of the element, and the byte right after its second node in
    // the text of its file; sorted by element. The resolution of
    // parameters reads the words after it again. A list of its own, so
    // that the other lines (most R and C lines of an extracted netlist)
    // pay nothing for it.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> rcl_ends;
    std::vector<Sym> pins;                // of `elements`
    std::vector<ParamDef> element_params; // of `elements`
    // The definitions written inside this one, in the order of the deck
    std::vector<DefId> nested;
    DefId parent = kNoDef; // the definition this one is written in; kNoDef at the top level
    LocIdx loc;
    // The text of the definition: from `.subckt` to the end of its
    // `.ends` (with no `.ends`: to `.end`, or the end of the file). Empty
    // for the root.
    TextRef text;
    std::uint32_t text_line = 0; // the line of the start of `text`
    std::uint32_t alter = 0;
    // For a later definition with the name of an earlier one of the same
    // scope (HSPICE rejects the deck): the earlier one, which the queries
    // use.
    DefId dup_of = kNoDef;
    // A later definition of the same scope has this name; `first_dup` is
    // the line of the first one.
    bool has_dup = false;
    LocIdx first_dup;
    // The body has an `.if` block: two lines with one name can be in
    // different branches.
    bool has_if = false;

    // The nodes and the parameters of the element `e` of `elements`
    View<Sym> pins_of(const Element& e) const {
        return {pins.data() + e.pins.start, pins.data() + e.pins.end};
    }
    View<ParamDef> params_of(const Element& e) const {
        return {element_params.data() + e.params.start, element_params.data() + e.params.end};
    }
    // The `key=value` items of the card `card` of `models`, in order
    View<CardParam> items_of(const ModelDef& card) const {
        return {card_params.data() + card.params.start, card_params.data() + card.params.end};
    }
    // Sets `end` to the byte right after the second node of the element
    // `elem`, when it is in `rcl_ends`
    bool rcl_end(std::size_t elem, std::uint32_t& end) const;
};

// A parasitic element kept after the load (kept.h)
struct KeptElement {
    // Its nodes and its parameters are all of `pins` and `params`; its
    // texts and lines are those of its own file index
    Element element;
    std::vector<Sym> pins;
    std::vector<ParamDef> params;
    // The byte right after its second node in `text`, when `has_rcl_end`
    // (see `Def::rcl_ends`)
    bool has_rcl_end = false;
    std::uint32_t rcl_end = 0;
    std::string text; // the statement: its line, and its `+` lines
    LocIdx at;        // the file and the line of the first line of `text`
};

// A name that an analysis of the first run sweeps: a parameter, a source
// or `temp`. An answer that uses it gives the value of the deck, with a
// caveat.
struct Swept {
    Sym name;
    const char* command = ""; // `dc`, `tran`, `ac` or `noise`
    LocIdx loc;               // the line of the analysis
    // When the analysis sweeps a `.data` block (`.dc data=d1`): the name
    // of the block and its `.data` line
    bool has_data = false;
    Sym data_name;
    LocIdx data_loc;
};

// An element line of the first run that an error of the load skipped:
// its pins are not known.
struct SkippedLine {
    DefId def;
    std::string name; // in lower case

    bool operator==(const SkippedLine& other) const {
        return def == other.def && name == other.name;
    }
    bool operator<(const SkippedLine& other) const {
        return def != other.def ? def < other.def : name < other.name;
    }
};

// ---------------------------------------------------------- the database

// The root of the instance paths
struct Root {
    enum class Kind : std::uint8_t {
        TopLevel, // the top level has element lines
        Subckt,   // the definition that the load named as the top
        None,     // a deck of definitions alone
    };
    Kind kind = Kind::None;
    DefId subckt = kNoDef; // Subckt
};

// `.option parhier`: which definition of a parameter wins
enum class Parhier : std::uint8_t {
    Global, // the outermost (the default of HSPICE)
    Local,  // the innermost
};

// A loaded deck
struct Database {
    std::vector<File> files; // by the index of the parser (`Deck::files`)
    // The number of distinct files of the deck: those of `files`, and
    // those that an include line names and that could not be read.
    // `a/../b.sp` and `b.sp` are one file.
    std::size_t distinct_files = 0;
    // The names of the deck, each as it is first spelled
    Interner names;
    std::vector<Def> defs; // `defs[0]` is the top level
    // The definition (its index) of the first run that a name stands for
    // in a scope (see `def_key`). Of two definitions with one name, the
    // first.
    FlatMap def_index;
    Root root;
    Parhier parhier = Parhier::Global;    // `.option parhier` of the first run
    std::vector<ParamDef> options;        // every `.option` item, in order
    // The last `.option tnom` with a number at the top level of the first
    // run, as the model selector reads it
    bool has_tnom = false;
    ParamDef tnom;
    std::vector<Sym> globals;    // the `.global` node names
    std::vector<ParamDef> temps; // the first value of each `.temp` line
    std::vector<LocIdx> alters;  // the line of the `.alter` block n is `alters[n - 1]`
    std::vector<Diag> diags;
    // The first run has a `.hdl` line (a Verilog-A file, which is not
    // read): an X line can call one of its modules.
    bool hdl = false;
    // The names that the analyses of the first run sweep, sorted by name
    // (and in line order for one name)
    std::vector<Swept> swept;
    // The branches of `.if` blocks that hold `.connect` statements
    std::vector<IfBranch> if_branches;
    // Whether HSPICE takes each of them (params/cond.h)
    std::vector<Taken> if_taken;
    // What the `.connect` statements of each definition that has some do,
    // by the index of the definition (connect.h)
    std::unordered_map<std::uint32_t, ConnectUnion> connect_unions;
    // The element lines that an error skipped, sorted, each once
    std::vector<SkippedLine> skipped;
    // The deck has a `.prot` region, which is not read: a name can be
    // defined there.
    bool has_protected = false;
    BinOptions bin_options;
    // The lines of the `.subckt` statements with no `.ends`
    std::vector<LocIdx> missing_ends;
    // The hierarchy: the bindings of the X lines and the copies (hier.h)
    Hier hier;
    // The DSPF files that the deck includes, each as the netlist of one
    // definition, in the order of the load (dspf/files.h)
    std::vector<dspf::IncludedDspf> included_dspf;
    // By definition: the numbers of the parasitic R and C of its included
    // DSPF files. Empty when the deck includes none.
    std::vector<dspf::RcCounts> parasitic_counts;
    // The definitions whose netlist is an included DSPF (paths/flat.h)
    std::vector<Flattened> flattened;
    // The DSPF files of `.option sim_dspf`, in the order of the options
    std::vector<dspf::BackAnnotatedDspf> sim_dspf;
    // The elements of each definition by name, made on the first walk of
    // an instance path through the definition (paths/elem_names.h)
    LazyByDef<ElemNames> elem_names;
    // The pins of each definition by net, made on the first query about a
    // net of the definition (net_index.h)
    LazyByDef<NetIndex> net_index;
    // Whether the name of an X line holds a `.`, found on the first
    // question (paths/walk.h, `has_dotted_instances`)
    Lazy<bool> dotted_instances;
    // The parasitic elements that queries read again from the included
    // DSPF files after the load (kept.h)
    KeptElements kept;

    Def& def(DefId id) { return defs[id.index]; }
    const Def& def(DefId id) const { return defs[id.index]; }
    // The definition of the first run that `name` stands for in the
    // scope `scope`, or kNoDef
    DefId def_named(DefId scope, Sym name) const;

    // What follows reads the model and what queries kept after the load
    // (kept.h) alike.

    // The element `at`, its nodes and its parameters
    const Element& element(ElemAt at) const;
    View<Sym> pins_of(ElemAt at) const;
    View<ParamDef> params_of(ElemAt at) const;
    // Sets `end` to the byte right after the second node of the R, C or
    // L line `at`, when it is noted (`Def::rcl_ends`)
    bool rcl_end(ElemAt at, std::uint32_t& end) const;
    std::string_view name(Sym sym) const {
        return (sym.index & kKeptTag) == 0 ? names.name(sym) : kept.name(sym);
    }
    // The text of the file `file`: of a loaded file, or the statement of
    // a kept element
    std::string_view file_text(std::uint32_t file) const;
    std::string_view text(TextRef ref) const {
        return file_text(ref.file).substr(ref.start, ref.end - ref.start);
    }
    // The line of a loaded file that `loc` is: itself, or for a line of
    // the statement of a kept element, that line of its file
    LocIdx file_loc(LocIdx loc) const;
};

// The key of `Database::def_index`: the name `name` in the scope `scope`
// (the definition around it; `kRoot` for the top level).
inline std::uint64_t def_key(DefId scope, Sym name) { return pair_key(scope.index, name.index); }

inline DefId Database::def_named(DefId scope, Sym name) const {
    DefId found = kNoDef;
    def_index.find(def_key(scope, name), found.index);
    return found;
}

} // namespace spice::query
