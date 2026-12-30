#include "cell_file.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "deck/paths.h"
#include "scan/lines.h"
#include "spice/netlist.h"
#include "spice/text.h"
#include "text/chars.h"
#include "text/digest.h"

namespace view {

using namespace spice;
using std::size_t;
using std::string;
using std::string_view;

namespace {

// ---- the file that is written

// Its first line has a digest of all that comes behind it: whether somebody has changed the file since
constexpr string_view kHeader = "* Written by the Circuit Workbench (";

string digest_of(string_view text) {
    Digest digest;
    digest.add(text);
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(digest.value().first));
    return hex;
}
// Written here, and as it was then
bool is_ours(const string& file) {
    string bytes, error;
    const size_t from = kHeader.size(), to = from + 17; // (the digest and a bracket)
    return is_regular_file(file, error) && read_file(file, bytes, error) && bytes.size() > to && bytes.compare(0, from, kHeader) == 0 &&
           bytes.compare(from, to - from, digest_of(string_view(bytes).substr(to)) + ")") == 0;
}

// ---- lines of a file

// Whole lines, by their place in the text of the file, without the last line break
struct Lines {
    size_t start = 0, end = 0;
    std::uint32_t first = 1; // the number of the first one in the file
};

std::uint32_t breaks_in(string_view text, size_t from, size_t to) { return static_cast<std::uint32_t>(std::count(text.begin() + from, text.begin() + to, '\n')); }

// From the statement with the byte `from`, which is in the line `line`, to the end of the line with the byte `to`
Lines lines_between(const SourceFile& file, size_t from, std::uint32_t line, size_t to) {
    const string_view text = file.text;
    Lines lines;
    lines.start = statement_start(text, from);
    lines.first = line - breaks_in(text, lines.start, from);
    lines.end = std::min(text.find('\n', to), text.size());
    // Lines that a `\` joins are one line in this text, with empty ones behind it
    const auto& joins = file.joins.pieces;
    const auto next = std::upper_bound(joins.begin(), joins.end(), lines.end, [](size_t at, const TextJoins::Piece& one) { return at < one.joined; });
    if (next == joins.begin() || std::prev(next)->joined < lines.start) return lines;
    const std::uint32_t last = lines.first - file.first_line + breaks_in(text, lines.start, lines.end);
    if (std::prev(next)->line > last) lines.end += std::prev(next)->line - last;
    return lines;
}
Lines statement_at(const SourceFile& file, size_t at, std::uint32_t line) {
    return lines_between(file, at, line, statement_end(file.text, statement_start(file.text, at)));
}
// With the comments right above, which tell what a cell is and where it comes from
Lines with_comments(const SourceFile& file, Lines lines) {
    const size_t body = file.has_title_info && file.title_info.skipped ? file.title_info.line.end() + 1 : 0;
    while (lines.start > body + 1) {
        const size_t above = file.text.rfind('\n', lines.start - 2) + 1; // (npos + 1 is 0)
        if (line_kind(string_view(file.text).substr(above)) != LineKind::Comment) break;
        lines.start = above;
        --lines.first;
    }
    return lines;
}

// The lines of a file as they are on the disk. (Its text in memory is another one: without what is encrypted, and always UTF-8)
class OnDisk {
public:
    explicit OnDisk(const SourceFile& file) : file_(file) {}

    // false: they are not those that were read
    bool copy(const Lines& lines, string& to) {
        if (starts_.empty()) read();
        const string_view known = string_view(file_.text).substr(lines.start, lines.end - lines.start);
        const size_t first = lines.first - 1, end = first + breaks_in(known, 0, known.size()) + 1;
        if (end >= starts_.size()) return false;
        string raw = bytes_.substr(starts_[first], starts_[end] - starts_[first]);
        if (raw.empty() || (raw.back() != '\n' && raw.back() != '\r')) raw += '\n';
        string text = decode_text(raw).text;
        text.pop_back();
        if (text != known) return false;
        to += raw;
        if (to.back() == '\r') to += '\n';
        return true;
    }

private:
    void read() {
        string error;
        starts_.push_back(0);
        if (!read_file(file_.path, bytes_, error)) return;
        for (size_t at = 0; at < bytes_.size(); ++at) { // (decode_text ends a line at a CR without a LF, too)
            if (bytes_[at] == '\n' || (bytes_[at] == '\r' && (at + 1 == bytes_.size() || bytes_[at + 1] != '\n'))) starts_.push_back(at + 1);
        }
        starts_.push_back(bytes_.size());
    }

