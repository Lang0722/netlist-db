// The rows of the flat tables of a document (document.h): the levels and the
// definitions of its names, and what each word of a file was read as. A deck
// has a site for nearly every word, so the rows of a file are small and keep
// 32-bit offsets: a word past 4 GiB of its text is not in them. Places are
// byte offsets of the texts, whose `\` lines are joined.
#pragma once

#include <cstddef>
#include <cstdint>

namespace spice::editor {

// No level, file or definition
constexpr std::uint32_t kNone = UINT32_MAX;

// `len` bytes of a file from byte `start`
struct ByteSpan {
    std::size_t start = 0;
    std::size_t len = 0;
};

// ------------------------------------------------------------- the names

// The top level of a file read for itself, the body of a `.subckt`, or the
// statements after an `.alter` line. Names are looked up here, then in
// `parent`, and so on.
struct NameLevel {
    std::uint32_t parent = kNone; // kNone: the level of a file
    std::uint32_t owner = kNone;  // the definition of the subckt whose body it is
};

enum class DefKind : std::uint32_t { Subckt, Model, Param, Func, Port };

// Definitions are in text order, each file where its first include line
// stands.
struct NameDef {
    DefKind kind = DefKind::Subckt;
    std::uint32_t file = 0;
    std::uint32_t level = 0; // the level that holds the definition
    // A subckt: the level of its body (else kNone), and the number of its
    // ports, which are the definitions right after it
    std::uint32_t body = kNone;
    std::uint32_t ports = 0;
    ByteSpan name;
    ByteSpan text; // a subckt: from `.subckt` to the end of its `.ends` line
};

// A name of a `.global` statement
struct GlobalName {
    std::uint32_t file = 0;
    std::uint32_t start = 0;
    std::uint32_t len = 0;
};

// -------------------------------------------------- the words of a file

enum class SiteKind : std::uint8_t {
    Callee,   // the subckt name of an `X` line
    Pin,      // a node of an `X` line
    Model,    // the model name of a device
    Element,  // the name of an element (its first word)
    Node,     // a node of an element that is no `X` line
    Key,      // the key of a `key=value` of an element
    CardKey,  // the key of a `key=value` of a `.model` card
    Expr,     // a value that is an expression
    Function, // an argument in the header of a `.param` function, or its body
    ModelOrValue, // a word after the nodes of an R, C or L line
};

// A word of a file and what the parser read it as. Kept at 20 bytes.
struct Site {
    std::uint32_t start = 0;
    std::uint32_t len = 0;
    std::uint32_t level = 0; // the level that holds the line
    // A subckt name, a pin, a key: its index in `statements` of its file. A
    // function: its index in `functions` of the document.
    std::uint32_t of = 0;
    // The kind in the low byte; above it, for a pin, its index on the line
    std::uint32_t kind_and_pin = 0;

    SiteKind kind() const { return static_cast<SiteKind>(kind_and_pin & 0xff); }
    std::uint32_t pin() const { return kind_and_pin >> 8; }
};

// What the pins and keys of one element line share: the element name, and
// the subckt that an `X` line calls (length 0: none)
struct SiteLine {
    std::uint32_t element_start = 0;
    std::uint32_t element_len = 0;
    std::uint32_t callee_start = 0;
    std::uint32_t callee_len = 0;
};

// The text of one level: the body of a subckt, or from an `.alter` line to the
// end of the file. kNone: the text of a subckt that no level holds (a
// definition that a later one of its name replaces), which names nothing
struct LevelExtent {
    std::size_t start = 0;
    std::size_t end = 0;
    std::uint32_t level = kNone;
};

struct IncludeLine {
    std::uint32_t line = 0;       // from 1
    std::uint32_t target = kNone; // kNone: the file could not be read
};

enum class ValueOwner : std::uint32_t {
    Param,      // `owner` is the name of the `.param`
    Element,    // the value of the R, C or L line named `owner`
    ElementKey, // the parameter `key` of the element `owner`
};

// A value written as an expression, whose result an editor can show
struct ValueSite {
    std::uint32_t end = 0; // the byte after the value (after its closing quote)
    ValueOwner owner_kind = ValueOwner::Param;
    std::uint32_t owner_start = 0;
    std::uint32_t owner_len = 0;
    std::uint32_t key_start = 0;
    std::uint32_t key_len = 0;
};

// ------------------------------------------------------------ the outline

enum class SymbolKind {
    Subckt,   // the detail: its ports
    Model,    // the detail: `model`
    Param,    // the detail: `param`
    Func,     // the detail: `function`
    Instance, // an `X` line; the detail: the subckt it calls
    // Any other element; the detail: its model (of an R, C or L line: the
    // word after its nodes, a model or a value), or empty
    Device,
    // The entries of a level left out, named `... N more`, with the places of
    // the last one: the outline keeps a limited number of entries that are no
    // subckt
    More,
    // A `.lib` section of the document, named `lib <section>`: it holds the
    // entries of the section (one with none is left out)
    Section,
};

} // namespace spice::editor
