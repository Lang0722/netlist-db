// The model that the queries read: a loaded deck, kept for many queries.
// Built by the lowering (lower.h); it keeps only the file texts and points into
// them. Small, because an extracted netlist has tens of millions of lines:
// names are Syms (compared as Syms, so case never counts), texts are TextRefs,
// and the pins and parameters of a definition's elements live in two lists of
// the definition. "No value" is a value of the type: `kNoSym`, `kNoDef`, and
// `alter` 0 for the first run.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "query/old/connect.h"
#include "query/old/dspf/files.h"
#include "text/flat_map.h"
#include "query/old/hier.h"
#include "query/old/ids.h"
#include "text/interner.h"
#include "query/old/kept.h"
#include "query/old/lazy.h"
#include "text/line_map.h"
#include "query/old/net_index.h"
#include "query/old/paths/elem_names.h"
#include "query/old/paths/flattened.h"
#include "query/old/rows.h"

namespace spice::query::old {

// One loaded file, or one `.lib` section of a file (its line numbers are
// those of the whole file).
struct File {
    std::string path; // as the parser opened it
    // The file or the section body; an included DSPF without its parasitic lines
    std::string text;
    // The file line of each line of `text`, for a text that left lines out
    LineMap lines;
};

enum class Level : std::uint8_t {
    Error,   // the deck is wrong, or HSPICE rejects it, or part of it is missing
    Warning, // the answers can be incomplete
    Info,    // what the loader did
};

// `error`, `warning`, `info`
const char* level_name(Level level);

// A diagnostic of the load
struct Diag {
    Level level = Level::Error;
    const char* code = ""; // `duplicate_subckt`, `if_block`, ...
    std::string message;
    bool has_loc = false;
    LocIdx loc;
};

Diag diag(Level level, const char* code, std::string message);
Diag diag(Level level, const char* code, std::string message, LocIdx loc);

// ------------------------------------------------------------ statements

// `name=value`: a `.param`, a default of a `.subckt` line, an override of
// an X line, a parameter of an element or an `.option`.
struct ParamDef {
    Sym name;
    // As written (an expression without its quotes), when `has_text`; absent
    // for a number whose text was not found and an `.option` with no value.
    TextRef text;
    // When `has_num`: the text is one number (with its unit)
    double num = 0;
    LocIdx loc;
    // The `.alter` block that holds the statement, from 1; 0 for the first run
    std::uint32_t alter = 0;
    bool has_text = false;
    bool has_num = false;
};

// `.param f(a,b)='a*b'`
struct FuncDef {
    Sym name;
    std::vector<Sym> args;
    TextRef body;
    LocIdx loc;
    std::uint32_t alter = 0;
};

// One `key=value` of a `.model` card, in 24 bytes (a PDK library has millions):
// the file and `.alter` block are the card's. `card_param` gives the full form.
struct CardParam {
    Sym name;
    std::uint32_t line = 0; // the line of the key
    // The value as written, bytes [start, end) of the card's file; empty when
    // the parser kept a number whose text was not found.
    std::uint32_t start = 0;
    std::uint32_t end = 0;
    // NaN when the text is not one number (a deck cannot write a NaN)
    double num = 0;
};
static_assert(sizeof(CardParam) == 24, "CardParam must stay 24 bytes");

// A `.model` card; its parameters are evaluated when asked.
struct ModelDef {
    Sym name;
    Sym kind; // the type of the model: `nmos`, `r`, ...
    LocIdx loc;
    std::uint32_t alter = 0;
    // The last `level` key (HSPICE rejects an L line whose `l` card is not `level=3`)
    enum class LevelKey : std::uint8_t { None, NotNumber, Number };
    LevelKey level_key = LevelKey::None;
    double level = 0; // when `level_key` is Number
    // In `Def::card_params`, in order
    Range32 params;
};

CardParam compact(const ParamDef& param);
ParamDef card_param(const CardParam& param, const ModelDef& card);

// The `.option` items that choose a MOSFET bin, read as the model selector
// does (src/models/options.h): top level of the first run.
struct BinOptions {
    double scale = 1.0; // multiplies L, W and the sheet width of a line
    double scalm = 1.0; // multiplies the limits of a bin
    double defl = 1e-4; // the L of a line with none
    double defw = 1e-4; // the W of a line with none
    bool wnflag = true; // the bins compare W/NF
};

// -------------------------------------------------------------- elements

// From the first letter of the line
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
    // A letter with no reader of its own (E, F, G, H, K, ...); its nodes are
    // not trusted.
    Other,
};

