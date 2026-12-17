// The C header spice/language.h: the answers about names as JSON. The decks
// of a question are locked for it, in the order of their addresses. No
// exception leaves it: one of the standard library (no memory left) gives a
// null answer.
#include "spice/language.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "c_text.h"
#include "editor/c_document.h"
#include "language/calls.h"
#include "language/definition.h"
#include "language/highlights.h"
#include "language/hints.h"
#include "language/hover.h"
#include "language/references.h"
#include "query/json.h"

using spice::view_of;
using spice::language::Found;
using spice::language::Place;
using spice::language::Target;
using spice::query::JsonWriter;

namespace {

namespace language = spice::language;

// The places of a question, with their decks locked and their facts taken.
// The places of the caller are its document in each deck that holds it, the
// document's own deck first.
class Question {
  public:
    // At the places as given
    Question(const spice_language_place* places, std::size_t count) {
        std::vector<const language::LanguageDeck*> decks;
        for (std::size_t k = 0; k < count; ++k) {
            const language::LanguageDeck* deck = places[k].document->deck.get();
            places_.push_back(Place{deck, static_cast<std::uint32_t>(places[k].file),
                                    places[k].offset});
            decks_.push_back(k);
            decks.push_back(deck);
        }
        std::sort(decks.begin(), decks.end());
        decks.erase(std::unique(decks.begin(), decks.end()), decks.end());
        for (const language::LanguageDeck* deck : decks) {
            locks_.emplace_back(deck->lock());
            deck->reader().begin_answer();
        }
    }

    // At the place as written `at` of the document, in each deck that holds
    // it: none when its own deck does not. `own_first`: in the order given,
    // else with the own deck last (a deck that reads the document from
    // another one has what the document does not define).
    Question(const spice_language_place* documents, std::size_t count, spice_text_place at,
             bool own_first)
        : Question(documents, count) {
        std::vector<Place> located;
        std::vector<std::size_t> decks;
        for (std::size_t k = 0; k < places_.size(); ++k) {
            Place place;
            if (!language::locate(places_[k], {at.line, at.column}, place)) {
                if (k == 0) break;
                continue;
            }
            located.push_back(place);
            decks.push_back(k);
        }
        if (!own_first && !located.empty()) {
            std::rotate(located.begin(), located.begin() + 1, located.end());
            std::rotate(decks.begin(), decks.begin() + 1, decks.end());
        }
        places_ = std::move(located);
        decks_ = std::move(decks);
    }

    const std::vector<Place>& places() const { return places_; }
    // The place of the caller of place `k`
    std::size_t deck(std::size_t k) const { return decks_[k]; }

  private:
    std::vector<Place> places_;
    std::vector<std::size_t> decks_;
    std::vector<std::unique_lock<std::mutex>> locks_;
};

// Freed by the caller with `spice_free_text`; null when out of memory
char* text_for_caller(const std::string& json) {
    char* text = static_cast<char*>(std::malloc(json.size() + 1));
    if (text != nullptr) std::memcpy(text, json.c_str(), json.size() + 1);
    return text;
}

// The JSON that `write(json)` writes, as a text for the caller
template <class Write>
char* answer(Write write) {
    try {
        JsonWriter json;
        write(json);
        return text_for_caller(json.take());
    } catch (const std::exception&) {
        return nullptr;
    }
}

// `{"waits": k}`
void write_waits(JsonWriter& json, std::size_t deck) {
    json.begin_object();
    json.key("waits");
    json.number(deck);
    json.end_object();
}

// `{"waits": k}`, with `"top": subckt` when it waits for that session
void write_waits(JsonWriter& json, const language::Waits& waits) {
    json.begin_object();
    json.key("waits");
    json.number(waits.deck);
    if (!waits.top.empty()) {
        json.key("top");
        json.string(waits.top);
    }
    json.end_object();
}

void write_span(JsonWriter& json, spice::Span span) {
    json.key("start");
    json.number(span.start);
    json.key("end");
    json.number(span.end());
}

void write_text(JsonWriter& json, std::size_t deck, std::uint32_t file, spice::Span span) {
    json.begin_object();
    json.key("deck");
    json.number(deck);
    json.key("file");
    json.number(file);
    write_span(json, span);
    json.end_object();
}

void write_found(JsonWriter& json, const Question& question, const std::vector<Found>& found) {
    json.begin_array();
    for (const Found& text : found) {
        write_text(json, question.deck(text.deck), text.file, text.span);
    }
    json.end_array();
}

const char* kind_name(Target::Kind kind) {
    switch (kind) {
    case Target::Kind::Subckt: return "subckt";
    case Target::Kind::Model: return "model";
    case Target::Kind::Param: return "param";
    case Target::Kind::Function: return "function";
    case Target::Kind::Port: return "port";
    case Target::Kind::Argument: return "argument";
    case Target::Kind::File: return "file";
    }
    return "";
}

const char* stands_name(language::Stands stands) {
    switch (stands) {
    case language::Stands::TopLevel: return "top";
    case language::Stands::Subckt: return "subckt";
    case language::Stands::Line: return "line";
    case language::Stands::Nothing: return "none";
    }
    return "";
}

void write_item(JsonWriter& json, std::size_t deck, const language::CallItem& item) {
    json.begin_object();
    json.key("deck");
    json.number(deck);
    json.key("stands");
    json.string(stands_name(item.stands));
    json.key("name");
    json.string(item.name);
    json.key("detail");
    json.string(item.detail);
    json.key("file");
    json.number(item.file);
    json.key("range");
    json.begin_object();
    write_span(json, item.range);
    json.end_object();
    json.key("selection");
    json.begin_object();
    write_span(json, item.selection);
    json.end_object();
    json.end_object();
}

language::Stands stands_of(std::string_view name) {
    if (name == "top") return language::Stands::TopLevel;
    if (name == "subckt") return language::Stands::Subckt;
    if (name == "line") return language::Stands::Line;
    return language::Stands::Nothing;
}

} // namespace

