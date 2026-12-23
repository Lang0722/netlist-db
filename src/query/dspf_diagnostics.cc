#include "query/dspf_diagnostics.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "dspf/back_annotated.h"
#include "dspf/files.h"
#include "dspf/format/scanner.h"
#include "dspf/terminal.h"
#include "hier/path.h"
#include "netlist/level_nets.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using dspf::BackAnnotated;
using dspf::BlockFit;
using dspf::RecordMiss;
using std::string;
using std::string_view;
using std::to_string;

// The names of one row: all are counted, and the first ones have their text.
class Names {
  public:
    // `text`: a function, since a file can have a million names that are not shown
    template <class Text>
    void add(Text text) {
        if (count_ < kShown) shown_ += (count_ == 0 ? "" : ", ") + text();
        ++count_;
    }
    std::size_t count() const { return count_; }
    bool empty() const { return count_ == 0; }
    // `a, b, ...`
    string text() const { return count_ > kShown ? shown_ + ", ..." : shown_; }

  private:
    static constexpr std::size_t kShown = 5;
    std::size_t count_ = 0;
    string shown_;
};

string blocks_text(std::size_t n) { return counted(n, "`*|NET` block", "`*|NET` blocks"); }
string records_text(std::size_t n) { return counted(n, "`*|I` record", "`*|I` records"); }

string over_limit() {
    return " larger than the " + to_string(dspf::kBlockLimit >> 20) +
           " MiB that the loader holds for one block (";
}

// The instance a name was looked for in: `buf` at `xb0`, or the scope
string miss_place(const dspf::NameMiss& miss) {
    const string def = ticked(def_name(miss.def));
    return miss.at.empty() ? def : def + " at " + ticked(miss.at);
}

// Why a name of a DSPF stops below its scope
string miss_text(string_view name, const dspf::NameMiss& miss) {
    const string part = ticked(name.substr(miss.start, miss.end - miss.start));
    switch (miss.why) {
    case dspf::NameMiss::Why::NoElement: break;
    case dspf::NameMiss::Why::NotInstance:
        return part + " in " + miss_place(miss) + " is a " +
               kind_name(miss.line->kind(), miss.line->name()) + ", not an instance";
    case dspf::NameMiss::Why::Unbound:
        return part + " in " + miss_place(miss) + " calls subckt " +
               ticked(miss.line->text(miss.line->subckt_call().subckt)) + " and makes no instance";
    }
    return "no " + part + " in " + miss_place(miss);
}

// Why the pin of a `*|I` record names no terminal of its element
string pin_text(const RecordMiss& r) {
    const ElementLine& line = *r.line;
    if (line.kind() != RecordKind::SubcktCall) {
        std::vector<string_view> nodes;
        line_nodes(line, nodes);
        const char letter = ascii_lower(line.name().front());
        return "a " + kind_name(line.kind(), line.name()) + " with " + to_string(nodes.size()) +
               " pins; default terminal names " + dspf::terminal_names(line.kind(), letter);
    }
    if (r.binds_to == nullptr) {
        return "it calls subckt " + ticked(line.text(line.subckt_call().subckt)) +
               ", which has no visible definition on this path";
    }
    return "subckt " + ticked(def_name(r.binds_to)) + " has no port " + ticked(r.pin);
}

// The rows of one file of `.option sim_dspf`, each at the line of the option
class BackAnnotatedRows {
  public:
    BackAnnotatedRows(const Session& session, PathFinder& paths, const BackAnnotated& file,
                      std::vector<Diag>& rows)
        : session_(session), paths_(paths), file_(file), name_(ticked(file.option.file)),
          rows_(rows) {}

    void add_all();

  private:
    void add(const char* code, string message);
    // False with a row when the parasitics of the file are not there
    bool is_read();
    void blocks();
    void records();
    void add_blocks();
    void add_records();
    void add_large_blocks();
    // What a record that names no instance with its first name would name without its first
    // letter (`MXB0/XI0/MN1`), or empty
    string letter_hint(const RecordMiss& r);

    const Session& session_;
    PathFinder& paths_;
    const BackAnnotated& file_;
    const string name_;
    std::vector<Diag>& rows_;

    Names no_net_;           // the blocks that name no net of the scope
    Names no_instance_;      // the blocks, then the records, with a path through no instance
    std::size_t blocks_without_instance_ = 0;
    std::size_t records_without_instance_ = 0;
    Names no_net_below_;     // the blocks of an instance that has no such net
    Names no_device_;        // the records of an instance that has no such element
    Names no_pin_;           // the records of a pin that is no terminal of the element
};

void BackAnnotatedRows::add(const char* code, string message) {
    Diag row;
    row.level = DiagLevel::Warning;
    row.code = code;
    row.message = std::move(message);
    row.has_loc = true;
    row.loc = session_.loc(file_.option.in, file_.option.pos.line);
    rows_.push_back(std::move(row));
}

