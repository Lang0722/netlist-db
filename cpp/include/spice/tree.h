// The parse tree: what the parser makes of the netlist files.
//
// A Deck holds the files that were read. A SourceFile holds its text and
// one Scope, the statements at file level. A `.subckt` body is a Scope of
// its own, inside its Subckt.
//
// A Scope keeps each kind of record in its own list (`mosfets`, `params`,
// `models`, ...), so a reader of one kind walks one plain array. The list
// `order` gives the netlist order across kinds: one entry for each record,
// in the order of the text.
//
// Texts are Spans into the text of the file (see span.h); `text_of` reads
// them. Nothing here is evaluated: a value is a number as written or the
// text of an expression.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "spice/diagnostic.h"
#include "spice/span.h"

namespace spice {

// ---------------------------------------------------------------- values

// A value as written: a number with its scale factor applied (`1k` is
// 1000), or the text of an expression, without its quotes (`2*w`).
class Value {
  public:
    enum class Kind : std::uint8_t { None, Number, Expr };

    Value() : kind_(Kind::None), number_(0) {}
    static Value number(double v) {
        Value value;
        value.kind_ = Kind::Number;
        value.number_ = v;
        return value;
    }
    static Value expr(Span text) {
        Value value;
        value.kind_ = Kind::Expr;
        value.expr_ = text;
        return value;
    }

    Kind kind() const { return kind_; }
    bool is_set() const { return kind_ != Kind::None; }
    bool is_number() const { return kind_ == Kind::Number; }
    bool is_expr() const { return kind_ == Kind::Expr; }
    double as_number() const { return number_; } // when is_number()
    Span as_expr() const { return expr_; }       // when is_expr()

  private:
    Kind kind_;
    union {
        double number_;
        Span expr_;
    };
};
static_assert(sizeof(Value) == 24, "Value must stay 24 bytes");

// `key=value`
struct KeyValue {
    Span key;
    Value value;
};

// A value with its text as written (an expression with its quotes): the
// numbers after a model name, `DC` and `AC` values.
struct TextValue {
    Span text = Span::none();
    Value value;

    bool is_set() const { return text.is_set(); }
};

// -------------------------------------------------------------- elements

// An R, C or L line: `Rxxx n1 n2 [model] [value] [tc1 [tc2]] [key=value...]`
struct Passive {
    Span name;
    Span n1, n2;
    Span model = Span::none();
    Value value; // not set when the line gives none
    // The line has words after its nodes and the parameter of its letter
    // (`R1 a b rval 0.004 r=5k`): `value` is that parameter, and the fields
    // do not tell every word. HSPICE can use a word instead: a reader of
    // the value reads the words again (see src/elab/rcl_line.h).
    bool word_and_key = false;
    std::vector<TextValue> positional; // tc1, tc2
    std::vector<KeyValue> params;
};

// A V or I line: `Vxxx n+ n- [[DC] value] [AC mag [phase]] [func(args)]`
struct Source {
    Span name;
    Span n1, n2;
    TextValue dc;
    TextValue ac_mag;
    TextValue ac_phase;
    Span func_name = Span::none(); // `pulse`, `pwl`, `sin`, ...
    Span func_args = Span::none(); // the text of its arguments
    std::vector<KeyValue> params;
};

// An M line: `Mxxx nd ng ns [nb ...] model [l w ...] [key=value...]`
struct Mosfet {
    Span name;
    Span nd, ng, ns;
    Span nb = Span::none();
    std::vector<Span> extra_nodes; // the nodes after the 4th (BSIM-SOI)
    Span model;
    std::vector<TextValue> positional; // l w ad as pd ps nrd nrs
    std::vector<KeyValue> params;
};

// A Q line: `Qxxx nc nb ne [ns] model [area] [key=value...]`
struct Bjt {
    Span name;
    Span nc, nb, ne;
    Span ns = Span::none();
    Span model;
    std::vector<TextValue> positional; // area
    std::vector<KeyValue> params;
};

// A D line: `Dxxx n+ n- model [area [pj]] [key=value...]`
struct Diode {
    Span name;
    Span nplus, nminus;
    Span model;
    std::vector<TextValue> positional; // area, pj
    std::vector<KeyValue> params;
};

// An X line: `Xxxx n1 n2 ... subckt [key=value...]`
struct SubcktCall {
    Span name;
    std::vector<Span> nodes;
    Span subckt;
    std::vector<KeyValue> params;
};

// The table of an E or G line written as `pwl(1) ...` or `pwl(2) ...`
struct ControlledPwl {
    Span function; // `pwl`, `npwl` or `ppwl`
    std::size_t dimensions = 1;
    std::vector<std::pair<Value, Value>> points;
};

// An E, F, G or H line (a controlled source)
struct ControlledSource {
    Span name;
    char kind = 'E'; // 'E', 'F', 'G' or 'H'
    Span n1, n2;
    Span keyword = Span::none(); // `vcvs`, `vol`, `poly`, ... when written
    bool has_poly = false;
    std::size_t poly = 0;        // the N of `poly(N)`, when `has_poly`
    std::unique_ptr<ControlledPwl> pwl;
    std::vector<std::pair<Span, Span>> ctrl_nodes; // E, G: controlling node pairs
    std::vector<Span> ctrl_sources;                // F, H: controlling V sources
    std::vector<Value> coeffs;
    std::vector<KeyValue> params;
};

// A K line: `Kxxx L1 L2 coupling`
struct MutualInductor {
    Span name;
    Span l1, l2;
    Value coupling;
    std::vector<KeyValue> params;
};

// An element line of a letter with no reader of its own: its nodes and
// parameters as written.
struct OtherElement {
    Span name;
    char letter = '?'; // the first letter of the name, in lower case
    std::vector<Span> nodes;
    std::vector<KeyValue> params;
};

// ------------------------------------------------------------ statements

// `.param f(a,b)='a*b'`
struct ParamFunction {
    Span name;
    std::vector<Span> args;
    Span body; // the expression, without its quotes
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
    Amp, C, Core, D, L, Njf, Nmos, Npn, Opt, Pjf, Pmos, Pnp, R, U, W, S,
    Unknown, // another word: see Model::type_text
};

// `.model name type [key=value...]`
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
    std::vector<Span> params;        // Numbers, Expressions: the column names
    std::vector<double> numbers;     // Numbers: the values, row by row
    std::vector<Value> expressions;  // Expressions: the values, row by row
    std::vector<DataFile> files;     // Merge, Laminate
    Span out = Span::none();         // Merge, Laminate: `OUT=`
};

