// The parse tree: a Deck of SourceFiles, each with a Scope of statements (a
// `.subckt` body is a Scope of its own). A Scope keeps one list per record
// kind, and `order` gives the text order across kinds. Nothing is evaluated.
//
// A SourceFile holds what its own text says, and nothing else. What depends on
// the other files belongs to the Deck: where an include line leads. So a file
// never changes once it is read, and decks share it (ParseOptions::before).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "spice/diagnostic.h"
#include "spice/span.h"
#include "spice/text.h"

namespace spice {

// ---------------------------------------------------------------- values

// A value as written: a number with its scale factor applied (`1k` is
// 1000), or an expression (`2*w`). `text` is the text of either: a number as
// written (`1k`), an expression without its quotes.
class Value {
  public:
    enum class Kind : std::uint8_t { None, Number, Expr };

    // What HSPICE rejects inside the text of a value: it rejects the deck
    enum class Fault : std::uint8_t {
        None,
        // `{` or `}`, also inside quotes (decks `param_braces`,
        // `brace_quoted_param`). Where a value reader stops at them, the
        // statement fails instead.
        Braces,
        // `$` inside quotes: no comment there (deck `rcl_quoted_dollar`)
        DollarInQuotes,
        // A line inside quotes that is not a `+` line: a comment line or a
        // blank line (decks `quoted_cmtline`, `quoted_blank_line`)
        LineInQuotes,
        // A `*` comment line inside open parentheses, with no quotes (deck
        // `paren_cmtline_call`)
        CommentInParens,
        // The last value before text that does not read, in a line with an error
        // (Record::has_error). It can be a part of a longer one: the `a` of
        // `k = a > b ? 1 : 2` (`ut3_x_space`).
        TextAfter,
    };

    Value() : start_(0), kind_(0), quoted_(0), fault_(0) {}
    static Value number(double v, Span text) {
        Value value;
        value.set_text(text);
        value.kind_ = static_cast<std::uint8_t>(Kind::Number);
        value.number_ = v;
        return value;
    }
    // A word that is no value: only its text
    static Value word(Span text) {
        Value value;
        value.set_text(text);
        return value;
    }
    // `quoted`: written in `'...'` or `"..."`
    static Value expr(Span text, bool quoted = false) {
        Value value;
        value.set_text(text);
        value.kind_ = static_cast<std::uint8_t>(Kind::Expr);
        value.quoted_ = quoted;
        return value;
    }

    Kind kind() const { return static_cast<Kind>(kind_); }
    bool is_set() const { return kind() != Kind::None; }
    bool is_number() const { return kind() == Kind::Number; }
    bool is_expr() const { return kind() == Kind::Expr; }
    double as_number() const { return number_; } // when is_number()
    Span text() const {
        Span span;
        span.start = start_;
        span.len = len_;
        span.line = line_;
        return span;
    }
    bool quoted() const { return quoted_ != 0; }
    // text() with its quotes
    Span written() const {
        Span span = text();
        if (quoted()) {
            span.start -= 1;
            span.len += 2;
        }
        return span;
    }
    Fault fault() const { return static_cast<Fault>(fault_); }
    void set_fault(Fault fault) { fault_ = static_cast<std::uint8_t>(fault) & 7u; }

  private:
    // A file in memory is far below 2^48 bytes: the offset shares a word
    // with the kind and the flags, so that a value is 24 bytes.
    static constexpr std::uint64_t kStartMask = (std::uint64_t{1} << 48) - 1;

    void set_text(Span text) {
        start_ = text.start & kStartMask;
        len_ = text.len;
        line_ = text.line;
    }

