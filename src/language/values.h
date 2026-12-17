// The values of a place for a hover and the hints of a document: the
// instance paths that the place is read in, in the decks of the open
// documents, and what the query session gives on each path (spice/query.h:
// `resolve_param`, `resolve_element`). A value is written as a netlist
// writes it, with a scale letter.
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "language/answers.h"
#include "query/answers.h"
#include "query/session.h"

namespace spice::language {

// What a value that is not computed in time says
constexpr std::string_view kStillComputing = "the values are still being computed";

// `value` as a netlist writes it: with a scale letter (`2u`, `1.5meg`), at
// most six digits; a value outside the scale letters in exponent form
std::string engineering(double value);
// `value` for a reader: as a netlist writes it, and, when that is not the
// plain number, the number too (`2u (2e-6)`)
std::string shown(double value);

// The instance paths of a place in the deck of one place of a question
struct Scoped {
    std::size_t deck = 0;
    // TopLevel, Instances, or Written: the subckt of the place, which no
    // deck instantiates, is the top cell, with its defaults
    How how = How::TopLevel;
    bool more = false;              // Instances: the deck has more of them
    std::vector<std::string> paths; // the top level is ""
    std::string subckt;             // Written
    const query::Session* session = nullptr;
    std::shared_ptr<const Rooted> rooted; // Written: the session's owner
};

struct ScopeAnswer {
    enum class Result { Found, Waits, Failed, NoInstance };
    Result result = Result::Failed;
    Waits waits;
    std::string why; // Failed
    Scoped scoped;
};

// The scopes of a place: `places` are the place in the decks that hold its
// document, the document's own deck first; a place with no deck is one that
// its deck does not hold. The other decks are tried first, then the own one
// (a deck that reads the document from another one has what the document
// does not define): the first deck that reads the place in the top level or
// in instances gives them. When the place is in a subckt that no deck
// instantiates, `as_top_cell` takes the last such deck with that subckt as
// its top cell; without it the answer is NoInstance.
ScopeAnswer scope_at(const std::vector<Place>& places, bool as_top_cell, bool wait);

// The instance path of the element `element` of the instance `path`
std::string element_path(std::string_view path, std::string_view element);

// The value of the parameter `name` (`m`, ...) of an element as the query
// session gives it; false when it has none
bool param_value(const query::ElementParams& element, std::string_view name, double& value);

// The `m` of the X lines of the instance path `path` when their product is
// not 1: HSPICE uses that many of each element of the instance in parallel,
// and the values of an element are those of one, as written.
struct Multiplier {
    double product = 1;
    std::vector<std::string> from; // each X line with one: `x5 m=2`
};
bool path_multiplier(const query::Session& session, std::string_view path, Multiplier& found);

} // namespace spice::language