    const SourceFile& file_;
    string bytes_;
    std::vector<size_t> starts_; // of each line, and the end of the last one
};

// ---- what a cell needs

// The cell that an element line can stand for. With `.option macmod` a transistor can name one in place of a model
string_view cell_of(const ElementLine& line) {
    switch (line.kind()) {
        case RecordKind::SubcktCall: return line.text(line.subckt_call().subckt);
        case RecordKind::Mosfet: return line.text(line.mosfet().model);
        case RecordKind::Bjt: case RecordKind::Jfet: case RecordKind::Diode: return line.text(line.model_element().model);
        default: return {};
    }
}

// The elements of a level, and what to do with them
bool is_for_top(RecordKind kind) {
    switch (kind) {
        case RecordKind::Param: case RecordKind::ParamFunction: case RecordKind::Global: case RecordKind::Option: case RecordKind::Model: case RecordKind::Command:
        case RecordKind::EncryptedBlock: case RecordKind::IgnoredEnd: case RecordKind::Include: case RecordKind::CondLine: case RecordKind::Subckt: return false;
        default: return true;
    }
}

template <size_t N> bool is_in(string_view name, const char* const (&names)[N]) {
    return std::any_of(std::begin(names), std::end(names), [&](const char* one) { return equals_ignore_case(name, one); });
}
// Commands that a cell can need: modules in Verilog-A, other names of models, and the variations of a process
constexpr const char* kForCells[] = {"hdl", "malias", "variation", "appendmodel"};
// Options that say what a simulation writes, and in which form: the testbench has its own. (With those that Virtuoso sets,
// `artist=2 psf=2`, HSPICE writes files that only Virtuoso reads)
constexpr const char* kOutput[] = {"artist", "psf", "post", "postlvl", "posttop", "post_version", "probe", "csdf", "cds", "sda", "zuken", "ingold", "hier_delim",
                                   "measform", "measout", "measfile", "putmeas", "autostop", "finesim_output"};

} // namespace

class CellFile {
public:
    explicit CellFile(Navigator& of) : of_(of), deck_(of.session_.deck()), top_(of.session_.netlist().top) { add_level(top_); }

    string write(string_view path, const string& file) {
        Place at;
        if (!of_.find_place(path, at)) return error_text("no instance has this path");
        const SubcktDef* cell = at.cell->def;
        if (cell == nullptr) return error_text("the top level is no cell: the netlist itself simulates it");
        if (cell->parent != nullptr) return error_text(string(cell->name()) + " is defined inside the cell " + string(cell->parent->name()) + " and needs it: take that one");
        std::error_code failed; // (what fails here fails again when the file is written, and is told then)
        const bool replaces = std::filesystem::exists(file, failed);
        const string why = replaces ? in_the_way(file) : "";
        if (!why.empty()) return error_text(why);
        find_cells(*cell);
        out_ = ": the cell " + string(cell->name()) + " of " + of_.usual_path(deck_.files[deck_.top_files.front()]->path) + ", with all that it needs\n\n";
        if (!of_.comment_globals_.empty()) { // (`*.GLOBAL` of a CDL file: a simulator does not read it)
            out_ += ".global";
            for (const string& net : of_.comment_globals_) out_ += " " + net;
            out_ += "\n";
        }
        // The files that have what the netlist lacks come first: of two values of a parameter the last one counts
        for (size_t k = 1; k < deck_.top_files.size(); ++k) add_file(*deck_.files[deck_.top_files[k]], true);
        copy(*deck_.files[deck_.top_files.front()], false);
        if (!changed_.empty()) return error_text(changed_ + " has another text now than the one that was read: ask again");
        std::filesystem::create_directories(std::filesystem::path(file).parent_path(), failed);
        std::ofstream to(file, std::ios::binary);
        to << kHeader << digest_of(out_) << ")" << out_;
        to.close();
        if (!to) return error_text(file + " cannot be written: " + std::strerror(errno));

        JsonWriter out;
        out.begin_object();
        out.string("cell", cell->name());
        out.boolean("replaced", replaces);
        out.number("lines", breaks_in(out_, 0, out_.size()));
        out.number("cells", copied_.size() - copied_.count(cell->def));
        write_names(out, "included", included_);
        write_names(out, "missing", missing());
        out.end_object();
        return out.take();
    }

private:
    // Why the file that is there may not be replaced
    string in_the_way(const string& file) const {
        std::error_code failed;
        const bool is_open = std::any_of(deck_.files.begin(), deck_.files.end(), [&](const auto& one) { return std::filesystem::equivalent(one->path, file, failed); });
        if (is_open) return file + " belongs to the netlist that is open: take another name";
        return is_ours(file) ? "" : file + " is there already, and it is no file of this kind, or somebody has changed it: take another name";
    }