    std::uint64_t start_ : 48;
    std::uint64_t kind_ : 2;
    std::uint64_t quoted_ : 1;
    std::uint64_t fault_ : 3;
    std::uint32_t len_ = 0;
    std::uint32_t line_ = 0;
    double number_ = 0;
};
static_assert(sizeof(Value) == 24, "Value must stay 24 bytes");

// `key=value`
struct KeyValue {
    Span key;
    Value value;
};

// -------------------------------------------------------------- elements

// An R, C or L line: `Rxxx n1 n2 [words] [key=value...]`. Which of the words
// is the model name, the value, TC1 and so on depends on the model cards that
// the line can use: src/elab/rcl_line.h tells. The coefficients of a C or L line with
// `poly` are items `poly` of `params`, one for each, and there is no word.
struct Passive {
    Span name;
    Span n1, n2;
    Value word;                    // the first one; not set when there is none
    std::vector<Value> more_words; // (`R1 a b 1k` needs no list)
    Value key;                     // the value of the key of its letter (`r=`; the last one wins)
    std::vector<KeyValue> params;  // the other `key=value` parameters
};

// A V or I line: `Vxxx n+ n- [[DC] value] [AC mag [phase]] [func(args)]`, or a P
// line (a port), which has `port=`, `z0=` and more keys: `Pxxx n+ n- [ref [n4 n5]] ...`
struct Source {
    Span name;
    Span n1, n2;
    std::vector<Span> more_nodes; // of a P line
    Value dc;
    Value ac_mag;
    Value ac_phase;
    Span func_name = Span::none(); // `pulse`, `pwl`, `sin`, ...
    // Its arguments, in parentheses also the words that are no value (`td=1n`
    // of `PWL(0 0 1n 1 td=1n)`): Value::word
    std::vector<Value> func_args;
    // How many of them come before the first `key=value` and the repeat `R` of
    // a PWL: the times and values of a PWL
    std::size_t func_values = 0;
    std::vector<KeyValue> func_params; // the `key=value` among them
    std::vector<KeyValue> params;      // those after them, and one item `hb`, `hbac` or `snac`
                                       // for each number after this word
    // (The repeat of a PWL is in these two: `R 1n` is `R=1n`, a bare `R` is `R=0`)

    // From the first argument to the last one; empty, after the name of the
    // function, when there is none
    Span func_text() const {
        if (func_args.empty()) return Span(func_name.end(), func_name.end(), func_name.line);
        const Span first = func_args.front().written();
        return Span(first.start, func_args.back().written().end(), first.line);
    }
};

// An M line: `Mxxx nd ng ns [nb ...] model [l w ...] [key=value...]`
struct Mosfet {
    Span name;
    Span nd, ng, ns;
    Span nb = Span::none();
    std::vector<Span> extra_nodes; // the nodes after the 4th (BSIM-SOI)
    Span model;
    std::vector<Value> positional; // l w ad as pd ps nrd nrs
    std::vector<KeyValue> params;
};

// A D, Q or J line, an element that a model describes:
//     Dxxx n+ n- model [area [pj]] [key=value...]
//     Qxxx nc nb ne [ns] model [area] [key=value...]
//     Jxxx nd ng ns [nb] model [area] [key=value...]
struct ModelElement {
    Span name;
    std::vector<Span> nodes; // with too many, the line has an error
    Span model;
    std::vector<Value> positional; // the numbers after the model name
    std::vector<KeyValue> params;
};

// An X line: `Xxxx n1 n2 ... subckt [key=value...]`
struct SubcktCall {
    Span name;
    std::vector<Span> nodes;
    Span subckt;
    std::vector<KeyValue> params;
};

// An E, F, G or H line (a controlled source)
struct ControlledSource {
    enum class Form : std::uint8_t {
        Linear,      // one input and its gain
        Poly,        // `poly(n)`: n inputs and the coefficients. One coefficient is the gain of
                     // the first input (deck `e_poly_two_one`)
        Pwl,         // n inputs and the points of a table, x then y: `pwl(n)`, `npwl`, `ppwl`
                     // and the gates (`and(2)`), of which `function` has the word
        Behavioral,  // `vol='v(a)*2'`, `cur=`, `noise=`: only keys
        Laplace,     // the coefficients of s^0, s^1, ... of the numerator, then those of the
                     // denominator
        Pole,        // a factor, then a real part and a frequency for each zero; then the same
                     // for the poles
        Ztrans,      // as Laplace, of z^0, z^-1, ...
        Freq,        // a frequency, a magnitude in dB and a phase in degrees for each point
        Foster,      // k0, k1, then a residue and a pole, both complex, for each term
        Delay,       // `td=`
        Opamp,       // no number counts
        Transformer, // the first number is the ratio
        Noise,       // a table of noise: `data=` is the name of the `.data` block
        Vmrf,        // the two inputs I and Q modulate a carrier: `freq=`, `phase=`, `scale=`
    };
    Span name;
    char kind = 'E'; // 'E', 'F', 'G' or 'H'
    Form form = Form::Linear;
    Span n1, n2;
    Span keyword = Span::none();  // `vcvs`, `vcr`, ... when written
    Span function = Span::none(); // `poly`, `pwl`, `laplace`, ... when written
    std::vector<Span> inputs;     // E, G: pairs of nodes; F, H: V sources
    std::vector<Value> coeffs;    // the numbers in the order of the line
    std::size_t denominator = 0;  // Laplace, Pole, Ztrans: the place in `coeffs` of the first
                                  // number after the `/`
    std::vector<KeyValue> params;

