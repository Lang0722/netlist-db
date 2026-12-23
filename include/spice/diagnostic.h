// The errors and warnings of a parse. A statement that cannot be read becomes
// one Diagnostic and the parse goes on; the wording lives in src/messages.cc.
#pragma once

#include <string>

#include "spice/span.h"

namespace spice {

enum class DiagnosticKind {
    Io,                 // a file cannot be read
    NoLibSection,       // `.lib 'file' section`: the file has no such section
    Syntax,             // a statement that does not read
    Unknown,            // a dot command that the parser does not know; it is kept
    OrphanContinuation, // a `+` line with no statement before it
    Unsupported,        // valid HSPICE that this parser does not read yet
    NonHspice,          // syntax of another simulator; ignored
    Encrypted,          // a `.prot freelib` block, skipped
    UnreadBlock,        // a `.variation` or `.design_exploration` block, kept as text, and a
                        // `.control` block whose lines HSPICE ignores
    ControlBlock,       // another `.control` block of ngspice, kept as text: HSPICE has none
    UnreadAnalysis,     // a `.tran`, `.dc`, `.ac`, `.op` or `.temp` line that does not read
    UnreadOutput,       // a `.print`, `.probe`, `.plot` or `.graph` line of which HSPICE
                        // ignores a part, or all
    UnreadMeasure,      // a `.meas` line that does not read
    WordAlone,          // a line with one word, which HSPICE ignores
    Encoding,           // the file is not valid UTF-8; it was read anyway
    LoneCr,             // lone CR line ends, read as line ends
    Semicolon,          // `;` comments, read as `$` comments: HSPICE has none
    StrayEnds,          // `.ends` with no open `.subckt`
    MissingEnds,        // a `.subckt` body with no `.ends`
    TrailingText,       // text after a complete statement
    AlterInSubckt,      // `.alter` inside a `.subckt`
    MissingUnprot,      // `.prot` with no `.unprot`
    NestingTooDeep,     // `.subckt` nested deeper than kMaxNesting
    PlusAfterTitle,     // a `+` line right after the title line
    // A fault of the text of a value (Value::Fault): the statement is kept
    LineInQuotes,       // a line inside quotes that is not a `+` line
    CommentInParens,    // a `*` comment line inside parentheses, with no quotes
    DollarInQuotes,     // a `$` inside quotes
    Braces,             // `{` or `}`, also inside quotes
    BracesOutput,       // the same in a `.print` or `.probe` line
    NodeCount,          // an element with the wrong number of nodes
    NoModel,            // an element line without its model name
    NoSubcktName,       // an X line without a subckt name
    MissingKey,         // a T, U, W, S or B line without a `key=` that it needs
    UnknownElement,     // a line of a letter that is no element (A, O, Y, Z)
    TooManyValues,      // more numbers than names for them
    DigitFirstModel,    // a model name that starts with a digit
    BadSource,          // V, I, E, F, G or H: parts in a form HSPICE does not read
    BadInductors,       // K or L: the inductors do not fit the numbers of the line
    NoValue,            // R, C, L: no value and no parameters
    BadValue,           // R, C, L: text that is not a value
    ConnectNodes,       // `.connect` without exactly two node names
    DuplicatePort,      // a port written twice on a `.subckt` line: kept
    ParamNoValue,       // `.param a` or `.param a=`: skipped
    ReservedName,       // a parameter with the name `time` or `temper`: kept, and HSPICE rejects it
    FuncNoArgs,         // `.param f()=...`: the same
    DataRows,           // a `.data` block with no row, or a row not complete: kept
    PwlOddValues,       // a PWL with an odd number of values: kept, HSPICE warns
    PwlRepeatDropped,   // a PWL repeat time not before its last time point
    // From the netlist build (netlist.h), not the parser
    AnalysisInSubckt,   // a `.tran`, `.dc`, `.ac` or `.op` line in a `.subckt`: not kept
    TempInSubckt,       // a `.temp` line in a `.subckt`: not kept
    StrayCond,          // `.elseif`, `.else` or `.endif` with no open `.if`
    AfterElse,          // `.elseif` or `.else` after the `.else` of its block
    MissingEndif,       // an `.if` block with no `.endif`
    DuplicateSubckt,    // a second definition of a subckt: it replaces the first
    DuplicateModel,     // a second `.model` card of a name: it is the one used
    DuplicateData,      // a second `.data` block of a name: the first is the one used
    IncludeLimit,       // includes that nest or expand too much: skipped
    CircularInclude,    // a file that includes itself, also through others
};

enum class Severity {
    Error,       // a file or a part of the netlist could not be read, or HSPICE
                 // rejects what the parser read
    SyntaxError, // a statement that is not valid (Diagnostic::kept)
    Warning,     // reported, but nothing was dropped from the netlist
};

struct Diagnostic {
    // What the tree has of the statement
    enum class Kept {
        Statement, // all of it, as far as it reads
        Nodes,     // an element line (Record::has_error): its nodes, and the words
                   // and parameters before the error
        Nothing,
    };

    DiagnosticKind kind = DiagnosticKind::Syntax;
    Kept kept = Kept::Statement;
    // Where the statement starts (for an include line: where it ends). Not
    // set for a diagnostic about a whole file.
    Pos pos;
    // The wrong word, or with no length the place where reading stopped. Not
    // set when it is about the whole statement.
    Span at = Span::none();
    std::string message;

    Severity severity() const;
    bool is_warning() const { return severity() == Severity::Warning; }
};

// The name of a kind, as the tools and the queries give it (`syntax_error`,
// `node_count`); some kinds share one
const char* kind_name(DiagnosticKind kind);

} // namespace spice
