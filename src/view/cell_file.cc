#include "view/cell_file.h"

#include <algorithm>
#include <deque>
#include <filesystem>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include "deck/paths.h"
#include "netlist/level_walk.h"
#include "spice/netlist.h"
#include "text/chars.h"
#include "text/command_names.h"
#include "view/cell_needs.h"
#include "view/file_lines.h"
#include "view/named_files.h"
#include "view/own_file.h"

namespace spice::view {

using std::size_t;
using std::string;
using std::string_view;

namespace {

template <size_t N>
bool is_in(string_view name, const char* const (&names)[N]) {
    return std::any_of(std::begin(names), std::end(names),
                       [&](const char* one) { return equals_ignore_case(name, one); });
}
// Commands that a cell can need: modules in Verilog-A, other names of models, the variations of a
// process, and what lines and packages are made of
constexpr const char* kForCells[] = {"hdl",      "malias",     "variation", "appendmodel",
                                     "material", "layerstack", "shape",     "fsoptions",
                                     "ibis",     "ebd",        "pkg",       "icm"};
// Those that the parser reads itself
constexpr const char* kRead[] = {"param", "option", "model", "global", "include", "lib"};
// Options that say what a simulation writes, and in which form: the testbench has its own. (With
// those that Virtuoso sets, `artist=2 psf=2`, HSPICE writes files that only Virtuoso reads)
constexpr const char* kOutput[] = {
    "artist",  "psf",      "post",    "postlvl",  "posttop",       "post_version", "probe",
    "csdf",    "cds",      "sda",     "zuken",    "ingold",        "hier_delim",   "measform",
    "measout", "measfile", "putmeas", "autostop", "finesim_output"};

template <class F>
void for_each_scope(const Scope& scope, const F& f) {
    f(scope);
    for (const Subckt& cell : scope.subckts) for_each_scope(cell.body, f);
}
template <class F>
bool any_of(const std::vector<F>& list, const std::unordered_set<const void*>& items) {
    return std::any_of(list.begin(), list.end(),
                       [&](const F& one) { return items.count(&one) != 0; });
}
// Does the netlist name more folders where a simulator looks for files (`.option search`)?
bool has_search(const Deck& deck) {
    bool has = false;
    for (const auto& file : deck.files) {
        for_each_scope(file->root, [&](const Scope& scope) {
            for (const Option& one : scope.options) {
                has = has || equals_ignore_case(text_of(file->text, one.name), "search");
            }
        });
    }
    return has;
}
// The byte where a record is in its statement, if that is one that a cell can need; else 0
size_t place_of(const Scope& scope, const Record& record) {
    const size_t k = record.index;
    switch (record.kind) {
    case RecordKind::Param: return scope.params[k].key.start;
    case RecordKind::ParamFunction: return scope.param_functions[k].name.start;
    case RecordKind::Global: return scope.globals[k].start;
    case RecordKind::Connect: return scope.connects[k].node1.start;
    case RecordKind::Option: return scope.options[k].name.start;
    case RecordKind::Model: return scope.models[k].name.start;
    case RecordKind::Command: return scope.commands[k].name.start;
    case RecordKind::Include: return scope.includes[k].pos.start;
    case RecordKind::CondLine: return scope.cond_lines[k].pos.start;
    case RecordKind::Alter: return scope.alters[k].pos.start;
    case RecordKind::Subckt: return scope.subckts[k].text.start;
    default: return 0;
    }
}

} // namespace

class CellFile {
  public:
    explicit CellFile(Navigator& of)
        : of_(of), deck_(of.session_.deck()), main_(*deck_.files[deck_.top_files.front()]),
          needs_(of), names_(folder_of(main_.path), has_search(deck_),
                             [&of](const string& path) { return of.usual_path(path); }) {}