    // Whether `inputs` are nodes, else V sources
    bool by_nodes() const { return kind == 'E' || kind == 'G'; }
};

// A K line: `Kxxx L1 L2 coupling`, or `Kxxx L1 [L2 L3 ...] core`
struct MutualInductor {
    Span name;
    std::vector<Span> inductors;
    Value word; // the coupling or the name of a core card: src/elab/element_values.cc tells
    Value key;  // the value of `k=`, a coupling; one of the two is set
    std::vector<KeyValue> params;
};

// A line of an element with any number of nodes: T, U, W (transmission lines), S (S
// parameters), B (an IBIS buffer), N (a dummy device) or L (inductors with a matrix or a ratio
// of turns, two nodes each). The first letter of the name tells which. A list
// (`reluctance=(1,1,1e9)`) is one item of `params` for each value, all with its key.
struct Multiport {
    Span name;
    std::vector<Span> nodes;
    Span model;     // empty when the line names no model
    Span model_key; // `rlgcmodel` of `rlgcmodel=w1`, which is not in `params`; empty on a T or
                    // U line, which writes the name after the nodes
    std::vector<KeyValue> params;
};

// ------------------------------------------------------------ statements

// `.param f(a,b)='a*b'`
struct ParamFunction {
    Span name;
    std::vector<Span> args;
    Value body; // an expression
};

// `.connect node1 node2`
struct Connect {
    Span node1, node2;
};

// One item of `.option`: `name` or `name=value`
struct Option {
    Span name;
    Value value; // not set for a name alone
};

enum class ModelType : std::uint8_t {
    Amp,
    C,
    Core,
    D,
    L,
    Njf,
    Nmos,
    Npn,
    Opt,
    Pjf,
    Pmos,
    Pnp,
    R,
    U,
    W,
    S,
    Sp,      // a table of S, Y or Z parameters
    Unknown, // another word: see Model::type_text
};

// `.model name type [key=value...]`. A list of a W, S or SP card (`lo=1u 0.1u 1u`) is one
// item of `params` for each value, all with the key of the list.
struct Model {
    Span name;
    ModelType type = ModelType::Unknown;
    Span type_text;
    std::vector<KeyValue> params;
};

// One `FILE=` item of a `.data name MER|LAM` block
struct DataFile {
    Span file;
    std::vector<std::pair<Span, std::size_t>> columns; // parameter name = column number
};

// `.data name ...`
struct Data {
    enum class Kind : std::uint8_t {
        Numbers,     // rows of numbers in the netlist
        Expressions, // rows of expressions (after `DATAFORM`)
        Merge,       // `MER`: files joined in series
        Laminate,    // `LAM`: files joined column by column
    };
    Span name;
    Kind kind = Kind::Numbers;
    std::vector<Span> params;       // Numbers, Expressions: the column names
    std::vector<double> numbers;    // Numbers: the values, row by row
    std::vector<Value> expressions; // Expressions: the values, row by row
    std::vector<DataFile> files;    // Merge, Laminate
    Span out = Span::none();        // Merge, Laminate: `OUT=`
};

// One node of `.ic` or `.nodeset`: `v(node)=value`, with the `subckt=`
// name of its line
struct NodeVoltage {
    Span node;
    Value value;
    Span subckt = Span::none();
};

// ------------------------------------------------------------- analyses

// One loop of an analysis: a variable of `.dc`, the frequencies of `.ac`, or
// what follows `sweep`
struct Sweep {
    enum class Kind : std::uint8_t {
        Step,     // `start stop step`
        Lin,      // `lin np start stop`: `np` points
        Dec,      // `dec np start stop`: `np` points for each decade
        Oct,      // `oct np start stop`: `np` points for each octave
        Points,   // `poi np p1 p2 ...`: these points
        Data,     // `data=name`: the rows of the `.data` block `name`
        Monte,    // `monte=count`: this many runs
        Runs,     // `monte=list(1:3 7)`: these runs
        Optimize, // `optimize=name`
    };
    Kind kind = Kind::Step;
    // What is swept: a parameter, a source or `temp`. For Data and Optimize the
    // name after the `=`. None for the frequencies of `.ac` and for Monte and Runs.
    Span name = Span::none();
    // In the order above. Points: without `np`. Runs: the first and the last run
    // of each range (1 3 7 7).
    std::vector<Value> values;
    std::vector<KeyValue> params; // Monte: `firstrun=`. Optimize: `results=`, `model=`
};

// `.op`, `.dc`, `.ac`, `.tran` or `.temp`
struct Analysis {
    enum class Kind : std::uint8_t { Op, Dc, Ac, Tran, Temp };
    Kind kind = Kind::Op;
    Span name; // `tran`
    Span raw;  // the text after the name, `+` lines included
    // Tran: the numbers by their places, step and stop by turns. Op: the times,
    // without the words that say what to print. Temp: the temperatures.
    std::vector<Value> values;
    std::vector<KeyValue> params; // Tran: `start=`, `runlvl=`, `tempvec=` and others
    bool uic = false;             // Tran
    // The first one is the inner loop. Dc: its variables. Ac: its frequencies.
    // Then those after `sweep`.
    std::vector<Sweep> sweeps;
};

// ------------------------------------------------------------- outputs

// What an output line prints, or a measure reads:
//     v(a,b)  vdb(out)  i2(m1)  isub(x1.p)  lx7(m1)  y=par('v(a)*2')  power
struct OutputVariable {
    Span label = Span::none(); // `y`
    // `v`, `lx7`, `par`; a word alone (`power`); none for an expression with no word before it
    // (`'v(a)*2'`, `-i(v1)`)
    Span function = Span::none();
    std::vector<Span> names; // in the parentheses: nodes or elements, `a` and `b` of `v(a,b)`
    Value expression;        // of `par`, `deriv` and `integ`, or alone
};

// `.print`, `.probe`, `.plot` or `.graph`. What HSPICE ignores in it is not here: a
// diagnostic says so.
struct Output {
    Span name;                    // `print`
    Span raw;                     // the text after the name, `+` lines included
    Span analysis = Span::none(); // `tran`; none: the line has no such word
    std::vector<OutputVariable> variables;
};

// A word of a measure with what follows it: `trig v(a) val=0.5 rise=1`
struct MeasurePart {
    enum class Kind : std::uint8_t {
        Trig,
        Targ, // one time each: the result is the second one less the first one
        Find,
        When,
        Deriv,
        Avg,
        EmAvg,
        Integ,
        Min,
        Max,
        Pp,
        Rms, // of one variable
        Err1,
        Err2,
        Err3,  // of two (`err` is `err1`)
        Param, // `param='m1*2'`
    };
    Kind kind = Kind::Trig;
    // One; two for `when v(a)=v(b)` and `err1 v(a) v(b)`; none for `trig at=1n` and `param`
    std::vector<OutputVariable> variables;
    // `val=0.5`, `rise=1`. The `0.5` of `when v(a)=0.5` has no key, and `reverse` no value.
    // Param: the equation, first, with the key `param`
    std::vector<KeyValue> params;
};

// `.meas tran delay trig v(a) val=0.5 rise=1 targ v(b) val=0.5 fall=1`
struct Measure {
    Span name;                      // `meas`
    Span raw;                       // the text after the name, `+` lines included
    Span analysis = Span::none();   // `tran`; none: the line has no such word
    Span result;                    // `delay`
    std::vector<MeasurePart> parts; // one, or `trig` and `targ`, `find` or `deriv` and `when`
};

// A dot command kept as written: the analyses that are no Analysis (`.noise`, ...)
// and every command the parser does not know
struct Command {
    Span name; // `noise`
    Span raw;  // the text after the name, `+` lines included; for `.variation`, the
               // block up to `.end_variation`
};

// The lines of a `.prot freelib` block, or a whole file that is encrypted: only HSPICE can read the
// text. (What is in a plain `.prot` region counts, as in HSPICE.)
struct EncryptedBlock {
    std::uint32_t first_line = 0;
    std::uint32_t last_line = 0;
};

// An `.include` or `.lib 'file' section` line. Where it leads: Deck::included
struct Include {
    Span file;                   // without its quotes
    Span section = Span::none(); // of a `.lib` line
    Pos pos;                     // the end of the line
};

// An `.if`, `.elseif`, `.else` or `.endif` line. A block can open in one file
// and close in another, so the reader of the tree matches them, not the parser.
struct CondLine {
    enum class Kind : std::uint8_t { If, ElseIf, Else, EndIf };
    Kind kind = Kind::If;
    Span condition = Span::none(); // If, ElseIf: the text in the parentheses
    Pos pos;
};

// An `.alter` line. The records after it, up to the next Alter, are those
// of that run.
struct Alter {
    Pos pos;
};

struct Subckt;

// ----------------------------------------------------------------- scope

// The kind of a record, and so the list of the Scope that holds it
enum class RecordKind : std::uint8_t {
    Resistor,
    Capacitor,
    Inductor,
    VoltageSource,
    CurrentSource,
    Port,
    Mosfet,
    Bjt,
    Jfet,
    Diode,
    SubcktCall,
    ControlledSource,
    MutualInductor,
    Multiport,
    Param,
    ParamFunction,
    Global,
    Connect,
    Option,
    Model,
    Data,
    InitialCondition,
    Nodeset,
    Analysis,
    Output,
    Measure,
    Command,
    EncryptedBlock,
    IgnoredEnd,
    Include,
    CondLine,
    Alter,
    Subckt,
};

// One record of a Scope: `index` in the list of its `kind`
struct Record {
    RecordKind kind = RecordKind::Resistor;
    // An element line with an error, which is in the diagnostics of the scope.
    // Its nodes are read. Of its words and parameters, those after the error can
    // be missing.
    bool has_error = false;
    std::uint32_t index = 0;
};

// The statements of one level: a file, or the body of a `.subckt`
struct Scope {
    std::vector<Passive> resistors;
    std::vector<Passive> capacitors;
    std::vector<Passive> inductors;
    std::vector<Source> voltage_sources;
    std::vector<Source> current_sources;
    std::vector<Source> port_elements;
    std::vector<Mosfet> mosfets;
    std::vector<ModelElement> bjts;
    std::vector<ModelElement> jfets;
    std::vector<ModelElement> diodes;
    std::vector<SubcktCall> subckt_calls;
    std::vector<ControlledSource> controlled_sources;
    std::vector<MutualInductor> mutual_inductors;
    std::vector<Multiport> multiports;