extern "C" {

char* spice_language_definition(const spice_language_place* places, size_t count,
                                spice_text_place at, bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(places, count, at, true);
        language::Definition found = language::definition(question.places(), wait);
        if (found.waits.waits) return write_waits(json, question.deck(found.waits.deck));
        json.begin_object();
        json.key("found");
        json.begin_array();
        for (const Target& target : found.found) {
            json.begin_object();
            json.key("kind");
            json.string(kind_name(target.kind));
            json.key("deck");
            json.number(question.deck(found.deck));
            json.key("file");
            json.number(target.file);
            write_span(json, target.name);
            json.end_object();
        }
        json.end_array();
        json.end_object();
    });
}

char* spice_language_references(const spice_language_place* places, size_t count,
                                spice_text_place at, bool declarations, bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(places, count, at, false);
        language::References found = language::references(question.places(), wait);
        if (found.waits.waits) return write_waits(json, question.deck(found.waits.deck));
        json.begin_object();
        json.key("places");
        write_found(json, question,
                    language::distinct_places(found, question.places(), declarations));
        json.end_object();
    });
}

char* spice_language_highlights(const spice_language_place* place, spice_text_place at,
                                bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(place, 1, at, true);
        language::Highlights found;
        if (!question.places().empty()) {
            found = language::highlights(question.places()[0], wait);
        }
        if (found.waits.waits) return write_waits(json, 0);
        json.begin_object();
        json.key("marks");
        json.begin_array();
        for (const language::Highlight& mark : found.marks) {
            json.begin_object();
            json.key("file");
            json.number(mark.file);
            write_span(json, mark.span);
            json.key("defined");
            json.boolean(mark.defined);
            json.end_object();
        }
        json.end_array();
        json.end_object();
    });
}

char* spice_language_call_item(const spice_language_place* places, size_t count,
                               spice_text_place at, bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(places, count, at, false);
        language::CallItemAnswer found = language::call_item(question.places(), wait);
        if (found.waits.waits) return write_waits(json, question.deck(found.waits.deck));
        json.begin_object();
        json.key("item");
        if (found.found) {
            write_item(json, question.deck(found.deck), found.item);
        } else {
            json.null();
        }
        json.end_object();
    });
}

char* spice_language_calls(const spice_language_place* place, spice_text_place at,
                           spice_str stands, bool outgoing, bool by_line, bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(place, 1, at, true);
        language::Listing listing = by_line ? language::Listing::ByLine : language::Listing::ByCell;
        language::Calls found;
        if (!question.places().empty()) {
            found = language::calls(question.places()[0], stands_of(view_of(stands)), outgoing,
                                    listing, wait);
        }
        if (found.waits.waits) return write_waits(json, 0);
        json.begin_object();
        if (found.known) {
            json.key("file");
            json.number(question.places()[0].file);
        }
        json.key("calls");
        if (!found.known) {
            json.null();
            return json.end_object();
        }
        json.begin_array();
        for (const language::Call& call : found.calls) {
            json.begin_object();
            json.key("item");
            write_item(json, 0, call.item);
            json.key("lines");
            json.begin_array();
            for (spice::Span line : call.lines) {
                json.begin_object();
                write_span(json, line);
                json.end_object();
            }
            json.end_array();
            json.end_object();
        }
        json.end_array();
        json.end_object();
    });
}