    string write(const std::vector<string>& paths, const string& file) {
        std::deque<Place> places;
        std::set<string> names;
        std::unordered_set<const Subckt*> asked;
        for (const string& path : paths) {
            Place& at = places.emplace_back();
            if (!of_.find_place(path, at)) return error_text("no instance has this path");
            const SubcktDef* cell = at.cell->def;
            if (cell == nullptr) {
                return error_text("the top level is no cell: the netlist itself simulates it");
            }
            if (cell->parent != nullptr) {
                return error_text("the cell " + string(cell->name()) +
                                  " is defined inside the cell " + string(cell->parent->name()) +
                                  " and needs it: take that one");
            }
            needs_.add(*cell);
            names.emplace(cell->name());
            asked.insert(cell->def);
        }
        const bool replaces = is_there(file);
        if (replaces) {
            std::error_code failed;
            if (std::any_of(deck_.files.begin(), deck_.files.end(), [&](const auto& one) {
                    return std::filesystem::equivalent(one->path, file, failed);
                })) {
                return error_text(file + " belongs to the netlist that is open: take another name");
            }
            if (!is_own_file(file)) {
                return error_text(file +
                                  " is there already, and it is no file of this kind, or somebody "
                                  "has changed it: take another name");
            }
        }
        copy_all();
        if (!fault_.empty()) return error_text(fault_);

        JsonWriter out;
        out.begin_object();
        out.key("instances");
        out.begin_array();
        for (const Place& at : places) {
            Parameters parameters(of_.session_, of_.circuit_, at);
            const string cell = "the cell " + string(at.cell->def->name());
            const string needed = needs_.from_around(at, parameters.path());
            if (!needed.empty()) return error_text(cell + " uses " + needed + ": take that one");
            const std::vector<Parameters::Value> values = parameters.alone();
            if (!parameters.keeps_branches(values)) {
                return error_text(cell +
                                  " takes another branch of an .if where it stands alone, and no "
                                  "value on the line of an instance changes that: take the cell "
                                  "around it, or the netlist itself");
            }
            write_instance(out, at, values);
        }
        out.end_array();

        string about = names.size() > 1 ? "the cells" : "the cell";
        for (const string& name : names) about += (name == *names.begin() ? " " : ", ") + name;
        about += " of " + of_.usual_path(main_.path) + ", with all that " +
                 (names.size() > 1 ? "they need" : "it needs");
        if (names_.count_from_home()) {
            out_ = ".option search='" + folder_of(main_.path) + "'\n" + out_;
        }
        if (const string why = write_own_file(file, about, out_); !why.empty()) {
            return error_text(file + " cannot be written: " + why);
        }
        out.boolean("replaced", replaces);
        out.number("lines", breaks_in(out_, 0, out_.size()) + 2);
        out.number("cells", std::count_if(copied_.begin(), copied_.end(), [&](const Subckt* one) {
                       return asked.count(one) == 0;
                   }));
        std::set<string> missing = needs_.missing(names_.modules());
        missing.insert(names_.missing().begin(), names_.missing().end());
        write_names(out, "included", included_);
        write_names(out, "missing", missing);
        write_names(out, "left", left_);
        out.end_object();
        return out.take();
    }

  private:
    template <class L>
    static void write_names(JsonWriter& out, string_view key, const L& names) {
        out.key(key);
        out.begin_array();
        for (const string& name : names) out.string(name);
        out.end_array();
    }
    static void write_instance(JsonWriter& out, const Place& at,
                               const std::vector<Parameters::Value>& values) {
        out.begin_object();
        out.string("path", at.path);
        out.string("cell", at.cell->def->name());
        out.key("params");
        out.begin_array();
        for (const Parameters::Value& one : values) {
            out.begin_object();
            out.string("name", one.name);
            if (one.number.ok) {
                out.real("value", one.number.value);
            } else {
                out.string("text", one.text);
            }
            if (one.is_warm) out.boolean("warm", true);
            if (one.is_random) out.boolean("random", true);
            out.end_object();
        }
        out.end_array();
        out.end_object();
    }

    // ---- files that are included as they are: those with models, and those that a simulator has
    // to read as they are

    struct Contents {
        bool has_top = false, has_models = false, has_secrets = false;
    };

