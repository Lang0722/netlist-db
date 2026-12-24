// The answers of a session to the requests of the editor: the engine answers
// about the names of a deck (src/language), and the protocol writes them.
#include "lsp/session.h"

#include <algorithm>
#include <set>
#include <string_view>
#include <tuple>

#include "language/calls.h"
#include "language/definition.h"
#include "language/folds.h"
#include "language/highlights.h"
#include "language/hints.h"
#include "language/hover.h"
#include "language/nets.h"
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

// A document in each deck that holds it, its own deck first
using Documents = std::vector<std::pair<const Deck*, std::uint32_t>>;

// `documents` as the engine names them, for the answer that starts
std::vector<language::Place> places_of(const Documents& documents) {
    std::vector<language::Place> places;
    for (const auto& document : documents) {
        places.push_back(language::Place{document.first->language.get(), document.second, 0});
        places.back().deck->reader().begin_answer();
    }
    return places;
}

// The place `at` in each deck that holds it, for the answer that starts
std::vector<language::Place> places_of(const Documents& documents, editor::TextPlace at) {
    return language::places_at(places_of(documents), at);
}

// The same, the document's own deck last: a deck that reads the document from
// another one has what the document does not define.
std::vector<language::Place> others_first(const Documents& documents, editor::TextPlace at) {
    std::vector<language::Place> places = places_of(documents, at);
    if (!places.empty()) std::rotate(places.begin(), places.begin() + 1, places.end());
    return places;
}

// The deck of `documents` whose answers `language` gives
const Deck& deck_of(const Documents& documents, const language::LanguageDeck* language) {
    auto same = [&](const auto& document) { return document.first->language.get() == language; };
    return *std::find_if(documents.begin(), documents.end(), same)->first;
}

} // namespace

Session::Wait Session::wait_for_facts(const std::vector<DocumentIn>& documents,
                                      const language::Waits& waits) {
    return Wait{Wait::For::Evaluation, EvalKey{deck_of(documents, waits.deck).root, waits.top}};
}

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
        written = at_cursor(&Session::definition, params, patience, json, wait);
    } else if (method == "textDocument/references") {
        written = at_cursor(&Session::references, params, patience, json, wait);
    } else if (method == "textDocument/documentHighlight") {
        written = at_cursor(&Session::highlights, params, patience, json, wait);
    } else if (method == "textDocument/hover") {
        written = at_cursor(&Session::hover, params, patience, json, wait);
    } else if (method == "textDocument/inlayHint") {
        written = inlay_hints(params, patience, json, wait);
    } else if (method == "textDocument/prepareCallHierarchy") {
        written = at_cursor(&Session::call_item, params, patience, json, wait);
    } else if (method == "callHierarchy/incomingCalls") {
        written = calls(params, false, patience, json, wait);
    } else if (method == "callHierarchy/outgoingCalls") {
        written = calls(params, true, patience, json, wait);
    } else if (method == "textDocument/prepareTypeHierarchy") {
        written = at_cursor(&Session::net_item, params, patience, json, wait);
    } else if (method == "typeHierarchy/supertypes") {
        written = net_steps(params, true, patience, json, wait);
    } else if (method == "typeHierarchy/subtypes") {
        written = net_steps(params, false, patience, json, wait);
    } else {
        return Outcome::NoMethod;
    }
    return written ? Outcome::Written : Outcome::Waits;
}

