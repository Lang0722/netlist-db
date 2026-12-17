/* The answers of a language server about the names of the documents that an
 * editor has open (spice/editor.h): where a name is defined, its uses, the
 * calls between the cells, the nets through them, and the instance paths
 * of a place. The rules are those of the engine, read in the contexts of a
 * place: the instance paths that reach its level, else where it is written.
 *
 * A question names a place in the deck of each open document that holds it,
 * tried in the order given: a file opened for itself finds the names of a
 * deck that reads it. A place is a file of a deck and a byte of its
 * text (spice_document_offset). The answers are JSON texts, freed with
 * spice_free_text (spice/query.h); a text in them is a span of bytes of a
 * file: `{"deck": k, "file": f, "start": s, "end": e}`, where `deck` is the
 * index of the place whose deck it is in.
 *
 * An answer that needs the hierarchy facts of a deck that are not computed
 * yet is `{"waits": k}` when `wait` is set (k: the place whose deck waits):
 * the caller computes them (spice_document_evaluate, on a thread of its own)
 * and asks again. Without `wait`, such an answer reads the places as they
 * are written. A null answer: out of memory.
 *
 * The answers of one deck are given one at a time; a deck can be evaluated
 * meanwhile. */
#ifndef SPICE_LANGUAGE_H
#define SPICE_LANGUAGE_H

#include <stdbool.h>
#include <stddef.h>

#include "spice/editor.h"
#include "spice/query.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct spice_language_place {
    const spice_document* document;
    size_t file;
    size_t offset;
} spice_language_place;

/* Where the name at the place is defined:
 * `{"deck", "asked": {"kind", "word", "element", "callee", "pin"} or null,
 *   "found": [{"kind", "deck", "file", "start", "end"}]}`. The kinds of
 * `asked`: include, element, node, pin, callee, callee_param, model,
 * model_or_value, value, argument, definition, subckt, any; of `found`:
 * subckt, model, param, function, port, argument, file. */
char* spice_language_definition(const spice_language_place* places, size_t count, bool wait);

/* The places that name what the name at the place names, in each deck:
 * `{"declarations": [text], "uses": [text]}` */
char* spice_language_references(const spice_language_place* places, size_t count, bool wait);

/* The places of the document of `place` (its deck alone) that name what the
 * name at the place names: `{"marks": [{"file", "start", "end",
 * "defined"}]}`, `defined` where the name is defined */
char* spice_language_highlights(const spice_language_place* place, bool wait);

/* The entry of the call tree for the place: `{"item": item or null}`, an
 * item being `{"deck", "stands", "name", "detail", "file", "range": {"start",
 * "end"}, "selection": {"start", "end"}}`; `stands`: top, subckt, line or
 * none. */
char* spice_language_call_item(const spice_language_place* places, size_t count, bool wait);

/* The calls of the entry whose selection starts at `place` and that stands
 * for `stands`: `{"calls": [{"item": item, "lines": [{"start", "end"}]}]}`,
 * or `{"calls": null}` when the text no longer has the entry. `outgoing`:
 * what the entry instantiates, else what instantiates it; `by_line`: one
 * entry for each X line, else for each cell. The lines are in the file of
 * the entry that holds them. */
char* spice_language_calls(const spice_language_place* place, spice_str stands, bool outgoing,
                           bool by_line, bool wait);

/* The net that the word at the place names: `{"net": {"deck", "name",
 * "detail", "file", "start", "end"} or null}` */
char* spice_language_net_item(const spice_language_place* places, size_t count, bool wait);

/* Where the net named at `place` goes on, up (to the X lines of its subckt)
 * or down (into the subckts of the X lines of its cell): `{"steps": [{"name",
 * "detail", "file", "start", "end"}], "more": n, "word": {"file", "start",
 * "end"}}` (`word`: the word that names the net), or `{"steps": null}` when no
 * net is named there */
char* spice_language_net_steps(const spice_language_place* place, bool up, bool wait);

/* The instance paths in which the place is read: `{"level", "how", "more",
 * "paths", "subckt"}`, or `{"level": null}` outside the levels of the deck.
 * `how`: top (the paths are the top level, ""), instances, or written (no
 * instance path reaches the subckt `subckt`). */
char* spice_language_scopes(const spice_language_place* place, bool wait);

/* The port names of the nodes of the X lines of the document of `place`,
 * from `from` to `to`: `{"names": [{"file", "offset", "label"}]}` */
char* spice_language_pin_names(const spice_language_place* place, spice_text_place from,
                               spice_text_place to, bool wait);

/* Computes the hierarchy facts of the deck of `document`. */
void spice_document_evaluate(const spice_document* document);

/* The query session on the deck of `document` (spice/query.h), owned by
 * the document; null when the document cannot be read. */
const spice_deck* spice_document_session(const spice_document* document);

/* A query session on the parse of `document` with the subckt `top` as its
 * root (as spice_load reads `top`), with its hierarchy facts computed; freed
 * with spice_free_deck. Null with `*error` (freed with spice_free_text) when
 * there is none. */
spice_deck* spice_document_rooted(const spice_document* document, spice_str top,
                                  char** error);

#ifdef __cplusplus
}
#endif

#endif /* SPICE_LANGUAGE_H */
