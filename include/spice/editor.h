/* What a language server needs of a parse: a C header over `src/editor/`.
 * A document keeps the texts, what each word was read as (the sites), the
 * definitions with their levels, the outline and the diagnostics; not the
 * parse tree. The view's pointers stay good until `spice_free_document`; a
 * loaded document is never changed, so threads can share it.
 *
 * Places are byte offsets of the texts, whose `\` lines are joined; the outline
 * and the place functions give places of the files as they are written. The
 * per-file tables keep 32-bit offsets (a deck has a site for nearly every
 * word): a word past 4 GiB of its text is not in them. The folds and the
 * split of a file need no document.
 */
#ifndef SPICE_EDITOR_H
#define SPICE_EDITOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "spice/query.h" /* spice_str, spice_supply */

#ifdef __cplusplus
extern "C" {
#endif

/* No level, file or definition */
#define SPICE_NONE UINT32_MAX

/* `len` bytes of a file from byte `start` */
typedef struct spice_span {
    size_t start;
    size_t len;
} spice_span;

/* ------------------------------------------------------------ the names */

/* The top level of a file read for itself, the body of a `.subckt`, or the
 * statements after an `.alter` line. Names are looked up here, then in
 * `parent`, and so on. */
typedef struct spice_level {
    uint32_t parent; /* SPICE_NONE: the level of a file */
    uint32_t owner;  /* the definition of the subckt whose body it is, or SPICE_NONE */
} spice_level;

typedef enum spice_def_kind {
    SPICE_DEF_SUBCKT,
    SPICE_DEF_MODEL,
    SPICE_DEF_PARAM,
    SPICE_DEF_FUNC,
    SPICE_DEF_PORT
} spice_def_kind;

/* Definitions are in text order, each file where its first include line
 * stands. */
typedef struct spice_def {
    uint32_t kind;  /* spice_def_kind */
    uint32_t file;
    uint32_t level; /* the level that holds the definition */
    /* A subckt: the level of its body (else SPICE_NONE), and the number
     * of its ports, which are the definitions right after it */
    uint32_t body;
    uint32_t ports;
    spice_span name;
    spice_span text; /* a subckt: from `.subckt` to the end of its `.ends` line */
} spice_def;

/* A name of a `.global` statement */
typedef struct spice_place {
    uint32_t file;
    uint32_t start;
    uint32_t len;
} spice_place;

/* ------------------------------------------------- the words of a file */

typedef enum spice_site_kind {
    SPICE_SITE_CALLEE,  /* the subckt name of an `X` line */
    SPICE_SITE_PIN,     /* a node of an `X` line */
    SPICE_SITE_MODEL,   /* the model name of a device */
    SPICE_SITE_ELEMENT, /* the name of an element (its first word) */
    SPICE_SITE_NODE,    /* a node of an element that is no `X` line */
    SPICE_SITE_KEY,     /* the key of a `key=value` of an element */
    SPICE_SITE_CARD_KEY, /* the key of a `key=value` of a `.model` card */
    SPICE_SITE_EXPR,    /* a value that is an expression */
    /* An argument in the header of a `.param` function, or its body */
    SPICE_SITE_FUNCTION,
    /* The value of an R, C or L line with no model after it: a lone word
     * there can be a model name */
    SPICE_SITE_MODEL_OR_VALUE
} spice_site_kind;

/* A word of a file and what the parser read it as. Kept at 20 bytes: a deck
 * has one for nearly every word. */
typedef struct spice_site {
    uint32_t start;
    uint32_t len;
    uint32_t level; /* the level that holds the line */
    /* A subckt name, a pin, a key: its index in `statements` of its file.
     * A function: its index in `functions` of the document. */
    uint32_t of;
    /* spice_site_kind in the low byte; above it, for a pin, its index on
     * the line */
    uint32_t kind_and_pin;
} spice_site;

/* What the pins and keys of one element line share: the element name, and
 * the subckt that an `X` line calls (length 0: none) */
typedef struct spice_statement {
    uint32_t element_start;
    uint32_t element_len;
    uint32_t callee_start;
    uint32_t callee_len;
} spice_statement;

/* The text of one level: the body of a subckt, or from an `.alter` line to
 * the end of the file. SPICE_NONE: the text of a subckt that no level holds
 * (a definition that a later one of its name replaces), which names nothing */
typedef struct spice_extent {
    size_t start;
    size_t end;
    uint32_t level;
} spice_extent;

typedef struct spice_include_line {
    uint32_t line;   /* from 1 */
    uint32_t target; /* SPICE_NONE: the file could not be read */
} spice_include_line;

typedef enum spice_value_owner {
    SPICE_VALUE_PARAM,       /* `owner` is the name of the `.param` */
    SPICE_VALUE_ELEMENT,     /* the value of the R, C or L line named `owner` */
    SPICE_VALUE_ELEMENT_KEY  /* the parameter `key` of the element `owner` */
} spice_value_owner;

/* A value written as an expression, whose result an editor can show */
typedef struct spice_value_site {
    uint32_t end;   /* the byte after the value (after its closing quote) */
    uint32_t owner_kind; /* spice_value_owner */
    uint32_t owner_start;
    uint32_t owner_len;
    uint32_t key_start;
    uint32_t key_len;
} spice_value_site;

/* A whole file or a `.lib` section of one. Included files that cannot be
 * read come last, with no text. */
typedef struct spice_document_file {
    spice_str path;    /* as the deck reads it */
    spice_str section; /* a null `text`: a whole file */
    spice_str text;    /* in UTF-8, its `\` lines joined */
    /* The level of its first include line; SPICE_NONE when no level reads
     * the file */
    uint32_t level;
    uint32_t base_line; /* the number of lines of the file before `text` */
    /* Line 1 of a deck, which HSPICE does not read */
    bool has_title;
    spice_span title;
    const spice_site* sites; /* sorted by `start` */
    size_t site_count;
    const spice_statement* statements;
    size_t statement_count;
    const spice_extent* extents;
    size_t extent_count;
    const spice_include_line* includes;
    size_t include_count;
    const spice_value_site* values; /* sorted by `end` */
    size_t value_count;
} spice_document_file;

/* ---------------------------------------------------------- the places */

/* A place in a file as it is written, before its `\` lines are joined: a
 * line of the file (from 0) and a byte of that line. The text of a file has
 * its `\` lines joined, so a byte of a joined line can stand on a later line
 * of the file; `spice_document_place` and `spice_document_offset` convert. */
typedef struct spice_text_place {
    uint32_t line;
    size_t column;
} spice_text_place;

typedef struct spice_text_range {
    spice_text_place start;
    spice_text_place end;
} spice_text_range;

/* ---------------------------------------------------------- the outline */

typedef enum spice_symbol_kind {
    SPICE_SYMBOL_SUBCKT, /* the detail: its ports */
    SPICE_SYMBOL_MODEL,  /* the detail: `model` */
    SPICE_SYMBOL_PARAM,  /* the detail: `param` */
    SPICE_SYMBOL_FUNC,   /* the detail: `function` */
    SPICE_SYMBOL_INSTANCE, /* an `X` line; the detail: the subckt it calls */
    SPICE_SYMBOL_DEVICE,   /* any other element; the detail: its model, or empty */
    /* The entries of a level left out, named `... N more`, with the places
     * of the last one: the outline keeps a limited number of entries that
     * are no subckt */
    SPICE_SYMBOL_MORE,
    /* A `.lib` section of the document, named `lib <section>`: it holds the
     * entries of the section (one with none is left out) */
    SPICE_SYMBOL_SECTION
} spice_symbol_kind;

/* An entry of the outline. A level holds its subckts, each followed by the
 * entries inside it, then its other entries; both in text order. The
 * entries of the whole file come first, then the sections in file order. */
typedef struct spice_symbol {
    uint32_t kind;   /* spice_symbol_kind */
    uint32_t parent; /* the entry that holds it (an earlier one), or SPICE_NONE */
    uint32_t file;
    spice_str name;
    spice_str detail;
    spice_text_range range;     /* the whole text of the entry */
    spice_text_range selection; /* its name */
} spice_symbol;

/* ------------------------------------------------------ the diagnostics */

/* What the parser could not read, about bytes `start` to `end` of `file` */
typedef struct spice_fault {
    uint32_t file;
    bool warning; /* else an error */
    size_t start;
    size_t end;
    spice_str message;
} spice_fault;

/* --------------------------------------------------------- the document */

typedef struct spice_document_view {
    /* The document and its includes, then each section with its includes;
     * last, the files that cannot be read */
    const spice_document_file* files;
    size_t file_count;
    const spice_level* levels;
    size_t level_count;
    const spice_def* defs;
    size_t def_count;
    const spice_place* globals;
    size_t global_count;
    /* The arguments of `.param` function `f` (spans in its file) are
     * `arguments[functions[f]]` up to `arguments[functions[f + 1]]`;
     * `functions` has `function_count + 1` entries */
    const spice_span* arguments;
    const uint32_t* functions;
    size_t function_count;
    /* The outline of the document */
    const spice_symbol* symbols;
    size_t symbol_count;
    /* In file order, then text order */
    const spice_fault* faults;
    size_t fault_count;
} spice_document_view;

typedef struct spice_document spice_document;

typedef struct spice_document_options {
    spice_str path; /* the document */
    /* Not read: the `.lib` sections that the document defines are parsed
     * with it, each for itself, from the file on disk */
    const spice_str* sections;
    size_t section_count;
    /* The editor's texts in place of files (see spice/query.h); null:
     * every file is read from disk */
    spice_supply supply;
    void* supply_context;
} spice_document_options;

/* Parses the document and its includes as spice_load does, with
 * SPICE_TITLE_AUTO, and the `.lib` sections it defines (at most 200). The
 * levels of the tables are those of the Netlist of each (spice/netlist.h).
 * A file that cannot be read is a fault of the document. Null only when out
 * of memory. */
spice_document* spice_document_load(const spice_document_options* options);
const spice_document_view* spice_document_view_of(const spice_document* document);
void spice_free_document(spice_document* document);

/* The written place of byte `offset` of the text of file `file` (past the
 * text: its end). A byte between two pieces of a joined line (the space that a
 * `\` leaves) is at the end of the piece before it, and so is its line
 * break. */
spice_text_place spice_document_place(const spice_document* document, size_t file,
                                      size_t offset);

/* The byte of the text of file `file` at the written place `place`: a column
 * past the end of its line is the end of the line, and one on the `\` or the
 * `+` of a joined line is the nearest end of what the line gives to it.
 * SIZE_MAX: the text has no such line. */
size_t spice_document_offset(const spice_document* document, size_t file,
                             spice_text_place place);

/* The line after the last one that the text of file `file` covers (the
 * first is its `base_line`) */
uint32_t spice_document_end_line(const spice_document* document, size_t file);

/* Line `line` of file `file` as it is written, without its line break; a
 * null text when the text of the file has no such line */
spice_str spice_document_line(const spice_document* document, size_t file, uint32_t line);

/* The full name of `command`, a lower-case dot command without its dot
 * (`inc` gives `include`); any other word is given back as is. */
spice_str spice_canonical_command(spice_str command);

/* ------------------------------------------------------------ the folds */

/* Lines `start` to `end` of a text, from 0, that an editor can fold (line
 * `start` stays shown): a block from the statement that opens it to the line
 * before the one that closes it (`.subckt`, `.lib <section>`, `.data`,
 * `.prot`, a branch of an `.if`, the run of an `.alter`), a statement of
 * several lines, or a run of comment lines */
typedef struct spice_fold {
    uint32_t start;
    uint32_t end;
    bool comment; /* a run of comment lines */
} spice_fold;

typedef struct spice_folds spice_folds;

/* The folds of `text`, a file as it is written (the buffer of an editor),
 * read by the rules of the parser but not parsed, so that a text with errors
 * folds too. A line starts one fold. At most `limit` of them (SIZE_MAX: all):
 * of more, the blocks first (the outermost first, then the first in the
 * text), then the statements and comment runs, the longest first, all those
 * of one length or none. Null only when out of memory. */
spice_folds* spice_folds_of(spice_str text, size_t limit);
const spice_fold* spice_folds_view(const spice_folds* folds, size_t* count);
void spice_free_folds(spice_folds* folds);

/* ------------------------------------------------------------ the split */

/* A copy of a long file in parts that an editor takes: the file `X.split.ext`
 * includes the parts `X.split.001.ext`, ... in their order, and with each of
 * those `.include` lines replaced by its file it is the original, byte for
 * byte, apart from the comment lines that say what the files are. A part
 * ends only between two statements outside of blocks; a `.subckt` or a
 * `.lib` section keeps its first and last statement in `X.split.ext`, other
 * blocks stay whole. */

/* An amount of text; as a limit, the most that a part holds of the original */
typedef struct spice_split_size {
    size_t bytes;
    size_t lines;
} spice_split_size;

typedef struct spice_split_file {
    spice_str name;
    spice_str text;
    spice_split_size size; /* of the original */
} spice_split_file;

/* A piece of the original longer than the limit that cannot be split */
typedef struct spice_split_long {
    size_t file; /* the file that holds it */
    size_t line; /* its first line in the original, from 1 */
    spice_split_size size;
} spice_split_long;

typedef struct spice_split_view {
    /* The file that includes the parts, then the parts in their order; none
     * when `error` (a text not null) says why */
    const spice_split_file* files;
    size_t file_count;
    const spice_split_long* long_pieces;
    size_t long_count;
    spice_str error;
} spice_split_view;

typedef struct spice_split spice_split;

/* The copy of `text`, the bytes of the file named `name` (without its
 * folder), in parts of at most `limit` each. `path` names the file in the
 * error of a text within the limit. Null only when out of memory. */
spice_split* spice_split_plan(spice_str path, spice_str name, spice_str text,
                              spice_split_size limit);
const spice_split_view* spice_split_view_of(const spice_split* split);
void spice_free_split(spice_split* split);

/* Whether `file` is the name of a file that a split of `original` writes */
bool spice_split_names(spice_str original, spice_str file);

#ifdef __cplusplus
}
#endif

#endif
