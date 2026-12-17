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
#include "hier/roots.h"
#include "language/calls.h"
#include "language/definition.h"
#include "language/highlights.h"
#include "language/pin_names.h"
#include "language/references.h"
#include "language/scopes.h"
#include "query/json.h"

using spice::view_of;
using spice::language::Found;
using spice::language::Place;
using spice::language::Target;
using spice::query::JsonWriter;

namespace {

namespace language = spice::language;

// The places of a question, with their decks locked and their facts taken
class Question {
  public:
    Question(const spice_language_place* places, std::size_t count) {
        std::vector<const language::LanguageDeck*> decks;
        for (std::size_t k = 0; k < count; ++k) {
            const language::LanguageDeck* deck = places[k].document->deck.get();
            places_.push_back(Place{deck, static_cast<std::uint32_t>(places[k].file),
                                    places[k].offset});
            decks.push_back(deck);
        }
        std::sort(decks.begin(), decks.end());
        decks.erase(std::unique(decks.begin(), decks.end()), decks.end());
        for (const language::LanguageDeck* deck : decks) {
            locks_.emplace_back(deck->lock());
            deck->reader().begin_answer();
        }
    }

    const std::vector<Place>& places() const { return places_; }

  private:
    std::vector<Place> places_;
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

void write_found(JsonWriter& json, const std::vector<Found>& found) {
    json.begin_array();
    for (const Found& text : found) write_text(json, text.deck, text.file, text.span);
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

const char* asked_name(language::Asked::Kind kind) {
    using Kind = language::Asked::Kind;
    switch (kind) {
    case Kind::Include: return "include";
    case Kind::Element: return "element";
    case Kind::Node: return "node";
    case Kind::Pin: return "pin";
    case Kind::Callee: return "callee";
    case Kind::CalleeParam: return "callee_param";
    case Kind::Model: return "model";
    case Kind::ModelOrValue: return "model_or_value";
    case Kind::Value: return "value";
    case Kind::Argument: return "argument";
    case Kind::Definition: return "definition";
    case Kind::Subckt: return "subckt";
    case Kind::Any: return "any";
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

void write_asked(JsonWriter& json, const Place& place, const language::Asked& asked) {
    const language::Reader& reader = place.deck->reader();
    json.begin_object();
    json.key("kind");
    json.string(asked_name(asked.kind));
    json.key("word");
    json.string(reader.text(asked.file, asked.word));
    json.key("element");
    json.string(reader.text(asked.file, asked.element));
    json.key("callee");
    json.string(reader.text(asked.file, asked.callee));
    json.key("pin");
    json.number(asked.pin);
    json.end_object();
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

char* spice_language_definition(const spice_language_place* places, size_t count, bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(places, count);
        language::Definition found = language::definition(question.places(), wait);
        if (found.waits.waits) return write_waits(json, found.waits.deck);
        json.begin_object();
        json.key("deck");
        json.number(found.deck);
        json.key("asked");
        if (found.asks) {
            write_asked(json, question.places()[found.deck], found.asked);
        } else {
            json.null();
        }
        json.key("found");
        json.begin_array();
        for (const Target& target : found.found) {
            json.begin_object();
            json.key("kind");
            json.string(kind_name(target.kind));
            json.key("deck");
            json.number(found.deck);
            json.key("file");
            json.number(target.file);
            write_span(json, target.name);
            json.end_object();
        }
        json.end_array();
        json.end_object();
    });
}

char* spice_language_references(const spice_language_place* places, size_t count, bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(places, count);
        language::References found = language::references(question.places(), wait);
        if (found.waits.waits) return write_waits(json, found.waits.deck);
        json.begin_object();
        json.key("declarations");
        write_found(json, found.declarations);
        json.key("uses");
        write_found(json, found.uses);
        json.end_object();
    });
}

char* spice_language_highlights(const spice_language_place* place, bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(place, 1);
        language::Highlights found = language::highlights(question.places()[0], wait);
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

char* spice_language_call_item(const spice_language_place* places, size_t count, bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(places, count);
        language::CallItemAnswer found = language::call_item(question.places(), wait);
        if (found.waits.waits) return write_waits(json, found.waits.deck);
        json.begin_object();
        json.key("item");
        if (found.found) {
            write_item(json, found.deck, found.item);
        } else {
            json.null();
        }
        json.end_object();
    });
}

char* spice_language_calls(const spice_language_place* place, spice_str stands, bool outgoing,
                           bool by_line, bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(place, 1);
        language::Listing listing = by_line ? language::Listing::ByLine : language::Listing::ByCell;
        language::Calls found = language::calls(question.places()[0], stands_of(view_of(stands)),
                                                outgoing, listing, wait);
        if (found.waits.waits) return write_waits(json, 0);
        json.begin_object();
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

char* spice_language_net_item(const spice_language_place* places, size_t count, bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(places, count);
        const std::vector<Place>& asked = question.places();
        for (std::size_t k = 0; k < asked.size(); ++k) {
            if (language::waits_for_deck(asked[k], wait)) return write_waits(json, k);
        }
        json.begin_object();
        json.key("net");
        for (std::size_t k = 0; k < asked.size(); ++k) {
            language::Reader& reader = asked[k].deck->reader();
            language::NetAt net;
            if (!language::net_named(reader, asked[k].file, asked[k].offset, net)) continue;
            json.begin_object();
            json.key("deck");
            json.number(k);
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

char* spice_language_net_steps(const spice_language_place* place, bool up, bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(place, 1);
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

char* spice_language_scopes(const spice_language_place* place, bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(place, 1);
        language::Scopes found = language::scopes_at(question.places()[0], wait);
        if (found.waits.waits) return write_waits(json, 0);
        json.begin_object();
        json.key("level");
        if (!found.found) {
            json.null();
            return json.end_object();
        }
        json.number(found.level);
        json.key("how");
        switch (found.how) {
        case language::How::TopLevel: json.string("top"); break;
        case language::How::Instances: json.string("instances"); break;
        case language::How::Written: json.string("written"); break;
        }
        json.key("more");
        json.boolean(found.more);
        json.key("paths");
        json.begin_array();
        for (const std::string& path : found.paths) json.string(path);
        json.end_array();
        json.key("subckt");
        json.string(found.subckt);
        json.end_object();
    });
}

char* spice_language_pin_names(const spice_language_place* place, spice_text_place from,
                               spice_text_place to, bool wait) {
    return answer([&](JsonWriter& json) {
        Question question(place, 1);
        language::PinNames found = language::pin_names(
            question.places()[0], {from.line, from.column}, {to.line, to.column}, wait);
        if (found.waits.waits) return write_waits(json, 0);
        json.begin_object();
        json.key("names");
        json.begin_array();
        for (const language::PinName& name : found.names) {
            json.begin_object();
            json.key("file");
            json.number(name.file);
            json.key("offset");
            json.number(name.offset);
            json.key("label");
            json.string(name.label);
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

const spice_deck* spice_document_session(const spice_document* document) {
    return document->deck->session();
}

spice_deck* spice_document_rooted(const spice_document* document, spice_str top,
                                  char** error) {
    try {
        const language::LanguageDeck& deck = *document->deck;
        std::string why = "the document cannot be read";
        std::unique_ptr<spice_deck> made;
        if (deck.session() != nullptr) {
            spice::FoundDefinition def = spice::find_definition(deck.netlist(0), view_of(top));
            why = "no subckt named `" + std::string(view_of(top)) + "`";
            if (def.result == spice::FoundDefinition::Result::Found) {
                made = deck.rooted(*def.def, why);
            }
        }
        if (made == nullptr) *error = text_for_caller(why);
        return made.release();
    } catch (const std::exception&) {
        *error = nullptr;
        return nullptr;
    }
}

} // extern "C"
