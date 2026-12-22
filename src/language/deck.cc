// The load of the deck of a document: its sections, one parse, the Netlists,
// the tables and the session; and the sessions with a subckt as their root.
#include "language/deck.h"

#include <atomic>
#include <filesystem>
#include <system_error>
#include <utility>

#include "deck/lib_file.h"
#include "deck/paths.h"
#include "hier/roots.h"
#include "language/reader.h"
#include "text/chars.h"
#include "text/decode.h"

namespace spice::language {

namespace {

// Whether `text` can have a `.lib` line: `.li`, its shortest form, is in it.
// A quick test before the lines are read (LibFile)
bool mentions_lib(std::string_view text) {
    for (std::size_t at = text.find('.'); at != std::string_view::npos;
         at = text.find('.', at + 1)) {
        if (starts_with_ignore_case(text.substr(at), ".li")) return true;
    }
    return false;
}

// The `.lib` sections that `text` defines, at most kMaxSections
std::vector<std::string> defined_sections(const DecodedText& text) {
    if (!mentions_lib(text.text)) return {};
    std::vector<std::string> names = LibFile(text).defined_sections();
    if (names.size() > kMaxSections) names.resize(kMaxSections);
    return names;
}

// The `.lib` sections that the file `path` defines
std::vector<std::string> defined_sections(const std::string& path) {
    std::string bytes;
    std::string error;
    if (!read_file(path, bytes, error)) return {};
    return defined_sections(decode_bytes(std::move(bytes)));
}

// The tables of a document that cannot be read: its file, with the fault
editor::Document unread(const std::string& path, const std::string& message) {
    editor::Document document;
    editor::File file;
    file.path = path;
    document.files.push_back(std::move(file));
    editor::Fault fault;
    fault.message = message;
    document.faults.push_back(std::move(fault));
    return document;
}

} // namespace

std::unique_ptr<LanguageDeck> LanguageDeck::load(const DeckOptions& options) {
    std::unique_ptr<LanguageDeck> loaded(new LanguageDeck);
    // The text that the caller gives for the document is asked for once,
    // for its sections and its parse
    SuppliedText root;
    bool supplied = options.supply && options.supply(options.path, root);
    std::vector<std::string> sections = !supplied ? defined_sections(options.path)
                                        : root.error.empty() ? defined_sections(root.text)
                                                             : std::vector<std::string>();
    std::atomic<bool> taken{!supplied};
    query::LoadOptions asked;
    asked.path = options.path;
    asked.texts = [&](const std::string& path, SuppliedText& text) {
        if (path == options.path && !taken.exchange(true)) {
            text = std::move(root);
            return true;
        }
        return options.supply && options.supply(path, text);
    };
    query::LoadError error;
    loaded->parsed_ = query::Session::parse(asked, sections, error);
    if (loaded->parsed_ == nullptr) {
        loaded->document_ = unread(options.path, error.message);
        return loaded;
    }
    const Deck& deck = loaded->parsed_->deck;
    std::vector<const Netlist*> netlists = {&loaded->parsed_->netlist};
    loaded->sections_.reserve(deck.top_files.size());
    for (std::size_t k = 1; k < deck.top_files.size(); ++k) {
        loaded->sections_.push_back(build_netlist(deck, k));
    }
    for (const Netlist& section : loaded->sections_) netlists.push_back(&section);
    for (const auto& file : deck.files) {
        for (const auto& read : loaded->parsed_->dspf_reads) {
            if (file->section.empty() && file->path == read.first) {
                loaded->lines_.emplace(file.get(), read.second.lines);
            }
        }
    }
    loaded->document_ = editor::read_document(deck, netlists, loaded->lines_);
    loaded->session_ = std::make_unique<spice_deck>();
    loaded->session_->session = query::Session::of_parse(loaded->parsed_, asked, error);
    return loaded;
}

LanguageDeck::~LanguageDeck() = default;

const Netlist& LanguageDeck::netlist(std::size_t k) const {
    return k == 0 ? parsed_->netlist : sections_[k - 1];
}

void LanguageDeck::evaluate() const {
    if (session_ == nullptr) return;
    session_->session->facts();
    evaluated_ = true;
}

const HierFacts* LanguageDeck::facts() const {
    return evaluated_ ? &session_->session->facts() : nullptr;
}

Rooted LanguageDeck::rooted(std::string_view top) const {
    Rooted made;
    if (session_ == nullptr) {
        made.error = "the document cannot be read";
        return made;
    }
    FoundDefinition def = find_definition(netlist(0), top);
    if (def.result != FoundDefinition::Result::Found) {
        made.error = "no subckt named `" + std::string(top) + "`";
        return made;
    }
    query::LoadOptions asked = session_->session->options();
    asked.has_top = true;
    asked.top = qualified_name(*def.def);
    query::LoadError why;
    made.deck = std::make_unique<spice_deck>();
    made.deck->session = query::Session::of_parse(parsed_, asked, why);
    if (made.deck->session == nullptr) {
        made.deck = nullptr;
        made.error = why.message;
        return made;
    }
    made.deck->session->facts();
    return made;
}

void LanguageDeck::evaluate_as_top(std::string_view top) const {
    if (as_top(top) != nullptr) return;
    auto made = std::make_shared<const Rooted>(rooted(top));
    std::lock_guard<std::mutex> held(rooted_lock_);
    for (const auto& kept : rooted_) {
        if (kept.first == top) return;
    }
    if (rooted_.size() == kMaxTopCells) rooted_.erase(rooted_.begin());
    rooted_.emplace_back(std::string(top), std::move(made));
}

std::shared_ptr<const Rooted> LanguageDeck::as_top(std::string_view top) const {
    std::lock_guard<std::mutex> held(rooted_lock_);
    for (const auto& kept : rooted_) {
        if (kept.first == top) return kept.second;
    }
    return nullptr;
}

const std::string& LanguageDeck::canonical_path(std::uint32_t file) const {
    canonical_.resize(document_.files.size());
    std::string& found = canonical_[file];
    if (found.empty()) {
        std::error_code error;
        std::filesystem::path path = std::filesystem::canonical(document_.files[file].path, error);
        found = error ? document_.files[file].path : path.string();
    }
    return found;
}

Reader& LanguageDeck::reader() const {
    if (reader_ == nullptr) reader_ = std::make_unique<Reader>(*this);
    return *reader_;
}

} // namespace spice::language
