// A read of the first run before the walk, for the MOSFET lines: the model
// names of the deck, and `.option wl`. HSPICE takes a word as the model when
// a card of that name is anywhere in the deck (golden/NOTES.md, "Elements:
// MOSFET, diode and BJT").
#include <string>

#include "models/bin_rules.h"
#include "models/options.h"
#include "query/old/lower/lowering.h"
#include "text/chars.h"

namespace spice::query::old {

namespace {

using std::string;
using std::string_view;

struct Body {
    const Scope* scope;
    std::uint32_t file;
};

// The last `.option wl` of a level
enum class Wl { NotWritten, Off, On };

class Reader {
  public:
    Reader(const Deck& deck, const std::vector<File>& files)
        : deck_(deck), files_(files), seen_(deck.files.size(), false) {}

    MosPrepass read();

  private:
    void level(const Scope& scope, std::uint32_t file, Wl& wl);
    void model(const Model& model, string_view file_text);

    const Deck& deck_;
    const std::vector<File>& files_;
    std::vector<bool> seen_;    // by file: it was read
    std::vector<Body> subckts_; // the bodies found so far, to read after their level
    MosPrepass found_;
};

// The last `wl` of the top level wins, else the last one of the first
// subckt (breadth first) that has one.
MosPrepass Reader::read() {
    Wl top = Wl::NotWritten;
    for (std::uint32_t file : deck_.top_files) seen_[file] = true;
    for (std::uint32_t file : deck_.top_files) level(deck_.files[file]->root, file, top);
    Wl subckt = Wl::NotWritten;
    for (std::size_t k = 0; k < subckts_.size(); ++k) { // (the list grows as it is read)
        Wl wl = Wl::NotWritten;
        level(*subckts_[k].scope, subckts_[k].file, wl);
        if (subckt == Wl::NotWritten) subckt = wl;
    }
    found_.wl = (top != Wl::NotWritten ? top : subckt) == Wl::On;
    return std::move(found_);
}

// In deck order, each file once and up to its first `.alter` line
void Reader::level(const Scope& scope, std::uint32_t file, Wl& wl) {
    string_view file_text = files_[file].text;
    for (Record record : scope.order) {
        switch (record.kind) {
        case RecordKind::Option: {
            const Option& option = scope.options[record.index];
            if (equals_ignore_case(text_of(file_text, option.name), "wl")) {
                wl = wl_item(option.value) ? Wl::On : Wl::Off;
            }
            break;
        }
        case RecordKind::Model:
            model(scope.models[record.index], file_text);
            break;
        case RecordKind::Subckt:
            subckts_.push_back(Body{&scope.subckts[record.index].body, file});
            break;
        case RecordKind::Include: {
            const IncludeResult& result = deck_.includes[scope.includes[record.index].request];
            if (result.ok() && !seen_[result.file]) {
                seen_[result.file] = true;
                level(deck_.files[result.file]->root, result.file, wl);
            }
            break;
        }
        case RecordKind::Alter:
            return;
        default:
            break;
        }
    }
}

// Keeps an NMOS or PMOS card name, and the base `nch` of a bin `nch.1`
// (`a.b.1` names no model)
void Reader::model(const Model& model, string_view file_text) {
    if (model.type != ModelType::Nmos && model.type != ModelType::Pmos) return;
    string name = ascii_lower(text_of(file_text, model.name));
    string_view base;
    if (name.find('.') == string::npos) {
        found_.models.insert(std::move(name));
    } else if (bin_base(name, base)) {
        found_.models.insert(string(base));
    }
}

} // namespace

MosPrepass read_mos_prepass(const Deck& deck, const std::vector<File>& files) {
    return Reader(deck, files).read();
}

} // namespace spice::query::old