void BackAnnotatedRows::add_all() {
    if (!is_read()) return;
    blocks();
    records();
    add_blocks();
    add_records();
    add_large_blocks();
}

bool BackAnnotatedRows::is_read() {
    switch (file_.status) {
    case BackAnnotated::Status::FileMissing:
        add("dspf_file_missing", "`.option sim_dspf` names " + name_ +
                                     ", which cannot be read (looked for " + ticked(file_.path) +
                                     "): its parasitics are not given");
        return false;
    case BackAnnotated::Status::ScopeUnknown:
        add("dspf_scope_unknown",
            "`.option sim_dspf` scope " + ticked(file_.option.scope) +
                " names no subckt and no instance (HSPICE: \"Wrong instance or subckt name\"): "
                "the parasitics of " +
                name_ + " are not given");
        return false;
    case BackAnnotated::Status::ReadFailed:
        add("dspf_read_failed", "`.option sim_dspf` file " + name_ +
                                    " was not read to its end (" + file_.error.text() +
                                    "): its parasitics are not given" +
                                    (file_.error.changed ? "; load the deck again" : ""));
        return false;
    case BackAnnotated::Status::Read: break;
    }
    return true;
}

void BackAnnotatedRows::blocks() {
    for (std::size_t k = 0; k < file_.fits.size(); ++k) {
        const BlockFit& fit = file_.fits[k];
        const string& name = file_.blocks[k].name;
        switch (fit.kind) {
        case BlockFit::Kind::Unmatched: no_net_.add([&] { return ticked(name); }); break;
        case BlockFit::Kind::InstanceMissing:
            ++blocks_without_instance_;
            no_instance_.add([&] {
                return ticked(name) + " (" + miss_text(name, file_.misses[fit.miss]) + ")";
            });
            break;
        case BlockFit::Kind::NetMissing:
            no_net_below_.add([&] {
                const dspf::InstanceBelow& below = file_.below[fit.instance];
                return ticked(name) + " (no net " + ticked(string_view(name).substr(fit.net_at)) +
                       " in " + ticked(def_name(below.def)) + " at " + ticked(below.path) + ")";
            });
            break;
        case BlockFit::Kind::Net:
        case BlockFit::Kind::Below: break;
        }
    }
}

void BackAnnotatedRows::records() {
    for (const RecordMiss& r : file_.record_misses) {
        const auto path = [&] {
            return ticked(r.instance) + " of `*|NET " + file_.blocks[r.block].name + "` (" +
                   miss_text(r.instance, r.miss) + letter_hint(r) + ")";
        };
        switch (r.kind) {
        case RecordMiss::Kind::InstanceMissing:
            ++records_without_instance_;
            no_instance_.add(path);
            break;
        case RecordMiss::Kind::DeviceMissing: no_device_.add(path); break;
        case RecordMiss::Kind::PinUnknown:
            no_pin_.add([&] {
                return ticked(r.instance + file_.source.facts.chars.delimiter + r.pin) + " (" +
                       pin_text(r) + ")";
            });
            break;
        }
    }
}

constexpr const char* kNotExpanded =
    "HSPICE does not expand the `*|NET` block that holds such a record (HSPICE: \"netlist missing "
    "instance\"): its net gets none of the R and C of the block, only the total capacitance of its "
    "`*|NET` line as one capacitor";

void BackAnnotatedRows::add_blocks() {
    const string scope = ticked(def_name(file_.target.def));
    if (!no_net_.empty()) {
        add("dspf_net_unmatched",
            to_string(no_net_.count()) + " of the " + to_string(file_.blocks.size()) +
                " `*|NET` blocks of " + name_ + " name no net of " + scope + " (" +
                no_net_.text() + "): they give no parasitics (HSPICE: \"no match for net\")");
    }
    if (!no_instance_.empty()) {
        string what;
        string after = ": they give no parasitics";
        if (blocks_without_instance_ > 0) what = blocks_text(blocks_without_instance_);
        if (records_without_instance_ > 0) {
            what += (what.empty() ? "" : " and ") + records_text(records_without_instance_);
            after = string(blocks_without_instance_ > 0 ? ": the blocks give no parasitics, and "
                                                        : ": ") +
                    kNotExpanded;
        }
        add("dspf_path_instance_missing",
            what + " of " + name_ + " " + plural(no_instance_.count(), "names", "name") +
                " a path through an instance that " + scope + " does not have below it: " +
                no_instance_.text() + after);
    }
    if (!no_net_below_.empty()) {
        const std::size_t n = no_net_below_.count();
        add("dspf_path_net_missing",
            blocks_text(n) + " of " + name_ + " " + plural(n, "names", "name") +
                " a net that the instance at the end of the path does not have: " +
                no_net_below_.text() + ": they give no parasitics");
    }
}