// One node of `.ic` or `.nodeset`: `v(node)=value`, with the `subckt=`
// name of its line
struct NodeVoltage {
    Span node;
    Value value;
    Span subckt = Span::none();
};

// One word of a command that is kept as written (see Command)
struct Token {
    enum class Kind : std::uint8_t { KeyValue, Value, V, I };
    Kind kind = Kind::Value;
    Span text = Span::none(); // KeyValue: the key; V, I: the node name
    Value value;              // KeyValue, Value
};

// A dot command that the parser keeps as written: the analyses and outputs
// (`.tran`, `.dc`, `.print`, `.meas`, ...) and every command it does not
// know.
struct Command {
    Span name;                 // `tran`
    std::vector<Token> tokens; // best effort; empty when the text does not read as words
    Span raw;                  // the text after the name, `+` lines included
};

// The lines of a `.prot` ... `.unprot` region whose text was not read
struct ProtectedRegion {
    std::uint32_t first_line = 0;
    std::uint32_t last_line = 0;
};

// An `.include` or `.lib 'file' section` line. `request` is the index of
// its result in Deck::includes.
struct Include {
    Pos pos; // the end of the line
    std::uint32_t request = 0;
};

// An `.if`, `.elseif`, `.else` or `.endif` line. A block can open in one
// file and close in another, so the lines are matched by the reader of the
// tree, not by the parser.
struct CondLine {
    enum class Kind : std::uint8_t { If, ElseIf, Else, EndIf };
    Kind kind = Kind::If;
    Span condition = Span::none(); // If, ElseIf: the text in the parentheses
    Pos pos;
};

// An `.alter` line. The records after it, up to the next Alter, are those
// of that run. `raw` keeps the text from this line to the end of the file.
struct Alter {
    std::size_t index = 0; // from 1: `.alter` #1 describes the second run
    Pos pos;
    Span name; // `alter`
    Span raw;
};

struct Subckt;

// ----------------------------------------------------------------- scope

// The kind of a record, and so the list of the Scope that holds it.
enum class RecordKind : std::uint8_t {
    Resistor, Capacitor, Inductor, VoltageSource, CurrentSource, Mosfet, Bjt,
    Diode, SubcktCall, ControlledSource, MutualInductor, OtherElement,
    Param, ParamFunction, Global, Connect, Option, Model, Data,
    InitialCondition, Nodeset, Command, ProtectedRegion, IgnoredEnd,
    Include, CondLine, Alter, Subckt,
};

// One record of a Scope: `index` in the list of its `kind`.
struct Record {
    RecordKind kind;
    std::uint32_t index;
};