char* spice_language_net_item(const spice_language_place* places, size_t count,
                              spice_text_place at, bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(places, count, at, false);
        const std::vector<Place>& asked = question.places();
        for (std::size_t k = 0; k < asked.size(); ++k) {
            if (language::waits_for_deck(asked[k], wait)) {
                return write_waits(json, question.deck(k));
            }
        }
        json.begin_object();
        json.key("net");
        for (std::size_t k = 0; k < asked.size(); ++k) {
            language::Reader& reader = asked[k].deck->reader();
            language::NetAt net;
            if (!language::net_named(reader, asked[k].file, asked[k].offset, net)) continue;
            json.begin_object();
            json.key("deck");
            json.number(question.deck(k));
            json.key("name");
            json.string(net.name);
            json.key("detail");
            json.string(language::where_text(reader, net.net));
            json.key("file");
            json.number(asked[k].file);
            write_span(json, net.word);
            json.end_object();
            return json.end_object();
        }
        json.null();
        json.end_object();
    });
}

char* spice_language_net_steps(const spice_language_place* place, spice_text_place at, bool up,
                               bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(place, 1, at, true);
        if (question.places().empty()) {
            json.begin_object();
            json.key("steps");
            json.null();
            return json.end_object();
        }
        const Place& asked = question.places()[0];
        if (language::waits_for_deck(asked, wait)) return write_waits(json, 0);
        language::Reader& reader = asked.deck->reader();
        json.begin_object();
        json.key("steps");
        language::NetAt net;
        if (!language::net_named(reader, asked.file, asked.offset, net)) {
            json.null();
            return json.end_object();
        }
        std::size_t more = 0;
        std::vector<language::Hop> hops =
            up ? language::up(reader, net.net, more) : language::down(reader, net.net, more);
        json.begin_array();
        for (const language::Hop& hop : hops) {
            json.begin_object();
            json.key("name");
            json.string(hop.name);
            json.key("detail");
            json.string(up ? hop.instance + " in " + hop.cell
                           : hop.instance + ": port of " + hop.cell);
            json.key("file");
            json.number(hop.at.file);
            write_span(json, hop.at.span);
            json.end_object();
        }
        json.end_array();
        json.key("more");
        json.number(more);
        json.key("word");
        json.begin_object();
        json.key("file");
        json.number(asked.file);
        write_span(json, net.word);
        json.end_object();
        json.end_object();
    });
}

char* spice_language_hover(const spice_language_place* places, size_t count,
                           spice_text_place at, bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(places, count);
        language::Hover found = language::hover(question.places(), {at.line, at.column}, wait);
        if (found.waits.waits) return write_waits(json, found.waits);
        json.begin_object();
        json.key("hover");
        if (found.found) {
            json.string(found.text);
        } else {
            json.null();
        }
        json.end_object();
    });
}

char* spice_language_hints(const spice_language_place* places, size_t count,
                           spice_text_place from, spice_text_place to, bool values, bool pins,
                           bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(places, count);
        language::Hints found = language::hints(question.places(), {from.line, from.column},
                                                {to.line, to.column}, values, pins, wait);
        if (found.waits.waits) return write_waits(json, found.waits);
        json.begin_object();
        json.key("hints");
        json.begin_array();
        for (const language::Hint& hint : found.hints) {
            json.begin_object();
            json.key("kind");
            json.string(hint.kind == language::Hint::Kind::Value ? "value" : "pin");
            json.key("file");
            json.number(hint.file);
            json.key("offset");
            json.number(hint.offset);
            json.key("label");
            json.string(hint.label);
            json.end_object();
        }
        json.end_array();
        json.end_object();
    });
}

void spice_document_evaluate(const spice_document* document) {
    try {
        document->deck->evaluate();
    } catch (const std::exception&) {
        // (no memory left: the deck stays without its facts)
    }
}

void spice_document_evaluate_as_top(const spice_document* document, spice_str top) {
    try {
        document->deck->evaluate_as_top(view_of(top));
    } catch (const std::exception&) {
        // (no memory left: the hover gives no values)
    }
}

} // extern "C"