    static void write_names(JsonWriter& out, string_view key, const std::vector<string>& names) {
        out.key(key);
        out.begin_array();
        for (const string& name : names) out.string(name);
        out.end_array();
    }

    // ---- which cells
    template <class F> static void for_each_branch(const Level& level, F f) {
        for (const IfBlock& block : level.blocks) for (const IfBranch& branch : block.branches) f(branch.level);
    }
    void add_level(const Level& level) {
        levels_.push_back(&level);
        for_each_branch(level, [&](const Level& branch) { add_level(branch); });
    }
    void find_cells(const SubcktDef& wanted) {
        std::unordered_set<string> asked;
        std::vector<const Level*> open;
        const auto use = [&](string_view name) {
            const string key = subckt_key(name);
            if (key.empty() || !asked.insert(key).second) return;
            for (const Level* level : levels_) { // (each branch of an `.if` can have one of its own)
                const SubcktDef* def = level->find_subckt_key(key);
                if (def != nullptr && cells_.insert(def->def).second) open.push_back(&def->body);
            }
        };
        for (use(wanted.name()); !open.empty();) {
            const Level& level = *open.back();
            open.pop_back();
            for (const ElementLine& line : level.elements) use(cell_of(line));
            for (const SubcktDef& def : level.subckts) { // (in the text of this one)
                inner_.insert(def.def);
                open.push_back(&def.body);
            }
            for_each_branch(level, [&](const Level& branch) { open.push_back(&branch); });
        }
    }
    // The files that cannot be read, and the cells and models that are used and that nothing defines. They can be in an encrypted text
    std::vector<string> missing() const {
        std::set<string> names(unread_.begin(), unread_.end());
        const Circuit& circuit = of_.circuit_;
        const auto add = [&](std::uint32_t model) { if (model != kNoId && circuit.models[model].card == nullptr) names.insert(string(circuit.models[model].name)); };
        for (const Cell& cell : circuit.cells) {
            if (cell.def == nullptr || (cells_.count(cell.def->def) == 0 && inner_.count(cell.def->def) == 0)) continue;
            for (const auto& box : cell.black_boxes) if (box.def == nullptr) add(box.model);
            for_each_list(cell, [&](const auto& list) { for (const auto& device : list) add(device.model); });
        }
        return {names.begin(), names.end()};
    }

    // ---- which files are included as they are
    struct Contents { bool has_top = false, has_models = false, has_secrets = false; };
    void look(const Scope& scope, bool is_top, Contents& found) {
        found.has_models |= !scope.models.empty();
        found.has_secrets |= !scope.encrypted_blocks.empty();
        found.has_top |= is_top && std::any_of(scope.order.begin(), scope.order.end(), [](const Record& one) { return is_for_top(one.kind); });
        for (const Include& line : scope.includes) {
            const IncludeResult& read = deck_.includes[line.request];
            found.has_secrets |= !read.ok(); // (the simulator can find it, where that file is)
            if (!read.ok() || !deck_.files[read.file]->section.empty()) continue;
            const Contents more = contents_of(*deck_.files[read.file]);
            found.has_models |= more.has_models;
            found.has_secrets |= more.has_secrets;
            found.has_top |= is_top && more.has_top;
        }
        for (const Subckt& cell : scope.subckts) look(cell.body, false, found);
    }
    Contents contents_of(const SourceFile& file) {
        const auto [place, is_new] = contents_.emplace(&file, Contents());
        if (!is_new) return place->second;
        Contents found;
        look(file.root, true, found);
        found.has_secrets |= of_.session_.line_maps().count(&file) != 0; // (a DSPF file, of which not all lines are in memory)
        return contents_[&file] = found;
    }
    // `is_more`: a file that is only read for what the netlist lacks (load.h)
    void add_file(const SourceFile& file, bool is_more) {
        const Contents has = contents_of(file);
        if (!file.section.empty() || (!has.has_top && (has.has_secrets || (has.has_models && !is_more)))) out_ += line_for(file) + "\n";
        else copy(file, is_more);
    }
    // The lines that include a file from another folder: by its full path
    string line_for(const SourceFile& file) {
        const string& path = of_.usual_path(file.path), name = file.section.empty() ? path : path + " " + file.section;
        if (std::find(included_.begin(), included_.end(), name) == included_.end()) included_.push_back(name);
        return line_for(path, file.section);
    }
    // (one that cannot be read here, the simulator can perhaps, on its machine)
    string line_for(const SourceFile& file, const IncludeResult& read) {
        if (read.ok()) return line_for(*deck_.files[read.file]);
        unread_.push_back(join_path(folder_of(file.path), read.path));
        return line_for(unread_.back(), read.section);
    }
    static string line_for(const string& path, const string& section) {
        const string quote = path.find('\'') == string::npos ? "'" : "\"";
        return (section.empty() ? ".include " : ".lib ") + quote + path + quote + (section.empty() ? "" : " " + section);
    }