    std::vector<KeyValue> params;
    std::vector<ParamFunction> param_functions;
    std::vector<Span> globals;
    std::vector<Connect> connects;
    std::vector<Option> options;
    std::vector<Model> models;
    std::vector<Data> data;
    std::vector<NodeVoltage> initial_conditions; // `.ic`
    std::vector<NodeVoltage> nodesets;           // `.nodeset`
    std::vector<Analysis> analyses;
    std::vector<Output> outputs;
    std::vector<Measure> measures;
    std::vector<Command> commands;
    std::vector<EncryptedBlock> encrypted_blocks;
    // The lines of `.end` in a file that is not a top file: HSPICE ignores
    // them with a warning and reads on.
    std::vector<std::uint32_t> ignored_ends;

    std::vector<Include> includes;
    std::vector<CondLine> cond_lines;
    std::vector<Alter> alters;
    std::vector<Subckt> subckts;

    // Every record above, in text order
    std::vector<Record> order;

    // In the order they were found
    std::vector<Diagnostic> diagnostics;

    // Appends `item` to `list`, a list of this scope, as the next record
    template <class T>
    void add(RecordKind kind, std::vector<T>& list, T item, bool has_error = false) {
        order.push_back({kind, has_error, static_cast<std::uint32_t>(list.size())});
        list.push_back(std::move(item));
    }
};

// `.subckt name ports... [key=value...]` (or `.macro`) with its body
struct Subckt {
    Span name;
    std::vector<Span> ports;
    std::vector<KeyValue> params;
    Scope body;
    // From the `.` of `.subckt` to the end of its `.ends` statement (with no
    // `.ends`: to `.end`, or the end of the file)
    Span text;
};

// ------------------------------------------------------------------ deck

// How line 1 of a top file is read. HSPICE ignores line 1 of the top file
// (the title line), also when it is a dot command. Included files have no
// title line.
enum class TitleLine {
    // As HSPICE, but for a file that starts with `.subckt`, `.macro`, `.lib`,
    // `.inc`, `.include`, `.model`, `.prot` or `.protect`: it is a library
    // loaded directly, and line 1 is parsed.
    Auto,
    Yes, // line 1 is the title and is not parsed
    No,  // line 1 is parsed like the other lines
};

// What the parser did with line 1 of a top file
struct TitleLineInfo {
    Span line;            // line 1, without its line end
    bool skipped = false; // true: line 1 is the title line and was not parsed
    std::string message;  // what was done, and why
};

// The `.end` line of a top file: HSPICE reads nothing after it
struct AfterEnd {
    std::uint32_t line = 0;  // the line of `.end`
    std::size_t start = 0;   // its offset in the text
    std::uint32_t lines = 0; // the lines after it that are statements
};

// One parsed file, or one `.lib` section of a file: its text, how that is read,
// and what the parser makes of the two.
//
// The spans point into `text`. For a section, this is the section alone; the
// lines that DecodedText names are then still those of the file, but those of
// `joins` count from 0 in `text`.
struct SourceFile : DecodedText {
    std::string path;
    std::string section; // empty for a whole file

