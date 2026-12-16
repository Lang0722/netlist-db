/* What an editor needs of a parse: a C header over `src/editor/`.
 *
 * `spice_document_load` parses a document and the files it includes, and
 * keeps what a language server asks a parse for: the texts, what each
 * word of them was read as (the sites), the definitions with their
 * levels, the outline of the document and its diagnostics. The parse
 * tree is not kept.
 *
 * The tables are read in place: `spice_document_view_of` gives pointers
 * into the document, which stay good until `spice_free_document`. A
 * loaded document is never changed, so several threads can read it.
 *
 * A place in a text is a byte offset. The tables of a file (sites,
 * statements, values) keep offsets of 32 bits, since a deck has one site
 * for nearly every word: a word past 4 GiB of its text is not in them.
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

/* "None" for a number of a level, a file or a definition */
#define SPICE_NONE UINT32_MAX

/* A text of a file: `len` bytes from byte `start` */
typedef struct spice_span {
    size_t start;
    size_t len;
} spice_span;

/* ------------------------------------------------------------ the names */

/* A level: the top level of a file that is read for itself, the body of
 * a `.subckt`, or the statements after an `.alter` line. A name is looked
 * for in its level, then in `parent`, and so on. */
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

/* One definition. The definitions are in the order of the text, each
 * file where its first include line stands. */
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

/* A text of file `file`: a name of a `.global` statement */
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
    /* An argument in the header of a `.param` function, or the body of
     * the function */
    SPICE_SITE_FUNCTION,
    /* The value of an R, C or L line with no model after it: a word that
     * is the whole of it can be the name of a model */
    SPICE_SITE_MODEL_OR_VALUE
} spice_site_kind;

/* A word of a file and what the parser read it as. 20 bytes: a deck has
 * one for nearly every word. */
typedef struct spice_site {
    uint32_t start;
    uint32_t len;
    uint32_t level; /* the level that holds the line */
    /* A subckt name, a pin and a key: the statement of the word, in
     * `statements` of its file. A function: its number, in `functions` of
     * the document. */
    uint32_t of;
    /* The kind (spice_site_kind) in the low byte; above it, for a pin,
     * its number on the line, from 0 */
    uint32_t kind_and_pin;
} spice_site;

/* What the pins and the keys of one element line share: the name of the
 * element, and the subckt that an `X` line calls (a length of 0: none) */
typedef struct spice_statement {
    uint32_t element_start;
    uint32_t element_len;
    uint32_t callee_start;
    uint32_t callee_len;
} spice_statement;

/* A part of a file that is the text of one level: the body of a subckt,
 * or from an `.alter` line to the end of the file */
typedef struct spice_extent {
    size_t start;
    size_t end;
    uint32_t level;
} spice_extent;

/* An include line and the file that it reads */
typedef struct spice_include_line {
    uint32_t line;   /* from 1 */
    uint32_t target; /* SPICE_NONE: the file could not be read */
} spice_include_line;

typedef enum spice_value_owner {
    SPICE_VALUE_PARAM,       /* `owner` is the name of the `.param` */
    SPICE_VALUE_ELEMENT,     /* the value of the R, C or L line named `owner` */
    SPICE_VALUE_ELEMENT_KEY  /* the parameter `key` of the element `owner` */
} spice_value_owner;

/* A value that is written as an expression, where an editor can show
 * what it evaluates to */
typedef struct spice_value_site {
    uint32_t end;   /* the byte after the value (after its closing quote) */
    uint32_t owner_kind; /* spice_value_owner */
    uint32_t owner_start;
    uint32_t owner_len;
    uint32_t key_start;
    uint32_t key_len;
} spice_value_site;

/* One text of the document: a whole file, or a `.lib` section of one. A
 * file that an include line asks for and that cannot be read is listed
 * too, after the others, with no text. */
typedef struct spice_document_file {
    spice_str path;    /* as the deck reads it */
    spice_str section; /* a null `text`: a whole file */
    spice_str text;    /* in UTF-8, its `\` lines joined */
    /* The level that the file was read into: that of its first include
     * line. SPICE_NONE for a file that no level reads. */
    uint32_t level;
    uint32_t base_line; /* the number of lines of the file before `text` */
    /* The title line of the file (line 1 of a deck, which HSPICE does not
     * read), when it has one */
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
    /* The entries of a level that the outline leaves out (it keeps a
     * limited number of entries that are no subckt), counted */
    SPICE_SYMBOL_MORE
} spice_symbol_kind;

/* An entry of the outline of the document. The entries of a level are
 * its subckts, each followed by the entries inside it (one `depth` more),
 * then its other entries; both in the order of the text. */
typedef struct spice_symbol {
    uint32_t file;
    uint32_t depth; /* 0: of the file itself */
    uint32_t kind;  /* spice_symbol_kind */
    /* A subckt: its definition. SPICE_SYMBOL_MORE: the number of entries
     * left out. */
    uint32_t of;
    spice_span name;   /* SPICE_SYMBOL_MORE: the name of the last one left out */
    /* An `X` line: the subckt that it calls; a device: its model (a
     * length of 0: none) */
    spice_span detail;
    spice_span range;  /* the whole text of the entry */
} spice_symbol;

/* ------------------------------------------------------ the diagnostics */

/* What the parser could not read, with the text that it is about: the
 * bytes `start` to `end` of file `file` */
typedef struct spice_fault {
    uint32_t file;
    bool warning; /* else an error */
    size_t start;
    size_t end;
    spice_str message;
} spice_fault;

/* --------------------------------------------------------- the document */

typedef struct spice_document_view {
    /* The files in the order of the deck: the document, the files that it
     * includes, then each of its sections with the files that it
     * includes; last, the files that cannot be read */
    const spice_document_file* files;
    size_t file_count;
    const spice_level* levels;
    size_t level_count;
    const spice_def* defs;
    size_t def_count;
    const spice_place* globals;
    size_t global_count;
    /* The arguments of the `.param` function number `f`, in the file of
     * the function: `arguments[functions[f]]` up to
     * `arguments[functions[f + 1]]` (`functions` has `function_count + 1`
     * numbers) */
    const spice_span* arguments;
    const uint32_t* functions;
    size_t function_count;
    /* The outline of the document: of its whole file and of each of its
     * `.lib` sections, in the order of the files */
    const spice_symbol* symbols;
    size_t symbol_count;
    /* In the order of the files, those of a file in the order of its
     * text */
    const spice_fault* faults;
    size_t fault_count;
} spice_document_view;

/* A parsed document */
typedef struct spice_document spice_document;

typedef struct spice_document_options {
    spice_str path; /* the document */
    /* The `.lib` sections of the document to parse for themselves, each
     * from the file on the disk: an editor shows what each section of a
     * library file holds */
    const spice_str* sections;
    size_t section_count;
    /* The texts of the editor, in place of files (see spice/query.h);
     * null: every file is read from the disk */
    spice_supply supply;
    void* supply_context;
} spice_document_options;

/* Parses the document of `options` and the files that it includes. Line 1
 * of the document is its title line unless it starts a library file
 * (SPICE_TITLE_AUTO). A file that cannot be read is a fault of the
 * document. Null only when the engine has no memory left. */
spice_document* spice_document_load(const spice_document_options* options);
const spice_document_view* spice_document_view_of(const spice_document* document);
void spice_free_document(spice_document* document);

/* The command that `command`, a dot command in lower case without its
 * dot, stands for: `inc` is `include`, `sub` is `subckt`. A word that is
 * no short form is given back as it is (the same text). */
spice_str spice_canonical_command(spice_str command);

#ifdef __cplusplus
}
#endif

#endif