// `resistor`, ..., `instance`; for Other the letter (`other` when not a letter)
std::string_view kind_name(ElemKind kind, char letter);

// The role of a pin, from the element type and the pin's place on the line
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

PinRole pin_role(ElemKind kind, std::size_t index);

struct Element {
    Sym name; // with its letter
    ElemKind kind = ElemKind::Other;
    char letter = '?';  // Other: the first letter of the name, in lower case
    Sym model = kNoSym; // the model name (R, C, L, M, Q, D)
    // The subckt name of an X line, unbound: HSPICE binds it along the path.
    Sym callee = kNoSym;
    Range32 pins; // the nodes, in `Def::pins` (see `pin_role`)
    // The parameters, in `Def::element_params`:
    // - R, C, L: the value as `r`, `c`, `l` (a bare name stays as written:
    //   parameter or model is decided later), then `tc1`, `tc2`;
    // - V, I: the DC value as `dc`, a source function by its name as
    //   written (`PULSE`, `pwl`) with its arguments as written, the AC
    //   magnitude and phase as `ac` and `acphase`;
    // - M, Q, D: the numbers after the model name by their names (`l`,
    //   `w`, ...; `area`; `area`, `pj`);
    // - then every `key=value` in order (the overrides of an X line).
    // Each name once: its last value wins.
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
    // An index in `Database::if_branches`, or kNoBranch
    std::uint32_t branch = kNoBranch;

    bool in_if() const { return branch != kNoBranch; }
};

// The text in the parentheses of an `.if` or `.elseif` line, and whether the
// branch needs it true (its own line) or false (an earlier branch).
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

// Whether HSPICE takes an `.if` branch; Unknown: cannot tell (params/cond.h).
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
    // In deck order, with those of `.alter` blocks
    std::vector<ConnectDef> connects;
    // (element, byte after its second node), sorted, for the R, C and L lines
    // with a model word or a `key=value`, whose words are read again later.
    // Kept apart so that most R and C lines pay nothing for it.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> rcl_ends;
    std::vector<Sym> pins;                // of `elements`
    std::vector<ParamDef> element_params; // of `elements`
    // Written inside this one, in deck order
    std::vector<DefId> nested;
    DefId parent = kNoDef; // the definition this one is written in; kNoDef at the top level
    LocIdx loc;
    // From `.subckt` to the end of `.ends` (else `.end` or end of file);
    // empty for the root
    TextRef text;
    std::uint32_t text_line = 0; // the line of the start of `text`
    std::uint32_t alter = 0;
    // For a later definition with the name of an earlier one in its scope
    // (HSPICE rejects the deck): the earlier one, which the queries use
    DefId dup_of = kNoDef;
    // A later definition of the same scope has this name; `first_dup` is
    // the line of the first one.
    bool has_dup = false;
    LocIdx first_dup;
    // Two lines with one name can then be in different branches.
    bool has_if = false;

    View<Sym> pins_of(const Element& e) const {
        return {pins.data() + e.pins.start, pins.data() + e.pins.end};
    }
    View<ParamDef> params_of(const Element& e) const {
        return {element_params.data() + e.params.start, element_params.data() + e.params.end};
    }
    View<CardParam> items_of(const ModelDef& card) const {
        return {card_params.data() + card.params.start, card_params.data() + card.params.end};
    }
    // Sets `end` from `rcl_ends`, when `elem` is there
    bool rcl_end(std::size_t elem, std::uint32_t& end) const;
};

// A parasitic element kept after the load (kept.h)
struct KeptElement {
    // Its pins and params are all of `pins` and `params`; its texts and lines
    // are those of its own file index.
    Element element;
    std::vector<Sym> pins;
    std::vector<ParamDef> params;
    // As `Def::rcl_ends`, in `text`
    bool has_rcl_end = false;
    std::uint32_t rcl_end = 0;
    std::string text; // the statement: its line, and its `+` lines
    LocIdx at;        // the file and the line of the first line of `text`
};

