// The deck of a document in an editor: one parse of the document and of the
// `.lib` sections it defines, the Netlist of each, the editor's tables made
// from that parse and those Netlists, and the query session on the Netlist of
// the document. The hierarchy facts are computed when the caller asks
// (`evaluate`, on a thread of its own); the lookups read them once they are.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "editor/document.h"
#include "hier/facts.h"
#include "query/c_deck.h"
#include "query/session.h"
#include "spice/netlist.h"
#include "spice/parser.h"
#include "text/line_map.h"

namespace spice::language {

class Reader;

// The most `.lib` sections of a document that are read with it
constexpr std::size_t kMaxSections = 200;

struct DeckOptions {
    std::string path; // the document
    // The texts of the open documents, in place of their files
    SupplyText supply;
};

class LanguageDeck {
  public:
    // Never null: a document that cannot be read has the fault in its tables.
    static std::unique_ptr<LanguageDeck> load(const DeckOptions& options);
    ~LanguageDeck();

    const editor::Document& document() const { return document_; }
    // Null when the document cannot be read
    const Deck* deck() const { return parsed_ ? &parsed_->deck : nullptr; }
    // The Netlist of top file `k`: 0 is the document, the others its sections
    const Netlist& netlist(std::size_t k) const;
    // Null when the document cannot be read
    const spice_deck* session() const { return session_.get(); }

    // Computes the hierarchy facts of the session.
    void evaluate() const;
    // Null until `evaluate` is done
    const HierFacts* facts() const;

    // A session with `def` as its root over the same parse, with its facts;
    // null with `error` when it cannot be made.
    std::unique_ptr<spice_deck> rooted(const SubcktDef& def, std::string& error) const;

    // The lookups of the deck: one at a time, under `lock`.
    std::mutex& lock() const { return lock_; }
    Reader& reader() const;

  private:
    LanguageDeck() = default;

    std::shared_ptr<query::Parsed> parsed_;
    std::vector<Netlist> sections_;
    // The files that the parser read without some of their lines
    std::unordered_map<const SourceFile*, LineMap> lines_;
    editor::Document document_;
    std::unique_ptr<spice_deck> session_;
    mutable std::atomic<bool> evaluated_{false};

    mutable std::mutex lock_;
    mutable std::unique_ptr<Reader> reader_;
};

} // namespace spice::language