    // Is a statement one for the testbench, or for another circuit? (An extractor writes `.title`
    // or `.temp` above its cells: a file of such a one is only included as it is, so these count in
    // the netlist as well)
    bool is_for_top(const SourceFile& file, const Scope& scope, const Record& record) const {
        if (is_extracted(file)) {
            return record.kind <= RecordKind::Multiport || record.kind == RecordKind::Alter ||
                   (record.kind == RecordKind::Analysis &&
                    scope.analyses[record.index].kind != Analysis::Kind::Temp);
        }
        switch (record.kind) {
        case RecordKind::Param:
        case RecordKind::ParamFunction:
        case RecordKind::Global:
        case RecordKind::Option:
        case RecordKind::Model:
        case RecordKind::EncryptedBlock:
        case RecordKind::IgnoredEnd:
        case RecordKind::Include:
        case RecordKind::CondLine:
        case RecordKind::Subckt: return false;
        case RecordKind::Command:
            return !is_in(text_of(file.text, scope.commands[record.index].name), kForCells);
        default: return true;
        }
    }
    void look(const SourceFile& file, const Scope& scope, bool is_top, Contents& found) {
        found.has_models |= !scope.models.empty();
        found.has_secrets |= !scope.encrypted_blocks.empty();
        found.has_top |=
            is_top && std::any_of(scope.order.begin(), scope.order.end(),
                                  [&](const Record& one) { return is_for_top(file, scope, one); });
        for (const Include& line : scope.includes) {
            const IncludeResult& read = deck_.includes[line.request];
            found.has_secrets |= !read.ok(); // (the simulator can find it, where that file is)
            if (!read.ok() || !deck_.files[read.file]->section.empty()) continue;
            const Contents more = contents_of(*deck_.files[read.file]);
            found.has_models |= more.has_models;
            found.has_secrets |= more.has_secrets;
            found.has_top |= is_top && more.has_top;
        }
        for (const Subckt& cell : scope.subckts) look(file, cell.body, false, found);
    }
    // A DSPF file: not all of its lines are in memory
    bool is_extracted(const SourceFile& file) const {
        return of_.session_.line_maps().count(&file) != 0;
    }
    Contents contents_of(const SourceFile& file) {
        const auto [place, is_new] = contents_.emplace(&file, Contents());
        if (!is_new) return place->second;
        Contents found;
        look(file, file.root, true, found);
        found.has_secrets |= is_extracted(file);
        return contents_[&file] = found;
    }
    // `is_more`: a file that is only read for what the netlist lacks (load.h)
    void add_file(const SourceFile& file, bool is_more) {
        const Contents has = contents_of(file);
        const bool is_whole = !file.section.empty() ||
                              (!has.has_top && (has.has_secrets || (has.has_models && !is_more)));
        if (is_more && (is_whole || is_extracted(file)) && !is_wanted(file, has)) return;
        if (is_whole) {
            out_ += line_for(file) + "\n";
        } else if (is_extracted(file)) {
            fault_ = of_.usual_path(file.path) +
                     " is a DSPF file with devices outside of its cells: include it in the "
                     "testbench as it is";
        } else {
            copy(file, is_more);
        }
    }
    // A further file, as a whole: something in it is used. Or it has an encrypted text, and the
    // netlist lacks what nobody can see elsewhere. One that the netlist reads itself comes with the
    // netlist
    bool is_wanted(const SourceFile& file, const Contents& has) {
        if (main_files_.empty()) {
            for (const SourceFile* one : files_from(main_)) main_files_.insert(name_of(*one));
        }
        if (main_files_.count(name_of(file)) != 0) return false;
        if (has.has_secrets && !needs_.missing(names_.modules()).empty()) return true;
        const std::vector<const SourceFile*> all = files_from(file);
        return std::any_of(all.begin(), all.end(), [&](const SourceFile* one) {
            const Scope& root = one->root;
            return any_of(root.params, taken()) || any_of(root.param_functions, taken()) ||
                   any_of(root.models, taken()) ||
                   std::any_of(root.subckts.begin(), root.subckts.end(),
                               [&](const Subckt& cell) { return needs_.has(cell); });
        });
    }
    // This one, and all that it includes
    std::vector<const SourceFile*> files_from(const SourceFile& first) const {
        std::vector<const SourceFile*> files{&first};
        std::unordered_set<const SourceFile*> seen{&first};
        for (size_t k = 0; k < files.size(); ++k) {
            for_each_scope(files[k]->root, [&](const Scope& scope) {
                for (const Include& line : scope.includes) {
                    const IncludeResult& read = deck_.includes[line.request];
                    if (read.ok() && seen.insert(deck_.files[read.file].get()).second) {
                        files.push_back(deck_.files[read.file].get());
                    }
                }
            });
        }
        return files;
    }
    string name_of(const SourceFile& file) const {
        return of_.usual_path(file.path) + (file.section.empty() ? "" : " " + file.section);
    }

    // ---- the lines that include a file, from another folder: by its full path