bool Session::at_cursor(CursorAnswer answer, const Value& params, Patience patience,
                        JsonWriter& json, Wait& wait) const {
    std::optional<Cursor> cursor;
    if (!cursor_of(params, patience, cursor, wait)) return false;
    if (!cursor) {
        json.null();
        return true;
    }
    return (this->*answer)(params, *cursor, patience, json, wait);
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

bool Session::definition(const Value&, const Cursor& cursor, Patience patience,
                         JsonWriter& json, Wait& wait) const {
    language::Definition found = language::definition(places_of(cursor.documents, cursor.at),
                                                      patience == Patience::Waits);
    if (found.waits) {
        wait = wait_for_facts(cursor.documents, *found.waits);
        return false;
    }
    if (found.found.empty()) {
        json.null();
        return true;
    }
    // several places: the cards of the bins of a model
    const Deck& deck = deck_of(cursor.documents, found.deck);
    if (found.found.size() > 1) json.begin_array();
    for (const language::Target& target : found.found) {
        write_location(json, deck, target.file, target.name);
    }
    if (found.found.size() > 1) json.end_array();
    return true;
}

bool Session::references(const Value& params, const Cursor& cursor, Patience patience,
                         JsonWriter& json, Wait& wait) const {
    language::References found = language::references(others_first(cursor.documents, cursor.at),
                                                      patience == Patience::Waits);
    if (found.waits) {
        wait = wait_for_facts(cursor.documents, *found.waits);
        return false;
    }
    if (params["context"]["includeDeclaration"].boolean() != true) found.declarations.clear();
    if (found.declarations.empty() && found.uses.empty()) {
        json.null();
        return true;
    }
    // (two decks that hold one file give its places twice, and the uses of the
    // cards of the bins of a model are one use)
    std::set<std::tuple<std::string_view, std::size_t, std::uint32_t>> written;
    json.begin_array();
    for (const std::vector<language::Found>* texts : {&found.declarations, &found.uses}) {
        for (const language::Found& text : *texts) {
            const Deck& deck = deck_of(cursor.documents, text.deck);
            const std::string& path = deck.files[text.file].path;
            if (!written.emplace(path, text.span.start, text.span.len).second) continue;
            write_location(json, deck, text.file, text.span);
        }
    }
    json.end_array();
    return true;
}

bool Session::highlights(const Value&, const Cursor& cursor, Patience patience,
                         JsonWriter& json, Wait& wait) const {
    std::vector<language::Place> places = places_of({cursor.documents[0]}, cursor.at);
    language::Highlights found;
    if (!places.empty()) found = language::highlights(places[0], patience == Patience::Waits);
    if (found.waits) {
        wait = wait_for_facts(cursor.documents, *found.waits);
        return false;
    }
    if (found.marks.empty()) {
        json.null();
        return true;
    }
    json.begin_array();
    for (const language::Highlight& mark : found.marks) write_highlight(json, *cursor.deck, mark);
    json.end_array();
    return true;
}

bool Session::hover(const Value&, const Cursor& cursor, Patience patience,
                    JsonWriter& json, Wait& wait) const {
    language::Hover found = language::hover(places_of(cursor.documents), cursor.at,
                                            patience == Patience::Waits);
    if (found.waits) {
        wait = wait_for_facts(cursor.documents, *found.waits);
        return false;
    }
    if (found.found) {
        write_hover(json, found.text);
    } else {
        json.null();
    }
    return true;
}

bool Session::call_item(const Value&, const Cursor& cursor, Patience patience,
                        JsonWriter& json, Wait& wait) const {
    language::CallItemAnswer found = language::call_item(others_first(cursor.documents, cursor.at),
                                                         patience == Patience::Waits);
    if (found.waits) {
        wait = wait_for_facts(cursor.documents, *found.waits);
        return false;
    }
    if (!found.found) {
        json.null();
        return true;
    }
    json.begin_array();
    write_call_item(json, deck_of(cursor.documents, found.deck), found.item);
    json.end_array();
    return true;
}

bool Session::calls(const Value& params, bool outgoing, Patience patience, JsonWriter& json,
                    Wait& wait) const {
    const Value& entry = params["item"];
    std::optional<EntryPlace> place;
    if (!entry_place(entry, patience, place, wait)) return false;
    if (!place) {
        json.null();
        return true;
    }
    const Deck& deck = *place->document.first;
    const std::string* stands = entry["data"]["cell"].string();
    language::Stands cell = language::stands_of(stands != nullptr ? *stands : "none");
    language::Listing listing =
        calls_by_line_ ? language::Listing::ByLine : language::Listing::ByCell;
    std::vector<language::Place> places = places_of({place->document}, place->at);
    language::Calls found;
    if (!places.empty()) {
        found = language::calls(places[0], cell, outgoing, listing, patience == Patience::Waits);
    }
    if (found.waits) {
        wait = wait_for_facts({place->document}, *found.waits);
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
            write_call(json, deck, call, "to", places[0].file);
        } else {
            // the X lines are in the cell that calls
            write_call(json, deck, call, "from", call.item.file);
        }
    }
    json.end_array();
    return true;
}