    // ---- the text
    void copy(const SourceFile& file, bool is_more) {
        const Scope& root = file.root;
        for (const Record& record : root.order) {
            if (is_over_ || !changed_.empty()) return;
            const size_t k = record.index;
            const auto statement = [&](const auto& item, const auto& place) { if (!is_more || is_taken(&item)) copy_statement(file, statement_at(file, place.start, place.line)); };
            switch (record.kind) {
                case RecordKind::Subckt: if (cells_.count(&root.subckts[k]) != 0) copy_cell(file, root.subckts[k]); break;
                case RecordKind::Param: statement(root.params[k], root.params[k].key); break;
                case RecordKind::ParamFunction: statement(root.param_functions[k], root.param_functions[k].name); break;
                case RecordKind::Global: statement(root.globals[k], root.globals[k]); break;
                case RecordKind::Model: statement(root.models[k], root.models[k].name); break;
                case RecordKind::CondLine: statement(root.cond_lines[k], root.cond_lines[k].pos); break;
                case RecordKind::Option: if (!is_more) copy_options(file, k); break;
                case RecordKind::Command: if (!is_more) copy_command(file, root.commands[k]); break;
                case RecordKind::EncryptedBlock: if (!is_more) copy_secret(file, root.encrypted_blocks[k]); break;
                case RecordKind::Include: copy_include(file, root.includes[k], is_more); break;
                case RecordKind::Alter: is_over_ = true; break; // (what follows is for other runs)
                default: break;
            }
        }
    }
    // Is this item of a further file one that the netlist lacks?
    bool is_taken(const void* item) {
        if (taken_.empty()) {
            const auto add = [&](const auto& list) { for (const auto& one : list) taken_.insert(one.record); };
            add(top_.params);
            add(top_.functions);
            add(top_.globals);
            add(top_.models);
        }
        return taken_.count(item) != 0;
    }
    void copy_lines(const SourceFile& file, const Lines& lines) {
        if (!on_disk_.emplace(&file, file).first->second.copy(lines, out_)) changed_ = of_.usual_path(file.path);
    }
    // A statement can have several items, `.param a=1 b=2`
    bool is_last(const SourceFile& file, const Lines& lines) {
        const std::pair<const SourceFile*, size_t> now(&file, lines.start), was = std::exchange(last_, now);
        return was == now;
    }
    void copy_statement(const SourceFile& file, const Lines& lines) {
        if (!is_last(file, lines)) copy_lines(file, lines);
    }
    void copy_options(const SourceFile& file, size_t first) {
        const std::vector<Option>& all = file.root.options;
        const Lines lines = statement_at(file, all[first].name.start, all[first].name.line);
        if (is_last(file, lines)) return;
        size_t end = first;
        while (end < all.size() && all[end].name.start < lines.end) ++end;
        const auto is_output = [&](const Option& one) { return is_in(text_of(file.text, one.name), kOutput); };
        const auto is_search = [&](const Option& one) { return equals_ignore_case(text_of(file.text, one.name), "search") && one.value.is_expr(); };
        if (std::none_of(all.begin() + first, all.begin() + end, [&](const Option& one) { return is_output(one) || is_search(one); })) return copy_lines(file, lines);
        for (size_t k = first; k < end; ++k) {
            if (is_output(all[k])) continue;
            const Value& value = all[k].value;
            out_ += ".option " + string(text_of(file.text, all[k].name));
            if (is_search(all[k])) out_ += "='" + join_path(folder_of(deck_.files[deck_.top_files.front()]->path), string(text_of(file.text, value.text()))) + "'";
            else if (value.is_set()) out_ += "=" + string(text_of(file.text, value.written()));
            out_ += "\n";
        }
    }