    static string line_for(const string& path, const string& section) {
        const string quote = path.find('\'') == string::npos ? "'" : "\"";
        return (section.empty() ? ".include " : ".lib ") + quote + path + quote +
               (section.empty() ? "" : " " + section);
    }
    string line_for(const SourceFile& file) {
        const string name = name_of(file);
        if (std::find(included_.begin(), included_.end(), name) == included_.end()) {
            included_.push_back(name);
            for (const SourceFile* one : files_from(file)) look_at_names(*one);
        }
        return line_for(of_.usual_path(file.path), file.section);
    }
    string line_for(const SourceFile& file, const Include& line) {
        const IncludeResult& read = deck_.includes[line.request];
        return read.ok()
                   ? line_for(*deck_.files[read.file])
                   : line_for(names_.not_here(written_name(file, line), read.path), read.section);
    }
    // The name of the file, as the line has it
    static string_view written_name(const SourceFile& file, const Include& line) {
        const Lines lines = statement_at(file, line.pos.start, line.pos.line);
        const string_view text =
            trim(string_view(file.text).substr(lines.start, lines.end - lines.start));
        return name_behind(text.substr(std::min(text.find_first_of(" \t'\""), text.size())));
    }
    // Of a file that stays as it is. (Many lines can take the sections of a library, and each of
    // these the same other files)
    void look_at_names(const SourceFile& file) {
        if (!looked_at_.insert(&file).second) return;
        const string folder = folder_of(file.path);
        names_.look_at(file.text, folder);
        for_each_scope(file.root, [&](const Scope& scope) {
            for (const Include& line : scope.includes) {
                if (deck_.includes[line.request].ok()) {
                    names_.look_at_name(written_name(file, line), folder);
                }
            }
        });
    }

    // ---- the text