// The statements of one level: a file, or the body of a `.subckt`.
struct Scope {
    // Elements
    std::vector<Passive> resistors;
    std::vector<Passive> capacitors;
    std::vector<Passive> inductors;
    std::vector<Source> voltage_sources;
    std::vector<Source> current_sources;
    std::vector<Mosfet> mosfets;
    std::vector<Bjt> bjts;
    std::vector<Diode> diodes;
    std::vector<SubcktCall> subckt_calls;
    std::vector<ControlledSource> controlled_sources;
    std::vector<MutualInductor> mutual_inductors;
    std::vector<OtherElement> other_elements;

    // Statements
    std::vector<KeyValue> params;
    std::vector<ParamFunction> param_functions;
    std::vector<Span> globals;
    std::vector<Connect> connects;
    std::vector<Option> options;
    std::vector<Model> models;
    std::vector<Data> data;
    std::vector<NodeVoltage> initial_conditions; // `.ic`
    std::vector<NodeVoltage> nodesets;           // `.nodeset`
    std::vector<Command> commands;
    std::vector<ProtectedRegion> protected_regions;
    // The lines of the `.end` statements of a file that is not a top file:
    // HSPICE ignores them with a warning and reads on.
    std::vector<std::uint32_t> ignored_ends;

    // Structure
    std::vector<Include> includes;
    std::vector<CondLine> cond_lines;
    std::vector<Alter> alters;
    std::vector<Subckt> subckts;

    // Every record above, in the order of the netlist text.
    std::vector<Record> order;

    // The errors and warnings of the statements of this level, in the
    // order they were found.
    std::vector<Diagnostic> diagnostics;

    // Adds `item` to `list`, a list of this scope, as the next record.
    template <class T>
    void add(RecordKind kind, std::vector<T>& list, T item) {
        order.push_back({kind, static_cast<std::uint32_t>(list.size())});
        list.push_back(std::move(item));
    }
};

// `.subckt name ports... [key=value...]` (or `.macro`) with its body
struct Subckt {
    Span name;
    std::vector<Span> ports;
    std::vector<KeyValue> params;
    Scope body;
    // The whole definition: from the `.` of `.subckt` to the end of its
    // `.ends` statement (with no `.ends`: to `.end`, or the end of the file).
    Span text;
};

// ------------------------------------------------------------------ deck

// What the parser did with line 1 of a top file (TitleLine::Auto, Yes)
struct TitleLineInfo {
    Span line;            // line 1, without its line end
    bool skipped = false; // true: line 1 is the title line and was not parsed
    std::string message;  // one sentence: what was done, and why
};

// The `.end` line of a top file: HSPICE reads nothing after it.
struct AfterEnd {
    std::uint32_t line = 0;  // the line of `.end`
    std::size_t start = 0;   // its offset in the text
    std::uint32_t lines = 0; // the lines after it that are statements
};

// One parsed file, or one `.lib` section of a file.
struct SourceFile {
    std::string path;
    std::string section; // empty for a whole file
    // The text that the spans point into. For a section: the text of the
    // section alone (its line numbers are those of the file).
    std::string text;
    // The line of the file where `text` starts: 1 for a whole file
    std::uint32_t first_line = 1;
    Scope root;

    bool has_title_info = false;
    TitleLineInfo title_info;
    // TitleLine::NotDot: the title (line 1 with its `+` lines)
    Span title = Span::none();
    bool has_after_end = false;
    AfterEnd after_end;
    // The first line with bytes that are not UTF-8, or 0
    std::uint32_t non_utf8_line = 0;
    // The line that the first lone CR line end ends, or 0
    std::uint32_t lone_cr_line = 0;
};

// The result of one include line
struct IncludeResult {
    static constexpr std::uint32_t kNoFile = UINT32_MAX;
    std::uint32_t file = kNoFile; // an index in Deck::files
    Diagnostic error;             // when `file` is kNoFile: why
    // When `file` is kNoFile: the file that the line asked for, as the
    // line spells its path, and the section of a `.lib` call (empty for a
    // whole file)
    std::string path;
    std::string section;
    bool ok() const { return file != kNoFile; }
};

// The longest chain of includes that is followed. HSPICE reads a chain of
// 1000 files, and a real deck has a short chain.
constexpr std::size_t kMaxIncludeDepth = 1100;

// The parse of a netlist: the top files and every file they include, each
// one read once.
struct Deck {
    std::vector<std::unique_ptr<SourceFile>> files;
    std::vector<std::uint32_t> top_files; // indexes in `files`, in the order given
    std::vector<IncludeResult> includes;  // by Include::request
    // For each ParseOptions::lib_overrides entry: whether it changed a call
    std::vector<bool> lib_override_matched;
};

} // namespace spice