bool Session::net_item(const Value&, const Cursor& cursor, Patience patience,
                       JsonWriter& json, Wait& wait) const {
    std::vector<language::Place> places = others_first(cursor.documents, cursor.at);
    for (const language::Place& place : places) {
        if (auto waits = language::waits_for_deck(place, patience == Patience::Waits)) {
            wait = wait_for_facts(cursor.documents, *waits);
            return false;
        }
    }
    // of the first deck that names a net there
    for (const language::Place& place : places) {
        language::Reader& reader = place.deck->reader();
        language::NetAt net;
        if (!language::net_named(reader, place.file, place.offset, net)) continue;
        json.begin_array();
        write_net_item(json, deck_of(cursor.documents, place.deck), net.name,
                       language::where_text(reader, net.net), place.file, net.word, true);
        json.end_array();
        return true;
    }
    json.null();
    return true;
}

bool Session::net_steps(const Value& params, bool up, Patience patience, JsonWriter& json,
                        Wait& wait) const {
    const Value& entry = params["item"];
    // (the entry that counts the steps left out)
    if (entry["data"]["net"].boolean() == false) {
        json.begin_array();
        json.end_array();
        return true;
    }
    std::optional<EntryPlace> place;
    if (!entry_place(entry, patience, place, wait)) return false;
    if (!place) {
        json.null();
        return true;
    }
    const Deck& deck = *place->document.first;
    std::vector<language::Place> places = places_of({place->document}, place->at);
    if (places.empty()) {
        json.null();
        return true;
    }
    const language::Place& asked = places[0];
    if (auto waits = language::waits_for_deck(asked, patience == Patience::Waits)) {
        wait = wait_for_facts({place->document}, *waits);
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
    const std::vector<language::Place> places = places_of(holders);
    const editor::TextPlace first = deck->text_place(path, from);
    const editor::TextPlace last = deck->text_place(path, to);
    const bool may_wait = patience == Patience::Waits;
    language::Hints pins;
    language::Hints values;
    if (pin_names_) pins = language::pin_hints(places[0], first, last, may_wait);
    if (inlay_hints_) values = language::value_hints(places, first, last, may_wait);
    for (const language::Hints* found : {&pins, &values}) {
        if (!found->waits) continue;
        wait = wait_for_facts(holders, *found->waits);
        return false;
    }
    json.begin_array();
    for (const language::Hints* found : {&pins, &values}) {
        for (const language::Hint& hint : found->hints) write_inlay_hint(json, *deck, hint);
    }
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
    for (const auto& parsing : parsing_) {
        auto deck = decks_.find(parsing.first);
        bool may_read = deck == decks_.end() || !deck->second.files_of(path).empty();
        if (!parsing.second.running || !may_read) continue;
        wait = Wait{Wait::For::Deck, EvalKey{parsing.first, ""}};
        return false;
    }
    return true;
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

bool Session::entry_place(const Value& entry, Patience patience, std::optional<EntryPlace>& place,
                          Wait& wait) const {
    std::string root;
    std::string file;
    Position position;
    if (!path_of(entry["data"]["root"], root) || !path_of(entry["uri"], file) ||
        !position_of(entry["selectionRange"]["start"], position)) {
        return true;
    }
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
        if (files.empty()) continue;
        // (its own deck first)
        auto at = other.first == deck.root ? found.begin() : found.end();
        found.insert(at, DocumentIn{&other.second, files[0]});
    }
    if (found.empty() || found[0].first->root != deck.root) found.clear();
    return found;
}

} // namespace spice::lsp
