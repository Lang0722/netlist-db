/* The query engine for other languages: a C header over `src/query/`.
 *
 * A deck is loaded once (`spice_load`) and then asked: each query of the
 * engine is one function here. A loaded deck is not changed by a query,
 * so several threads can ask one deck at once.
 *
 * The answers are JSON text, in the form of `src/query/json.h`: one
 * object with the fields of the answer (`src/query/answers.h` describes
 * them), or `{"error": {"kind", "message", "suggestions"}}`. A query
 * returns true with its answer, false with its error; both are text that
 * the caller frees with `spice_free_text`. The kinds of error:
 * `not_found` (with `what` and `name` beside the suggestions),
 * `bad_argument`, `source_changed`, `source_unreadable`, `over_limit`,
 * and `internal` for a bug of the engine.
 *
 * Text goes in as `spice_str`: a pointer and a size, with no NUL at its
 * end, in UTF-8. An argument that can be left out is left out with a
 * null pointer.
 */
#ifndef SPICE_QUERY_H
#define SPICE_QUERY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A text of the caller: `size` bytes at `text`. A null `text` is an
 * argument that is left out. */
typedef struct spice_str {
    const char* text;
    size_t size;
} spice_str;

/* ------------------------------------------------------------- the load */

/* A loaded deck */
typedef struct spice_deck spice_deck;

/* One `.lib` section override: a `.lib '<path>' <section>` call whose file
 * name is that of `file`, and whose section is `from`, loads the section
 * `to` instead (`LibOverride` in spice/parser.h). */
typedef struct spice_lib_override {
    spice_str file;
    spice_str from;
    spice_str to;
} spice_lib_override;

/* How line 1 of the top file is read (`TitleLine` in spice/parser.h) */
typedef enum spice_title_line {
    SPICE_TITLE_NOT_DOT, /* the title, unless it is a dot command */
    SPICE_TITLE_AUTO,    /* the title, unless it starts a library file */
    SPICE_TITLE_YES,     /* the title: it is not parsed */
    SPICE_TITLE_NO       /* parsed like the other lines */
} spice_title_line;

/* Where a `spice_supply` function puts the text of a file */
typedef struct spice_supplied spice_supplied;

/* Gives `supplied` the text of the file, as the parser reads a file: the
 * text that `decode_text` of spice/text.h gives, in UTF-8, with the first
 * line that had bytes that are not UTF-8 (0: none) and the lines that a
 * lone CR ended. The engine copies them. */
void spice_supplied_text(spice_supplied* supplied, spice_str text, uint32_t first_non_utf8,
                         const uint32_t* lone_cr, size_t lone_cr_count);
/* Tells `supplied` that the file cannot be read, and why. */
void spice_supplied_error(spice_supplied* supplied, spice_str message);

/* Gives the text of the file `path` in place of the file on the disk:
 * calls `spice_supplied_text` or `spice_supplied_error` and returns true,
 * or returns false for a file that the engine reads itself. The engine
 * asks for each file that it reads as a whole, on the threads of the
 * load, several at once. */
typedef bool (*spice_supply)(void* context, spice_str path, spice_supplied* supplied);

/* What a load reads (`LoadOptions` in src/query/load.h) */
typedef struct spice_load_options {
    spice_str path; /* the top file of the deck */
    /* The definition to use as the root of the instance paths, for a deck
     * of definitions alone; can be left out */
    spice_str top;
    const spice_lib_override* lib_overrides;
    size_t lib_override_count;
    spice_title_line title_line;
    /* The texts that the caller gives in place of files (an editor gives
     * its open documents), with the `context` of each call; null: every
     * file is read from the disk */
    spice_supply supply;
    void* supply_context;
} spice_load_options;

/* Loads the deck of `options`. Null when the top file cannot be read or
 * `options->top` names no definition: `*error` is then the JSON of the
 * error, of the kind `io` or `no_top_level`. The errors of statements are
 * diagnostics of the deck. */
spice_deck* spice_load(const spice_load_options* options, char** error);
void spice_free_deck(spice_deck* deck);

/* Frees a text that a function of this header gave. */
void spice_free_text(char* text);

/* ---------------------------------------------------------- the queries */

/* Which part of a list to answer: at most `limit` items, after the
 * `next_cursor` of the page before (left out: the first page) */
typedef struct spice_page {
    size_t limit;
    spice_str cursor;
} spice_page;

/* An overview of the deck. It has no error. */
bool spice_summary(const spice_deck* deck, char** answer);
/* The diagnostics of the level `level` (`error`, `warning`, `info`; left
 * out: every level) */
bool spice_diagnostics(const spice_deck* deck, spice_str level, spice_page page, char** answer);
/* The definitions whose names hold `filter` (left out: all), sorted by
 * `sort` (`name`, `copies`, `devices`) */
bool spice_list_subckts(const spice_deck* deck, spice_str filter, spice_str sort,
                        spice_page page, char** answer);
bool spice_subckt_info(const spice_deck* deck, spice_str name, spice_page page, char** answer);
bool spice_subckt_text(const spice_deck* deck, spice_str name, spice_page page, char** answer);
bool spice_instances_of(const spice_deck* deck, spice_str name, spice_page page, char** answer);
bool spice_element_info(const spice_deck* deck, spice_str path, char** answer);
bool spice_resolve_param(const spice_deck* deck, spice_str scope_path, spice_str name,
                         char** answer);
bool spice_resolve_element(const spice_deck* deck, spice_str path, char** answer);
/* The parameters `names` of the model card of the element `path` (no
 * name: every parameter of the card) */
bool spice_resolve_model(const spice_deck* deck, spice_str path, const spice_str* names,
                         size_t name_count, spice_page page, char** answer);
/* `view`: `logical` or `physical` */
bool spice_net_info(const spice_deck* deck, spice_str scope_path, spice_str net, spice_str view,
                    spice_page page, char** answer);
/* `direction`: `down`, `up` or `both`; `depth`: the most steps from the
 * start net */
bool spice_trace_net(const spice_deck* deck, spice_str scope_path, spice_str net,
                     spice_str direction, uint32_t depth, spice_page page, char** answer);

#ifdef __cplusplus
}
#endif

#endif