// A parameter, source or `temp` that an analysis of the first run sweeps. An
// answer that uses it gives the deck's value, with a caveat.
struct Swept {
    Sym name;
    const char* command = ""; // `dc`, `tran`, `ac` or `noise`
    LocIdx loc;               // the line of the analysis
    // A swept `.data` block (`.dc data=d1`)
    bool has_data = false;
    Sym data_name;
    LocIdx data_loc;
};

// An element line of the first run that a load error skipped (pins unknown)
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
        Subckt,   // the definition the load named as the top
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
    // `files` plus unreadable included files; `a/../b.sp` and `b.sp` are one
    std::size_t distinct_files = 0;
    // Each name as first spelled
    Interner names;
    std::vector<Def> defs; // `defs[0]` is the top level
    // `def_key` -> index of the first definition of the name in that scope
    FlatMap def_index;
    Root root;
    Parhier parhier = Parhier::Global;    // `.option parhier` of the first run
    std::vector<ParamDef> options;        // every `.option` item, in order
    // The last numeric top-level `.option tnom` of the first run
    bool has_tnom = false;
    ParamDef tnom;
    std::vector<Sym> globals;    // the `.global` node names
    std::vector<ParamDef> temps; // the first value of each `.temp` line
    std::vector<LocIdx> alters;  // the line of the `.alter` block n is `alters[n - 1]`
    std::vector<Diag> diags;
    // The first run has a `.hdl` line (not read): an X line can call its modules.
    bool hdl = false;
    // Sorted by name, then line
    std::vector<Swept> swept;
    // The `.if` branches that hold `.connect` statements
    std::vector<IfBranch> if_branches;
    std::vector<Taken> if_taken; // by branch
    // By definition index, for definitions with `.connect` statements
    std::unordered_map<std::uint32_t, ConnectUnion> connect_unions;
    // Sorted, each once
    std::vector<SkippedLine> skipped;
    // An unread `.prot` region can define names.
    bool has_protected = false;
    BinOptions bin_options;
    std::vector<LocIdx> missing_ends; // `.subckt` lines with no `.ends`
    Hier hier;
    // Each the netlist of one definition, in load order
    std::vector<dspf::IncludedDspf> included_dspf;
    // By definition; empty when the deck includes no DSPF
    std::vector<dspf::RcCounts> parasitic_counts;
    // The definitions whose netlist is an included DSPF
    std::vector<Flattened> flattened;
    // The files of `.option sim_dspf`, in option order
    std::vector<dspf::BackAnnotatedDspf> sim_dspf;
    // Made on the first walk through each definition
    LazyByDef<ElemNames> elem_names;
    // Made on the first net query in each definition
    LazyByDef<NetIndex> net_index;
    // Whether an X-line name holds a `.` (paths/walk.h, `has_dotted_instances`)
    Lazy<bool> dotted_instances;
    KeptElements kept;

    Def& def(DefId id) { return defs[id.index]; }
    const Def& def(DefId id) const { return defs[id.index]; }
    // The definition of the first run that `name` stands for in `scope`, or kNoDef
    DefId def_named(DefId scope, Sym name) const;

    // These read model elements and kept elements (kept.h) alike.
    const Element& element(ElemAt at) const;
    View<Sym> pins_of(ElemAt at) const;
    View<ParamDef> params_of(ElemAt at) const;
    // As `Def::rcl_end`
    bool rcl_end(ElemAt at, std::uint32_t& end) const;
    std::string_view name(Sym sym) const {
        return (sym.index & kKeptTag) == 0 ? names.name(sym) : kept.name(sym);
    }
    // A loaded file, or the statement of a kept element
    std::string_view file_text(std::uint32_t file) const;
    std::string_view text(TextRef ref) const {
        return file_text(ref.file).substr(ref.start, ref.end - ref.start);
    }
    // `loc` itself, or for a line of a kept element, that line of its file
    LocIdx file_loc(LocIdx loc) const;
};

// The key of `Database::def_index`; `scope` is `kRoot` for the top level.
inline std::uint64_t def_key(DefId scope, Sym name) { return pair_key(scope.index, name.index); }

inline DefId Database::def_named(DefId scope, Sym name) const {
    DefId found = kNoDef;
    def_index.find(def_key(scope, name), found.index);
    return found;
}

} // namespace spice::query::old