    // The parse stops at `.end`, and line 1 can be a title
    bool is_top = false;
    TitleLine title_line = TitleLine::No;
    // The line of the file where `text` starts: 1 for a whole file
    std::uint32_t first_line = 1;

    bool has_backslash = false; // `text` has a `\`
    Scope root;
    bool has_title_info = false;
    TitleLineInfo title_info;
    bool has_after_end = false;
    AfterEnd after_end;
};

struct IncludeResult {
    static constexpr std::uint32_t kNoFile = UINT32_MAX;
    std::uint32_t file = kNoFile; // an index in Deck::files
    Diagnostic error;             // when `file` is kNoFile: why
    // When `file` is kNoFile: the path as the line spells it, and the
    // section of a `.lib` call (empty for a whole file)
    std::string path;
    std::string section;
    bool ok() const { return file != kNoFile; }
};

// The longest chain of includes followed: HSPICE reads a chain of 1000 files
constexpr std::size_t kMaxIncludeDepth = 1100;

struct FileRead; // src/deck/file_read.h

// The top files and every file they include, each read once
struct Deck {
    std::vector<std::shared_ptr<const SourceFile>> files;
    std::vector<std::uint32_t> top_files; // indexes in `files`, in the order given
    // Of every include line, in the order of `files` and then of their text
    std::vector<IncludeResult> includes;
    std::unordered_map<const Include*, std::uint32_t> include_index; // in `includes`
    // For each ParseOptions::lib_overrides entry: whether it changed a call
    std::vector<bool> lib_override_matched;
    // How each of `files` was read, for a later read of the deck
    std::vector<std::shared_ptr<const FileRead>> reads;

    // Where an include line of one of the files leads
    const IncludeResult& included(const Include& line) const {
        return includes[include_index.find(&line)->second];
    }
};

} // namespace spice