    void copy_all() {
        if (!of_.comment_globals_
                 .empty()) { // (`*.GLOBAL` of a CDL file: a simulator does not read it)
            out_ += ".global";
            for (const string& net : of_.comment_globals_) out_ += " " + net;
            out_ += "\n";
        }
        // The files that have what the netlist lacks come first: of two values of a parameter the
        // last one counts
        for (size_t k = 1; k < deck_.top_files.size(); ++k) {
            add_file(*deck_.files[deck_.top_files[k]], true);
            is_over_ = false;
        }
        if (is_extracted(main_)) {
            add_file(main_, false);
        } else {
            copy(main_, false);
        }
    }
    void copy(const SourceFile& file, bool is_more) {
        if (!open_.insert(&file).second) return; // (it includes itself: nobody can read that)
        last_file_ = nullptr; // (it can be the file that was copied last: then its first statement
                              // is there once more)
        const Scope& root = file.root;
        // What the parser cannot read keeps its place, which can be in a branch of an `.if`
        const std::vector<Pos> unread = is_more ? std::vector<Pos>() : unread_in(root);
        auto next = unread.begin();
        for (const Record& record : root.order) {
            if (is_over_ || !fault_.empty()) break;
            for (; next != unread.end() && next->start < place_of(root, record); ++next) {
                copy_unread(file, *next);
            }
            const size_t k = record.index;
            const auto statement = [&](const auto& item, const auto& place) {
                if (!is_more || taken().count(&item) != 0) {
                    copy_statement(file, place.start, place.line);
                }
            };
            switch (record.kind) {
            case RecordKind::Subckt:
                if (needs_.has(root.subckts[k])) copy_cell(file, root.subckts[k]);
                break;
            case RecordKind::Param: statement(root.params[k], root.params[k].key); break;
            case RecordKind::ParamFunction:
                statement(root.param_functions[k], root.param_functions[k].name);
                break;
            case RecordKind::Global: statement(root.globals[k], root.globals[k]); break;
            case RecordKind::Model: statement(root.models[k], root.models[k].name); break;
            case RecordKind::CondLine: statement(root.cond_lines[k], root.cond_lines[k].pos); break;
            case RecordKind::Option:
                if (!is_more) copy_options(file, k);
                break;
            case RecordKind::Command:
                if (!is_more) copy_command(file, root.commands[k]);
                break;
            case RecordKind::Connect:
                if (!is_more) tell_joined(file, root.connects[k]);
                break;
            case RecordKind::EncryptedBlock:
                if (!is_more) copy_secret(file, root.encrypted_blocks[k]);
                break;
            case RecordKind::Include: copy_include(file, root.includes[k], is_more); break;
            case RecordKind::Alter: is_over_ = true; break; // (what follows is for other runs)
            default: break;
            }
        }
        for (; next != unread.end() && !is_over_ && fault_.empty(); ++next) {
            copy_unread(file, *next);
        }
        open_.erase(&file);
    }
    // The items of the further files that the netlist lacks
    const std::unordered_set<const void*>& taken() {
        if (!taken_.empty()) return taken_;
        const Level& top = of_.session_.netlist().top;
        const auto add = [&](const auto& list) {
            for (const auto& one : list) taken_.insert(one.record);
        };
        add(top.params);
        add(top.functions);
        add(top.globals);
        add(top.models);
        taken_.insert(nullptr);
        return taken_;
    }
    void copy_lines(const SourceFile& file, const Lines& lines) {
        const size_t from = out_.size();
        copy_as_they_are(file, lines);
        names_.complete(out_, from, string_view(file.text).substr(lines.start),
                        folder_of(file.path));
    }
    void copy_as_they_are(const SourceFile& file, const Lines& lines) {
        if (!on_disk_.emplace(&file, file).first->second.copy(lines, out_)) {
            fault_ = of_.usual_path(file.path) +
                     " has another text now than the one that was read: ask again";
        }
    }
    // A statement can have several items, `.param a=1 b=2`. false: the one with this byte was the
    // last one that was looked at
    bool is_new(const SourceFile& file, size_t at, std::uint32_t line) {
        if (last_file_ == &file && last_.start <= at && at < last_.end) return false;
        last_file_ = &file;
        last_ = statement_at(file, at, line);
        return true;
    }
    void copy_statement(const SourceFile& file, size_t at, std::uint32_t line) {
        if (is_new(file, at, line)) copy_lines(file, last_);
    }
    // The statements that the tree does not have, in the order of the text. (Other errors are about
    // one that it has, or about none: a comment, the end of a section)
    static std::vector<Pos> unread_in(const Scope& scope) {
        std::vector<Pos> places;
        for (const Diagnostic& one : scope.diagnostics) {
            if (one.kept == Diagnostic::Kept::Nothing) places.push_back(one.pos);
        }
        return places;
    }
    // A statement that the parser cannot read: the simulator can perhaps. (A command that nobody
    // knows is none)
    void copy_unread(const SourceFile& file, const Pos& at) {
        if (!is_new(file, at.start, at.line)) return;
        const string_view text =
            trim(string_view(file.text).substr(last_.start, last_.end - last_.start));
        if (text.empty() || text[0] != '.') return;
        const size_t blank = std::min(text.find_first_of(" \t\r\n(="), text.size());
        const string name = command_of(text.substr(1, blank - 1));
        if (!is_in(name, kRead) && !is_in(name, kForCells)) return;
        if (name == "model") needs_.add_card(name_behind(text.substr(blank)));
        copy_lines(file, last_);
    }
    void copy_options(const SourceFile& file, size_t first) {
        const std::vector<Option>& all = file.root.options;
        if (!is_new(file, all[first].name.start, all[first].name.line)) return;
        const Lines lines = last_;
        size_t end = first;
        while (end < all.size() && all[end].name.start < lines.end) ++end;
        const auto is_output = [&](const Option& one) {
            return is_in(text_of(file.text, one.name), kOutput);
        };
        const auto is_search = [&](const Option& one) {
            return equals_ignore_case(text_of(file.text, one.name), "search") &&
                   one.value.is_expr();
        };
        if (std::none_of(all.begin() + first, all.begin() + end,
                         [&](const Option& one) { return is_output(one) || is_search(one); })) {
            return copy_lines(file, lines);
        }
        string text;
        for (size_t k = first; k < end; ++k) {
            if (is_output(all[k])) continue;
            const Value& value = all[k].value;
            text += ".option " + string(text_of(file.text, all[k].name));
            if (is_search(all[k])) {
                const string path(text_of(file.text, value.text()));
                text += "='" +
                        (is_full_path(path) ? path : join_path(folder_of(main_.path), path)) + "'";
            } else if (value.is_set()) {
                text += "=" + string(text_of(file.text, value.written()));
            }
            text += "\n";
        }
        out_ += text;
        names_.complete(out_, out_.size() - text.size(), text, folder_of(file.path));
    }
    void copy_command(const SourceFile& file, const Command& command) {
        const string name = command_of(text_of(file.text, command.name));
        if (is_in(name, kForCells)) {
            copy_lines(file, lines_between(file, command.name.start, command.name.line,
                                           command.raw.end()));
        } else if (name != "temp" && name != "title") {
            left_.insert("." + name);
        }
    }
    // A `.connect` at the top level is a part of the circuit there. But of two nets of all levels
    // it makes one net in each cell. (It is not copied: HSPICE does it only where the top level has
    // elements on both, and a testbench may have none, decks `connect_unused_node` and
    // `nr_top_two_globals`)
    void tell_joined(const SourceFile& file, const Connect& line) {
        if (globals_.empty()) {
            for_each_branch(of_.session_.netlist().top, [&](const Level& level) {
                for (const Item<Span>& net : level.globals) {
                    globals_.insert(ascii_lower(net.text(*net)));
                }
            });
        }
        const string_view first = text_of(file.text, line.node1),
                          second = text_of(file.text, line.node2);
        const auto is_shared = [&](string_view net) {
            return is_ground_name(net) || globals_.count(ascii_lower(net)) != 0;
        };
        const auto is_gone = [&](string_view net) {
            return !is_ground_name(net) && of_.names_.shared_node(net) == kNoId;
        };
        if (is_shared(first) && is_shared(second) && (is_gone(first) || is_gone(second))) {
            left_.insert(".connect " + string(first) + " " + string(second));
        }
    }
    void copy_include(const SourceFile& file, const Include& line, bool is_more) {
        const IncludeResult& read = deck_.includes[line.request];
        if (read.ok()) {
            add_file(*deck_.files[read.file], is_more);
        } else if (!is_more) {
            out_ += line_for(file, line) + "\n";
        }
    }