    void copy_include(const SourceFile& file, const Include& line, bool is_more) {
        const IncludeResult& read = deck_.includes[line.request];
        if (read.ok()) add_file(*deck_.files[read.file], is_more);
        else if (!is_more) out_ += line_for(file, read) + "\n";
    }

    // A cell can include files itself
    void copy_cell(const SourceFile& file, const Subckt& cell) {
        copied_.insert(&cell);
        const Lines all = with_comments(file, lines_between(file, cell.text.start, cell.text.line, cell.text.end() - 1)); // (the line break belongs to it)
        std::vector<std::pair<Lines, const Include*>> includes;
        find_includes(file, cell.body, includes);
        std::sort(includes.begin(), includes.end(), [](const auto& a, const auto& b) { return a.first.start < b.first.start; });
        Lines rest = all;
        for (const auto& [lines, line] : includes) {
            if (lines.start > rest.start) copy_lines(file, {rest.start, lines.start - 1, rest.first});
            out_ += line_for(file, deck_.includes[line->request]) + "\n";
            rest = {lines.end + 1, all.end, lines.first + breaks_in(file.text, lines.start, lines.end) + 1};
        }
        if (rest.start < rest.end) copy_lines(file, rest);
    }
    static void find_includes(const SourceFile& file, const Scope& scope, std::vector<std::pair<Lines, const Include*>>& all) {
        for (const Include& line : scope.includes) all.emplace_back(statement_at(file, line.pos.start, line.pos.line), &line);
        for (const Subckt& cell : scope.subckts) find_includes(file, cell.body, all);
    }

    void copy_command(const SourceFile& file, const Command& command) {
        const string_view name = text_of(file.text, command.name);
        if (!is_in(name, kForCells)) return;
        const Lines lines = lines_between(file, command.name.start, command.name.line, command.raw.end());
        // `.hdl 'amp.va'`: a file beside this one
        string_view path = trim(text_of(file.text, command.raw));
        if (equals_ignore_case(name, "hdl") && path.size() > 1) {
            const bool is_quoted = path[0] == '\'' || path[0] == '"';
            path = is_quoted ? path.substr(1, path.find(path[0], 1) - 1) : path.substr(0, path.find_first_of(" \t\r\n"));
            const string full = join_path(folder_of(file.path), string(path));
            std::error_code none;
            if (full != path && std::filesystem::exists(full, none)) {
                const string text = file.text.substr(lines.start, lines.end - lines.start);
                const size_t at = static_cast<size_t>(path.data() - file.text.data()) - lines.start;
                out_ += text.substr(0, at) + of_.usual_path(full) + text.substr(at + path.size()) + "\n";
                return;
            }
        }
        copy_lines(file, lines);
    }

    void copy_secret(const SourceFile& file, const EncryptedBlock& block) {
        const string_view text = file.text;
        size_t start = 0;
        for (std::uint32_t line = file.first_line; line < block.first_line; ++line) start = text.find('\n', start) + 1;
        size_t end = start;
        for (std::uint32_t line = block.first_line; line < block.last_line; ++line) end = text.find('\n', end) + 1;
        // Its last line is a statement of its own
        const size_t next = text.find_first_not_of(" \t\r\n", std::min(text.find('\n', end), text.size()));
        if (next != string::npos && starts_with_ignore_case(text.substr(next), ".unprot")) end = next;
        copy_lines(file, {start, std::min(text.find('\n', end), text.size()), block.first_line});
    }

    Navigator& of_;
    const Deck& deck_;
    const Level& top_;
    std::vector<const Level*> levels_; // the top level, and the branches of its `.if` blocks
    std::unordered_set<const Subckt*> cells_, inner_, copied_; // those that are needed, those that are defined in one of them, and those that are in `out_`
    std::unordered_map<const SourceFile*, Contents> contents_;
    std::unordered_set<const void*> taken_;
    std::unordered_map<const SourceFile*, OnDisk> on_disk_;
    std::vector<string> included_, unread_;
    std::pair<const SourceFile*, size_t> last_{nullptr, 0}; // the statement that was looked at last
    string out_, changed_; // the text, and a file that has another one now
    bool is_over_ = false;
};

string write_cell(Navigator& of, string_view path, const string& file) { return CellFile(of).write(path, file); }

} // namespace view
