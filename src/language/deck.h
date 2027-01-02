// The deck of a document in an editor: one parse of the document and of the
// `.lib` sections it defines, the Netlist of each, the editor's tables made
// from that parse and those Netlists, and the query session on the Netlist of
// the document. The hierarchy facts are computed when the caller asks
// (`evaluate`, on a thread of its own); the lookups read them once they are.
// So are the sessions with a subckt as their root (`evaluate_as_top`), which
// give the values of a subckt that no deck instantiates.
#pragma once

#include <atomic>
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "editor/document.h"
#include "elab/facts.h"
#include "query/session.h"
#include "spice/netlist.h"
#include "spice/parser.h"

namespace spice::language {

class Reader;

// The most `.lib` sections of a document that are read with it
constexpr std::size_t kMaxSections = 200;

// The most sessions with a subckt as their root that a deck keeps; the
// oldest goes first
constexpr std::size_t kMaxTopCells = 4;

// A session over the parse of a deck with a subckt as its root, with its
// facts; null with why there is none
struct Rooted {
    std::unique_ptr<query::Session> session;
    std::string error;
};

struct DeckOptions {
    std::string path; // the document
    // The texts of the open documents, in place of their files
    SupplyText supply;
    // An earlier parse of the document: the files that are still the same are
    // not parsed again (LoadOptions::before)
    std::shared_ptr<const query::Parsed> before;
};

class LanguageDeck {
  public:
    // Never null: a document that cannot be read has the fault in its tables.
    static std::unique_ptr<LanguageDeck> load(const DeckOptions& options);
    ~LanguageDeck();

    const editor::Document& document() const { return document_; }
    // Null when the document cannot be read
    const std::shared_ptr<const query::Parsed>& parsed() const { return parsed_; }
    const Deck* deck() const { return parsed_ ? &parsed_->deck : nullptr; }
    // The Netlist of top file `k`: 0 is the document, the others its sections
    const Netlist& netlist(std::size_t k) const { return *parsed_->netlists[k]; }
    // Null when the document cannot be read
    const query::Session* session() const { return session_.get(); }

    // Computes the hierarchy facts of the session.
    void evaluate() const;
    // Null until `evaluate` is done
    const HierFacts* facts() const;

    // Computes the session with the subckt `top` (as `find_definition` reads
    // a name) as its root, and keeps it.
    void evaluate_as_top(std::string_view top) const;
    // The session that `evaluate_as_top(top)` keeps; null until it is done
    std::shared_ptr<const Rooted> as_top(std::string_view top) const;

    // The lookups of the deck, for one thread
    Reader& reader() const;

  private:
    LanguageDeck() = default;
    Rooted rooted(std::string_view top) const;

    std::shared_ptr<const query::Parsed> parsed_;
    editor::Document document_;
    std::unique_ptr<query::Session> session_;
    mutable std::atomic<bool> evaluated_{false};
    // The oldest first
    mutable std::vector<std::pair<std::string, std::shared_ptr<const Rooted>>> rooted_;
    mutable std::mutex rooted_lock_;

    mutable std::unique_ptr<Reader> reader_;
};

} // namespace spice::language