    // A cell can include files itself
    void copy_cell(const SourceFile& file, const Subckt& cell) {
        copied_.insert(&cell);
        const Lines all = with_comments(
            // (the line break belongs to it)
            file, lines_between(file, cell.text.start, cell.text.line, cell.text.end() - 1));
        std::vector<std::pair<Lines, const Include*>> includes;
        for_each_scope(cell.body, [&](const Scope& scope) {
            for (const Include& line : scope.includes) {
                includes.emplace_back(statement_at(file, line.pos.start, line.pos.line), &line);
            }
        });
        std::sort(includes.begin(), includes.end(),
                  [](const auto& a, const auto& b) { return a.first.start < b.first.start; });
        Lines rest = all;
        for (const auto& [lines, line] : includes) {
            if (lines.start > rest.start) {
                copy_lines(file, {rest.start, lines.start - 1, rest.first});
            }
            out_ += line_for(file, *line) + "\n";
            rest = {lines.end + 1, all.end,
                    lines.first + breaks_in(file.text, lines.start, lines.end) + 1};
        }
        if (rest.start < rest.end) copy_lines(file, rest);
    }

    void copy_secret(const SourceFile& file, const EncryptedBlock& block) {
        const string_view text = file.text;
        // (a file can have thousands of them: from the last one on)
        if (secret_file_ != &file || block.first_line < secret_.first) {
            secret_file_ = &file, secret_ = {0, 0, file.first_line};
        }
        for (; secret_.first < block.first_line; ++secret_.first) {
            secret_.start = text.find('\n', secret_.start) + 1;
        }
        size_t last = secret_.start;
        for (std::uint32_t line = block.first_line; line < block.last_line; ++line) {
            last = text.find('\n', last) + 1;
        }
        // Its last line is a statement of its own
        const size_t next =
            text.find_first_not_of(" \t\r\n", std::min(text.find('\n', last), text.size()));
        if (next != string::npos && starts_with_ignore_case(text.substr(next), ".unprot")) {
            last = next;
        }
        secret_.end = std::min(text.find('\n', last), text.size());
        copy_as_they_are(file, secret_);
    }

    Navigator& of_;
    const Deck& deck_;
    const SourceFile& main_; // the netlist itself, without the further files
    CellNeeds needs_;
    NamedFiles names_; // in the lines that are copied
    std::unordered_map<const SourceFile*, Contents> contents_;
    std::unordered_set<string> main_files_; // that the netlist itself reads
    std::unordered_set<const void*> taken_;
    std::unordered_set<const Subckt*> copied_;
    std::unordered_map<const SourceFile*, OnDisk> on_disk_;
    // those that are being copied, one inside the other
    std::unordered_set<const SourceFile*> open_;
    std::unordered_set<string> globals_; // the names of `.global` lines, in small letters
    std::vector<string> included_;
    std::unordered_set<const SourceFile*> looked_at_; // these, and all that they include
    // the commands that are not copied, but for those that a testbench always has itself
    std::set<string> left_;
    const SourceFile* last_file_ = nullptr; // the statement that was looked at last
    Lines last_;
    const SourceFile* secret_file_ = nullptr; // the encrypted text that was copied last
    Lines secret_;
    string out_, fault_; // the text, and why there is none
    bool is_over_ = false;
};

string write_cell(Navigator& of, const std::vector<string>& paths, const string& file) {
    return CellFile(of).write(paths, file);
}

} // namespace spice::view
