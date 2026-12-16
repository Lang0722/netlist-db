#include "editor/faults.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>

#include "text/chars.h"

namespace spice::editor {

namespace {

using std::string_view;

bool is_white_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

// The word of `text` that starts at byte `from`, after its spaces: up to
// the next white space. False when the line ends first.
bool word_from(string_view text, std::size_t from, std::size_t& start, std::size_t& end) {
    start = from;
    while (start < text.size() && (text[start] == ' ' || text[start] == '\t')) ++start;
    end = start;
    while (end < text.size() && !is_white_space(text[end])) ++end;
    return start < end;
}

class Faults {
  public:
    Faults(const Deck& deck, Document& document) : deck_(deck), document_(document) {}

    void read();

  private:
    void collect(const Scope& scope, std::uint32_t file, std::vector<Fault>& found) const;
    Fault fault(const Diagnostic& diagnostic, std::uint32_t file) const;
    void mark(const Diagnostic& diagnostic, string_view text, Fault& fault) const;

    const Deck& deck_;
    Document& document_;
};

void Faults::read() {
    for (std::uint32_t file = 0; file < deck_.files.size(); ++file) {
        std::vector<Fault> found;
        collect(deck_.files[file]->root, file, found);
        std::stable_sort(found.begin(), found.end(),
                         [](const Fault& a, const Fault& b) { return a.start < b.start; });
        if (found.size() > kMaxFaultsOfFile) {
            std::size_t more = found.size() - kMaxFaultsOfFile;
            found.resize(kMaxFaultsOfFile);
            Fault rest;
            rest.file = file;
            rest.warning = true;
            rest.message = std::to_string(more) + " more problems of this file are not listed";
            found.push_back(std::move(rest));
        }
        std::move(found.begin(), found.end(), std::back_inserter(document_.faults));
    }
}

void Faults::collect(const Scope& scope, std::uint32_t file, std::vector<Fault>& found) const {
    for (const Diagnostic& diagnostic : scope.diagnostics) {
        found.push_back(fault(diagnostic, file));
    }
    for (const Include& include : scope.includes) {
        const IncludeResult& result = deck_.includes[include.request];
        if (!result.ok()) found.push_back(fault(result.error, file));
    }
    for (const Subckt& subckt : scope.subckts) collect(subckt.body, file, found);
}

Fault Faults::fault(const Diagnostic& diagnostic, std::uint32_t file) const {
    string_view text = deck_.files[file]->text;
    Fault fault;
    fault.file = file;
    fault.warning = diagnostic.is_warning();
    mark(diagnostic, text, fault);
    if (diagnostic.kind == DiagnosticKind::Unknown && diagnostic.at.is_set()) {
        fault.message = "unknown command `." + std::string(text_of(text, diagnostic.at)) +
                        "`: it is kept as written";
    } else {
        fault.message = diagnostic.message;
    }
    return fault;
}

// Sets the text of `fault` that `diagnostic` is about, in this order: the
// command of an unknown command; the word that the parser kept for the
// error, or the word where its reading stopped (`Diagnostic::at`); the
// name of a `.param` item with no value; else the first line of the
// statement, from its place. An error with no place marks the start of
// the text.
void Faults::mark(const Diagnostic& diagnostic, string_view text, Fault& fault) const {
    Span at = diagnostic.at;
    if (diagnostic.kind == DiagnosticKind::Unknown && at.is_set()) {
        fault.start = at.start == 0 ? 0 : at.start - 1; // (with its `.`)
        fault.end = at.end();
        return;
    }
    if (at.is_set()) {
        bool kept = true;
        fault.start = at.start;
        fault.end = at.end();
        if (at.len == 0) kept = word_from(text, at.start, fault.start, fault.end);
        if (kept && fault.end <= text.size()) return;
    }
    fault.start = 0;
    fault.end = 0;
    if (!diagnostic.pos.is_set()) return;
    std::size_t start = std::min(diagnostic.pos.start, text.size());
    if (diagnostic.kind == DiagnosticKind::ParamNoValue &&
        word_from(text, start, fault.start, fault.end)) {
        return;
    }
    std::size_t line_end = std::min(text.find('\n', start), text.size());
    fault.start = start;
    fault.end = start + trim_end(text.substr(start, line_end - start)).size();
}

} // namespace

void read_faults(const Deck& deck, Document& document) {
    Faults faults(deck, document);
    faults.read();
}

} // namespace spice::editor