void BackAnnotatedRows::add_records() {
    if (!no_device_.empty()) {
        const std::size_t n = no_device_.count();
        add("dspf_device_missing",
            records_text(n) + " of " + name_ + " " + plural(n, "names", "name") +
                " an element that is not in the instance of the path: " + no_device_.text() +
                ": " + kNotExpanded);
    }
    if (!no_pin_.empty()) {
        const std::size_t n = no_pin_.count();
        add("dspf_pin_unknown",
            records_text(n) + " of " + name_ + " " + plural(n, "names", "name") +
                " a pin that is no terminal of the element (HSPICE's default terminal names of "
                "`.option BA_TERMINAL`, or a port of an `X` line): " +
                no_pin_.text() +
                ": the pins are not matched. HSPICE expands the net all the same, with no "
                "message");
    }
}

void BackAnnotatedRows::add_large_blocks() {
    Names large;
    for (const dspf::DspfNet& net : file_.blocks) {
        if (net.unchecked) large.add([&] { return ticked(net.name); });
    }
    if (large.empty()) return;
    add("dspf_block_too_large",
        blocks_text(large.count()) + " of " + name_ + " " + plural(large.count(), "is", "are") +
            over_limit() + large.text() +
            "): their R and C lines were counted as parasitics without checking that they "
            "connect to the net");
}

// HSPICE does not read `MXB0/XI0/MN1` as `XB0/XI0/MN1` (kit `dspf_hier`,
// `hier_device_letter`): the row says what it would name.
string BackAnnotatedRows::letter_hint(const RecordMiss& r) {
    const string& divider = file_.source.facts.chars.divider;
    const std::size_t first = r.instance.find(divider);
    if (r.miss.start != 0 || first == string::npos || first < 2) return "";
    const string read = r.instance.substr(1);
    const dspf::Target& target = file_.target;
    string path = target.kind == dspf::Target::Kind::Instance ? target.path : "";
    for (std::size_t from = 0; from <= read.size();) {
        std::size_t cut = read.find(divider, from);
        if (cut == string::npos) cut = read.size();
        path += (path.empty() ? "" : ".") + ascii_lower(read.substr(from, cut - from));
        from = cut + divider.size();
    }
    const SubcktDef* root =
        target.kind == dspf::Target::Kind::Def ? target.def : session_.root();
    FoundPath found;
    PathError error;
    if (!paths_.find(root, path, PathWant::Element, found, error) || found.element == nullptr) {
        return "";
    }
    return ", and HSPICE does not read the path without its letter as " + ticked(read);
}

void add_included(const dspf::IncludedFile& file, std::vector<Diag>& rows) {
    const dspf::IncludedRead& read = *file.read;
    const auto add = [&](const char* code, string message, std::uint32_t line) {
        rows.push_back(Diag{DiagLevel::Warning, code, std::move(message), true,
                            Loc{file.file->path, line}});
    };
    if (const std::size_t n = read.stray.count) {
        add("dspf_device_in_block",
            counted(n, "R or C line", "R or C lines") + " after a `*|NET` block of this DSPF " +
                plural(n, "does", "do") + " not connect to the nodes of the block: " +
                plural(n, "it is", "they are") + " read as " + plural(n, "a device", "devices") +
                " of the netlist, not as parasitics (an instance section with no "
                "`* Instance Section` line before it)",
            read.stray.first_line);
    }
    Names large;
    std::uint32_t first_line = 0;
    for (const dspf::IncludedBlock& block : read.blocks) {
        if (!block.net.unchecked) continue;
        if (large.empty()) first_line = block.net.at.line;
        large.add([&] { return ticked(block.net.name); });
    }
    if (const std::size_t n = large.count()) {
        add("dspf_block_too_large",
            blocks_text(n) + " of this DSPF " + plural(n, "is", "are") + over_limit() +
                large.text() + "): " + plural(n, "its", "their") +
                " R and C lines were counted as parasitics without checking that they connect to "
                "the net",
            first_line);
    }
}

} // namespace

std::vector<Diag> dspf_diagnostics(const Session& session) {
    std::vector<Diag> rows;
    // Not the top level of the session: a level keeps the values that it computes, and another
    // thread can ask for one at this time
    const TopLevel top = top_level(session.netlist());
    PathFinder paths(session.netlist(), top);
    session.with_dspf([&](dspf::DspfFiles& files) {
        for (const dspf::IncludedFile& file : files.included_files()) add_included(file, rows);
        for (const BackAnnotated& file : files.back_annotated()) {
            BackAnnotatedRows(session, paths, file, rows).add_all();
        }
    });
    return rows;
}

} // namespace spice::query
