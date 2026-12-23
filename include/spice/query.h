/* The query engine for other languages: a C header over `src/query/`.
 * A loaded deck is never changed by a query, so threads can share it.
 *
 * A query returns true with its answer (a JSON object, fields in
 * `src/query/answers.h`) or false with `{"error": {"kind", "message",
 * "suggestions"}}`; the caller frees either with `spice_free_text`. Error
 * kinds: `not_found` (with `what` and `name`), `bad_argument`,
 * `source_changed`, `source_unreadable`, `over_limit`, `internal` (a bug).
 */
#ifndef SPICE_QUERY_H
#define SPICE_QUERY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* `size` bytes of UTF-8 at `text`, not NUL-terminated. A null `text` leaves
 * the argument out. */
typedef struct spice_str {
    const char* text;
    size_t size;
} spice_str;

/* ------------------------------------------------------------- the load */

/* A loaded deck */
typedef struct spice_deck spice_deck;

/* `LibOverride` of spice/parser.h */
typedef struct spice_lib_override {
    spice_str file;
    spice_str from;
    spice_str to;
} spice_lib_override;

/* How line 1 of the top file is read (`TitleLine` in spice/parser.h) */
typedef enum spice_title_line {
    SPICE_TITLE_AUTO, /* the title, unless it starts a library file */
    SPICE_TITLE_YES,  /* the title: it is not parsed */
    SPICE_TITLE_NO    /* parsed like the other lines */
} spice_title_line;

/* Where a `spice_supply` function puts the text of a file */
typedef struct spice_supplied spice_supplied;

/* The bytes of the file, copied and decoded as a file's bytes are */
void spice_supplied_bytes(spice_supplied* supplied, spice_str bytes);
/* The file cannot be read, and why */
void spice_supplied_error(spice_supplied* supplied, spice_str message);

/* Calls `spice_supplied_bytes` or `spice_supplied_error` for `path` and
 * returns true, or returns false to let the engine read the file. Called
 * from several load threads at once (`SupplyText` of spice/parser.h). */
typedef bool (*spice_supply)(void* context, spice_str path, spice_supplied* supplied);

/* What a load reads (`LoadOptions` in src/query/session.h) */
typedef struct spice_load_options {
    spice_str path; /* the top file of the deck */
    /* The definition to use as the root of the instance paths, for a deck
     * of definitions alone; optional */
    spice_str top;
    const spice_lib_override* lib_overrides;
    size_t lib_override_count;
    spice_title_line title_line;
    /* Texts in place of files (an editor's open documents); null: every
     * file is read from disk */
    spice_supply supply;
    void* supply_context;
} spice_load_options;

/* Null when the top file cannot be read or `options->top` names no
 * definition, with `*error` the JSON error (`io` or `no_top_level`). Errors
 * of statements are diagnostics of the deck. */
spice_deck* spice_load(const spice_load_options* options, char** error);
void spice_free_deck(spice_deck* deck);

/* Frees a text that a function of this header gave */
void spice_free_text(char* text);

/* ---------------------------------------------------------- the queries */

/* Which part of a list to answer: at most `limit` items, after the
 * `next_cursor` of the page before (left out: the first page) */
typedef struct spice_page {
    size_t limit;
    spice_str cursor;
} spice_page;

/* An overview of the deck; never an error */
bool spice_summary(const spice_deck* deck, char** answer);
/* The diagnostics of the level `level` (`error`, `warning`, `info`; left
 * out: every level) */
bool spice_diagnostics(const spice_deck* deck, spice_str level, spice_page page, char** answer);
/* What the analysis lines run, and what the output lines and the measures
 * read, with their numbers computed; the page is one of each list */
bool spice_analyses(const spice_deck* deck, spice_page page, char** answer);
/* The definitions whose names hold `filter` (left out: all), sorted by
 * `sort` (`name`, `copies`, `devices`) */
bool spice_list_subckts(const spice_deck* deck, spice_str filter, spice_str sort,
                        spice_page page, char** answer);
bool spice_subckt_info(const spice_deck* deck, spice_str name, spice_page page, char** answer);
bool spice_subckt_text(const spice_deck* deck, spice_str name, spice_page page, char** answer);
bool spice_instances_of(const spice_deck* deck, spice_str name, spice_page page, char** answer);
/* The devices of the flat circuit in the instance `path` and below it (left
 * out: all), of the kind `kind` (`mosfet`, `resistor`, ...; left out: all) */
bool spice_devices(const spice_deck* deck, spice_str path, spice_str kind, spice_page page,
                   char** answer);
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
