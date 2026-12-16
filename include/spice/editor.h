/* What a language server needs of a parse: a C header over `src/editor/`.
 * A document keeps the texts, what each word was read as (the sites), the
 * definitions with their levels, the outline and the diagnostics; not the
 * parse tree. The view's pointers stay good until `spice_free_document`; a
 * loaded document is never changed, so threads can share it.
 *
 * Places are byte offsets. The per-file tables keep 32-bit offsets (a deck has
 * a site for nearly every word): a word past 4 GiB of its text is not in them.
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
 * the end of the file */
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

/* ---------------------------------------------------------- the outline */

typedef enum spice_symbol_kind {
    SPICE_SYMBOL_SUBCKT,
    SPICE_SYMBOL_MODEL,
    SPICE_SYMBOL_PARAM,
    SPICE_SYMBOL_FUNC,
    SPICE_SYMBOL_INSTANCE, /* an `X` line */
    SPICE_SYMBOL_DEVICE,   /* any other element */
    /* A count of the entries of a level left out: the outline keeps a
     * limited number of entries that are no subckt */
    SPICE_SYMBOL_MORE
} spice_symbol_kind;

/* An entry of the outline. The entries of a level are its subckts, each
 * followed by the entries inside it (one `depth` more), then its other
 * entries; both in text order. */
typedef struct spice_symbol {
    uint32_t file;
    uint32_t depth; /* 0: of the file itself */
    uint32_t kind;  /* spice_symbol_kind */
    /* A subckt: its definition. SPICE_SYMBOL_MORE: how many were left
     * out. */
    uint32_t of;
    spice_span name;   /* SPICE_SYMBOL_MORE: the name of the last one left out */
    /* An `X` line: the subckt it calls; a device: its model (length 0:
     * none) */
    spice_span detail;
    spice_span range;  /* the whole text of the entry */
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
    /* The outline of the whole file and of each `.lib` section, in file
     * order */
    const spice_symbol* symbols;
    size_t symbol_count;
    /* In file order, then text order */
    const spice_fault* faults;
    size_t fault_count;
} spice_document_view;

typedef struct spice_document spice_document;

typedef struct spice_document_options {
    spice_str path; /* the document */
    /* `.lib` sections of the document to parse for themselves, each from
     * the file on disk */
    const spice_str* sections;
    size_t section_count;
    /* The editor's texts in place of files (see spice/query.h); null:
     * every file is read from disk */
    spice_supply supply;
    void* supply_context;
} spice_document_options;

/* Parses the document and its includes, with SPICE_TITLE_AUTO. A file that
 * cannot be read is a fault of the document. Null only when out of memory. */
spice_document* spice_document_load(const spice_document_options* options);
const spice_document_view* spice_document_view_of(const spice_document* document);
void spice_free_document(spice_document* document);

/* The full name of `command`, a lower-case dot command without its dot
 * (`inc` gives `include`); any other word is given back as is. */
spice_str spice_canonical_command(spice_str command);

#ifdef __cplusplus
}
#endif

#endif
