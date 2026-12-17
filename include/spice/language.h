/* The answers of a language server about the names of the documents that an
 * editor has open (spice/editor.h): where a name is defined, its uses, the
 * calls between the cells, the nets through them, and what a hover and the
 * hints of a document show, with the values of the query session. The rules
 * are those of the engine, read in the contexts of a place: the instance
 * paths that reach its level, else where it is written.
 *
 * A question is about a place as written (a line and a byte of it, as
 * spice_document_offset reads it) of a document: `places` name the document
 * in the deck of each open document that holds it (a file of the document,
 * any offset), the document's own deck first. The place is read in the
 * `.lib` section that holds its line, else in the whole file; a deck that
 * does not hold it is left out, and when its own deck does not, nothing is
 * there. A file opened for itself finds the names of a deck that reads it.
 * The answers are JSON texts, freed with spice_free_text (spice/query.h); a
 * text in them is a span of bytes of a file: `{"deck": k, "file": f,
 * "start": s, "end": e}`, where `deck` is the index of the place whose deck
 * it is in.
 *
 * An answer that needs the hierarchy facts of a deck that are not computed
 * yet is `{"waits": k}` when `wait` is set (k: the place whose deck waits):
 * the caller computes them (spice_document_evaluate, on a thread of its own)
 * and asks again. Without `wait`, such an answer reads the places as they
 * are written, and gives no values where they need the facts. A null
 * answer: out of memory.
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

/* Where the name at `at` is defined, in the first deck that defines it:
 * `{"found": [{"kind", "deck", "file", "start", "end"}]}`, the kinds:
 * subckt, model, param, function, port, argument, file. Several: the cards
 * of the bins of a model, or what several instance paths find. */
char* spice_language_definition(const spice_language_place* places, size_t count,
                                spice_text_place at, bool wait);

/* The places that name what the name at `at` names, in each deck, the
 * decks that read the document from another one first: `{"places":
 * [text]}`, its declarations first when `declarations`, each place once
 * (two decks that hold one file give it once). */
char* spice_language_references(const spice_language_place* places, size_t count,
                                spice_text_place at, bool declarations, bool wait);

/* The places of the document (in its own deck alone) that name what the
 * name at `at` names: `{"marks": [{"file", "start", "end", "defined"}]}`,
 * `defined` where the name is defined */
char* spice_language_highlights(const spice_language_place* place, spice_text_place at,
                                bool wait);

/* The entry of the call tree for `at`, of the first deck that reads the
 * document from another one, else of its own: `{"item": item or null}`, an
 * item being `{"deck", "stands", "name", "detail", "file", "range": {"start",
 * "end"}, "selection": {"start", "end"}}`; `stands`: top, subckt, line or
 * none. */
char* spice_language_call_item(const spice_language_place* places, size_t count,
                               spice_text_place at, bool wait);

/* The calls of the entry whose selection starts at `at` and that stands for
 * `stands`, in the deck of `place`: `{"file", "calls": [{"item": item,
 * "lines": [{"start", "end"}]}]}`, or `{"calls": null}` when the text no
 * longer has the entry. `outgoing`: what the entry instantiates, else what
 * instantiates it; `by_line`: one entry for each X line, else for each cell.
 * The lines are in the file of the entry that holds them: `file`, the file
 * of the entry, for the calls it makes. */
char* spice_language_calls(const spice_language_place* place, spice_text_place at,
                           spice_str stands, bool outgoing, bool by_line, bool wait);

/* The net that the word at `at` names, in the first deck that names one
 * there (those that read the document from another one first): `{"net":
 * {"deck", "name", "detail", "file", "start", "end"} or null}` */
char* spice_language_net_item(const spice_language_place* places, size_t count,
                              spice_text_place at, bool wait);

/* Where the net named at `at` (in the deck of `place`) goes on, up (to the
 * X lines of its subckt) or down (into the subckts of the X lines of its
 * cell): `{"steps": [{"name", "detail", "file", "start", "end"}], "more": n,
 * "word": {"file", "start", "end"}}` (`word`: the word that names the net),
 * or `{"steps": null}` when no net is named there */
char* spice_language_net_steps(const spice_language_place* place, spice_text_place at, bool up,
                               bool wait);

/* What an editor shows over the name at `at`, as Markdown: `{"hover": text
 * or null}`. The statement that defines the name; for a parameter or an
 * element, its values on the instance paths of the place in the first deck
 * that instantiates its subckt, else with that subckt as the top cell: an
 * answer that needs that session waits for it as `{"waits": k, "top":
 * subckt}` (spice_document_evaluate_as_top). */
char* spice_language_hover(const spice_language_place* places, size_t count,
                           spice_text_place at, bool wait);

/* What an editor shows between the words of the document, from `from` to
 * `to`: `{"hints": [{"kind", "file", "offset", "label"}]}`, the kinds: `pin`,
 * the port of the node at `offset`, when `pins`; `value`, what the value
 * that ends at `offset` evaluates to, where it is one value, when
 * `values`. */
char* spice_language_hints(const spice_language_place* places, size_t count,
                           spice_text_place from, spice_text_place to, bool values, bool pins,
                           bool wait);

/* Computes the hierarchy facts of the deck of `document`. */
void spice_document_evaluate(const spice_document* document);

/* Computes the query session on the parse of `document` with the subckt
 * `top` as its root (as spice_load reads `top`), with its hierarchy facts,
 * for the hover; the document keeps the last few. */
void spice_document_evaluate_as_top(const spice_document* document, spice_str top);

#ifdef __cplusplus
}
#endif

#endif /* SPICE_LANGUAGE_H */
