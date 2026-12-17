// The answers of a session to the requests of the editor: the engine answers
// about the names of a deck (src/language), and the protocol writes them.
#include "lsp/session.h"

#include <algorithm>
#include <tuple>

#include "language/calls.h"
#include "language/definition.h"
#include "language/folds.h"
#include "language/highlights.h"
#include "language/hints.h"
#include "language/hover.h"
#include "language/nets.h"
#include "language/question.h"
#include "language/references.h"
#include "lsp/protocol.h"
#include "lsp/uri.h"

namespace spice::lsp {

namespace {

// The canonical path of the file of the URI `uri`
bool path_of(const Value& uri, std::string& path) {
    const std::string* text = uri.string();
    if (text == nullptr || !path_of_uri(*text, path)) return false;
    path = canonical(path);
    return true;
}

// The canonical path of the document of `params`
bool document_path(const Value& params, std::string& path) {
    return path_of(params["textDocument"]["uri"], path);
}

// The position that `value` writes
bool position_of(const Value& value, Position& position) {
    std::optional<std::uint64_t> line = value["line"].natural();
    std::optional<std::uint64_t> character = value["character"].natural();
    if (!line || !character) return false;
    position = {static_cast<std::uint32_t>(*line), static_cast<std::uint32_t>(*character)};
    return true;
}

// The places of a question about the document in `documents`
std::vector<language::Place> places_of(const std::vector<std::pair<const Deck*, std::uint32_t>>&
                                           documents) {
    std::vector<language::Place> places;
    for (const auto& document : documents) {
        places.push_back(language::Place{document.first->language.get(), document.second, 0});
    }
    return places;
}

} // namespace

Session::Outcome Session::request(const std::string& method, const Value& params,
                                  Patience patience, JsonWriter& json, Wait& wait) {
    bool written = true;
    if (method == "initialize") {
        initialize(params, json);
    } else if (method == "shutdown") {
        json.null();
    } else if (method == "textDocument/foldingRange") {
        folding(params, json);
    } else if (method == "textDocument/documentSymbol") {
        written = document_symbols(params, patience, json, wait);
    } else if (method == "textDocument/definition" || method == "textDocument/declaration") {
        written = definition(params, patience, json, wait);
    } else if (method == "textDocument/references") {
        written = references(params, patience, json, wait);
    } else if (method == "textDocument/documentHighlight") {
        written = highlights(params, patience, json, wait);
    } else if (method == "textDocument/hover") {
        written = hover(params, patience, json, wait);
    } else if (method == "textDocument/inlayHint") {
        written = inlay_hints(params, patience, json, wait);
    } else if (method == "textDocument/prepareCallHierarchy") {
        written = call_item(params, patience, json, wait);
    } else if (method == "callHierarchy/incomingCalls") {
        written = calls(params, false, patience, json, wait);
    } else if (method == "callHierarchy/outgoingCalls") {
        written = calls(params, true, patience, json, wait);
    } else if (method == "textDocument/prepareTypeHierarchy") {
        written = net_item(params, patience, json, wait);
    } else if (method == "typeHierarchy/supertypes") {
        written = net_steps(params, true, patience, json, wait);
    } else if (method == "typeHierarchy/subtypes") {
        written = net_steps(params, false, patience, json, wait);
    } else {
        return Outcome::NoMethod;
    }
    return written ? Outcome::Written : Outcome::Waits;
}

void Session::initialize(const Value& params, JsonWriter& json) {
    const Value& options = params["initializationOptions"];
    inlay_hints_ = options["inlayHints"].boolean().value_or(true);
    pin_names_ = options["pinNames"].boolean().value_or(true);
    set_call_listing(options);
    // the folds that the editor shows: what its extension says, else what the
    // client says it prefers
    std::optional<std::uint64_t> limit = options["foldingRangeLimit"].natural();
    const Value& folds = params["capabilities"]["textDocument"]["foldingRange"];
    if (!limit) limit = folds["rangeLimit"].natural();
    fold_limit_ = SIZE_MAX;
    if (limit && *limit < SIZE_MAX) fold_limit_ = static_cast<std::size_t>(*limit);
    write_capabilities(json, inlay_hints_ || pin_names_);
}

void Session::folding(const Value& params, JsonWriter& json) const {
    std::string path;
    auto text = document_path(params, path) ? buffers_.find(path) : buffers_.end();
    if (text == buffers_.end()) return json.null();
    std::vector<language::Fold> folds = language::within(language::folds_of(*text->second),
                                                         fold_limit_);
    json.begin_array();
    for (const language::Fold& fold : folds) write_fold(json, fold);
    json.end_array();
}

bool Session::document_symbols(const Value& params, Patience patience, JsonWriter& json,
                               Wait& wait) const {
    std::string path;
    if (!document_path(params, path)) {
        json.null();
        return true;
    }
    const Deck* deck = nullptr;
    if (!current_deck(path, patience, deck, wait)) return false;
    if (deck == nullptr) {
        json.null();
    } else {
        write_outline(json, *deck);
    }
    return true;
}

bool Session::definition(const Value& params, Patience patience, JsonWriter& json,
                         Wait& wait) const {
    std::optional<Cursor> cursor;
    if (!cursor_of(params, patience, cursor, wait)) return false;
    if (!cursor) {
        json.null();
        return true;
    }
    language::Question question(places_of(cursor->documents), cursor->at, true);
    language::Definition found =
        language::definition(question.places(), patience == Patience::Waits);
    if (found.waits.waits) {
        const Deck& waits = *cursor->documents[question.deck(found.waits.deck)].first;
        wait = Wait{Wait::For::Evaluation, EvalKey{waits.root, ""}};
        return false;
    }
    if (found.found.empty()) {
        json.null();
        return true;
    }
    // several places: the cards of the bins of a model
    const Deck& deck = *cursor->documents[question.deck(found.deck)].first;
    if (found.found.size() > 1) json.begin_array();
    for (const language::Target& target : found.found) {
        write_location(json, deck, target.file, target.name);
    }
    if (found.found.size() > 1) json.end_array();
    return true;
}

bool Session::references(const Value& params, Patience patience, JsonWriter& json,
                         Wait& wait) const {
    std::optional<Cursor> cursor;
    if (!cursor_of(params, patience, cursor, wait)) return false;
    if (!cursor) {
        json.null();
        return true;
    }
    bool declarations = params["context"]["includeDeclaration"].boolean() == true;
    language::Question question(places_of(cursor->documents), cursor->at, false);
    language::References found =
        language::references(question.places(), patience == Patience::Waits);
    if (found.waits.waits) {
        const Deck& waits = *cursor->documents[question.deck(found.waits.deck)].first;
        wait = Wait{Wait::For::Evaluation, EvalKey{waits.root, ""}};
        return false;
    }
    std::vector<language::Found> places =
        language::distinct_places(found, question.places(), declarations);
    if (places.empty()) {
        json.null();
        return true;
    }
    json.begin_array();
    for (const language::Found& text : places) {
        const Deck& deck = *cursor->documents[question.deck(text.deck)].first;
        write_location(json, deck, text.file, text.span);
    }
    json.end_array();
    return true;
}

bool Session::highlights(const Value& params, Patience patience, JsonWriter& json,
                         Wait& wait) const {
    std::optional<Cursor> cursor;
    if (!cursor_of(params, patience, cursor, wait)) return false;
    if (!cursor) {
        json.null();
        return true;
    }
    language::Question question(places_of({cursor->documents[0]}), cursor->at, true);
    language::Highlights found;
    if (!question.places().empty()) {
        found = language::highlights(question.places()[0], patience == Patience::Waits);
    }
    if (found.waits.waits) {
        wait = Wait{Wait::For::Evaluation, EvalKey{cursor->deck->root, ""}};
        return false;
    }
    if (found.marks.empty()) {
        json.null();
        return true;
    }
    json.begin_array();
    for (const language::Highlight& mark : found.marks) write_highlight(json, *cursor->deck, mark);
    json.end_array();
    return true;
}

bool Session::hover(const Value& params, Patience patience, JsonWriter& json, Wait& wait) const {
    std::optional<Cursor> cursor;
    if (!cursor_of(params, patience, cursor, wait)) return false;
    if (!cursor) {
        json.null();
        return true;
    }
    language::Question question(places_of(cursor->documents));
    language::Hover found =
        language::hover(question.places(), cursor->at, patience == Patience::Waits);
    if (found.waits.waits) {
        const Deck& waits = *cursor->documents[question.deck(found.waits.deck)].first;
        wait = Wait{Wait::For::Evaluation, EvalKey{waits.root, found.waits.top}};
        return false;
    }
    if (found.found) {
        write_hover(json, found.text);
    } else {
        json.null();
    }
    return true;
}

bool Session::call_item(const Value& params, Patience patience, JsonWriter& json,
                        Wait& wait) const {
    std::optional<Cursor> cursor;
    if (!cursor_of(params, patience, cursor, wait)) return false;
    if (!cursor) {
        json.null();
        return true;
    }
    language::Question question(places_of(cursor->documents), cursor->at, false);
    language::CallItemAnswer found =
        language::call_item(question.places(), patience == Patience::Waits);
    if (found.waits.waits) {
        const Deck& waits = *cursor->documents[question.deck(found.waits.deck)].first;
        wait = Wait{Wait::For::Evaluation, EvalKey{waits.root, ""}};
        return false;
    }
    if (!found.found) {
        json.null();
        return true;
    }
    json.begin_array();
    write_call_item(json, *cursor->documents[question.deck(found.deck)].first, found.item);
    json.end_array();
    return true;
}

bool Session::calls(const Value& params, bool outgoing, Patience patience, JsonWriter& json,
                    Wait& wait) const {
    const Value& entry = params["item"];
    std::string root;
    std::string file;
    Position position;
    if (!path_of(entry["data"]["root"], root) || !path_of(entry["uri"], file) ||
        !position_of(entry["selectionRange"]["start"], position)) {
        json.null();
        return true;
    }
    std::optional<EntryPlace> place;
    if (!entry_place(root, file, position, patience, place, wait)) return false;
    if (!place) {
        json.null();
        return true;
    }
    const Deck& deck = *place->document.first;
    const std::string* stands = entry["data"]["cell"].string();
    language::Stands cell = language::stands_of(stands != nullptr ? *stands : "none");
    language::Listing listing =
        calls_by_line_ ? language::Listing::ByLine : language::Listing::ByCell;
    language::Question question(places_of({place->document}), place->at, true);
    language::Calls found;
    if (!question.places().empty()) {
        found = language::calls(question.places()[0], cell, outgoing, listing,
                                patience == Patience::Waits);
    }
    if (found.waits.waits) {
        wait = Wait{Wait::For::Evaluation, EvalKey{deck.root, ""}};
        return false;
    }
    if (!found.known) {
        json.null();
        return true;
    }
    json.begin_array();
    for (const language::Call& call : found.calls) {
        if (outgoing) {
            // the entry is in the file of its cell, or of its X line
            write_call(json, deck, call, "to", question.places()[0].file);
        } else {
            // the X lines are in the cell that calls
            write_call(json, deck, call, "from", call.item.file);
        }
    }
    json.end_array();
    return true;
}

bool Session::net_item(const Value& params, Patience patience, JsonWriter& json,
                       Wait& wait) const {
    std::optional<Cursor> cursor;
    if (!cursor_of(params, patience, cursor, wait)) return false;
    if (!cursor) {
        json.null();
        return true;
    }
    language::Question question(places_of(cursor->documents), cursor->at, false);
    const std::vector<language::Place>& asked = question.places();
    for (std::size_t k = 0; k < asked.size(); ++k) {
        if (language::waits_for_deck(asked[k], patience == Patience::Waits)) {
            const Deck& waits = *cursor->documents[question.deck(k)].first;
            wait = Wait{Wait::For::Evaluation, EvalKey{waits.root, ""}};
            return false;
        }
    }
    // of the first deck that names a net there
    for (std::size_t k = 0; k < asked.size(); ++k) {
        language::Reader& reader = asked[k].deck->reader();
        language::NetAt net;
        if (!language::net_named(reader, asked[k].file, asked[k].offset, net)) continue;
        const Deck& deck = *cursor->documents[question.deck(k)].first;
        json.begin_array();
        write_net_item(json, deck, net.name, language::where_text(reader, net.net),
                       asked[k].file, net.word, true);
        json.end_array();
        return true;
    }
    json.null();
    return true;
}

bool Session::net_steps(const Value& params, bool up, Patience patience, JsonWriter& json,
                        Wait& wait) const {
    const Value& entry = params["item"];
    std::string root;
    std::string file;
    Position position;
    if (!path_of(entry["data"]["root"], root) || !path_of(entry["uri"], file) ||
        !position_of(entry["selectionRange"]["start"], position)) {
        json.null();
        return true;
    }
    // (the entry that counts the steps left out)
    if (entry["data"]["net"].boolean() == false) {
        json.begin_array();
        json.end_array();
        return true;
    }
    std::optional<EntryPlace> place;
    if (!entry_place(root, file, position, patience, place, wait)) return false;
    if (!place) {
        json.null();
        return true;
    }
    const Deck& deck = *place->document.first;
    language::Question question(places_of({place->document}), place->at, true);
    if (question.places().empty()) {
        json.null();
        return true;
    }
    const language::Place& asked = question.places()[0];
    if (language::waits_for_deck(asked, patience == Patience::Waits)) {
        wait = Wait{Wait::For::Evaluation, EvalKey{deck.root, ""}};
        return false;
    }
    language::Reader& reader = asked.deck->reader();
    language::NetAt net;
    if (!language::net_named(reader, asked.file, asked.offset, net)) {
        json.null();
        return true;
    }
    std::size_t more = 0;
    std::vector<language::Hop> hops =
        up ? language::up(reader, net.net, more) : language::down(reader, net.net, more);
    json.begin_array();
    for (const language::Hop& hop : hops) {
        std::string detail = up ? hop.instance + " in " + hop.cell
                                : hop.instance + ": port of " + hop.cell;
        write_net_item(json, deck, hop.name, detail, hop.at.file, hop.at.span, true);
    }
    if (more > 0) {
        std::string name = "… " + std::to_string(more) + " more";
        write_net_item(json, deck, name, "", asked.file, net.word, false);
    }
    json.end_array();
    return true;
}

bool Session::inlay_hints(const Value& params, Patience patience, JsonWriter& json,
                          Wait& wait) const {
    std::string path;
    if (!document_path(params, path)) {
        json.null();
        return true;
    }
    const Deck* deck = nullptr;
    if (!current_deck(path, patience, deck, wait)) return false;
    Position from;
    Position to;
    if (deck == nullptr || !position_of(params["range"]["start"], from) ||
        !position_of(params["range"]["end"], to)) {
        json.null();
        return true;
    }
    if (!readers_parsed(path, patience, wait)) return false;
    std::vector<DocumentIn> holders = documents(*deck, path);
    if (holders.empty()) {
        json.begin_array();
        json.end_array();
        return true;
    }
    language::Question question(places_of(holders));
    language::Hints found =
        language::hints(question.places(), deck->text_place(path, from),
                        deck->text_place(path, to), inlay_hints_, pin_names_,
                        patience == Patience::Waits);
    if (found.waits.waits) {
        const Deck& waits = *holders[question.deck(found.waits.deck)].first;
        wait = Wait{Wait::For::Evaluation, EvalKey{waits.root, found.waits.top}};
        return false;
    }
    json.begin_array();
    for (const language::Hint& hint : found.hints) write_inlay_hint(json, *deck, hint);
    json.end_array();
    return true;
}

bool Session::current_deck(const std::string& path, Patience patience, const Deck*& deck,
                           Wait& wait) const {
    auto found = decks_.find(path);
    deck = found != decks_.end() ? &found->second : nullptr;
    bool current = deck != nullptr && !is_behind(*deck);
    auto parsing = parsing_.find(path);
    bool parses = parsing != parsing_.end() && parsing->second.running;
    if (!current && parses && patience == Patience::Waits) {
        wait = Wait{Wait::For::Deck, EvalKey{path, ""}};
        return false;
    }
    return true;
}

bool Session::readers_parsed(const std::string& path, Patience patience, Wait& wait) const {
    if (patience == Patience::Over) return true;
    const std::string* first = nullptr;
    for (const auto& parsing : parsing_) {
        auto deck = decks_.find(parsing.first);
        bool may_read = deck == decks_.end() || !deck->second.files_of(path).empty();
        if (!parsing.second.running || !may_read) continue;
        if (first == nullptr || path_before(parsing.first, *first)) first = &parsing.first;
    }
    if (first == nullptr) return true;
    wait = Wait{Wait::For::Deck, EvalKey{*first, ""}};
    return false;
}

bool Session::cursor_of(const Value& params, Patience patience, std::optional<Cursor>& cursor,
                        Wait& wait) const {
    std::string path;
    if (!document_path(params, path)) return true;
    const Deck* deck = nullptr;
    if (!current_deck(path, patience, deck, wait)) return false;
    Position position;
    if (deck == nullptr || !position_of(params["position"], position)) return true;
    if (!readers_parsed(path, patience, wait)) return false;
    std::vector<DocumentIn> holders = documents(*deck, path);
    if (holders.empty()) return true;
    cursor = Cursor{deck, std::move(holders), deck->text_place(path, position)};
    return true;
}

bool Session::entry_place(const std::string& root, const std::string& file, Position position,
                          Patience patience, std::optional<EntryPlace>& place,
                          Wait& wait) const {
    const Deck* deck = nullptr;
    if (!current_deck(root, patience, deck, wait)) return false;
    if (deck == nullptr) return true;
    std::vector<std::uint32_t> files = deck->files_of(file);
    if (!files.empty()) place = EntryPlace{{deck, files[0]}, deck->text_place(file, position)};
    return true;
}

std::vector<Session::DocumentIn> Session::documents(const Deck& deck,
                                                    const std::string& path) const {
    std::vector<DocumentIn> found;
    for (const auto& other : decks_) {
        std::vector<std::uint32_t> files = other.second.files_of(path);
        if (!files.empty()) found.emplace_back(&other.second, files[0]);
    }
    // its own deck first, then by the document of each
    std::sort(found.begin(), found.end(), [&](const DocumentIn& a, const DocumentIn& b) {
        bool a_other = a.first->root != deck.root;
        bool b_other = b.first->root != deck.root;
        if (a_other != b_other) return !a_other;
        return path_before(a.first->root, b.first->root);
    });
    if (found.empty() || found[0].first->root != deck.root) found.clear();
    return found;
}

} // namespace spice::lsp
