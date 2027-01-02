#include "view/results.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

#include "elab/circuit_names.h"
#include "text/chars.h"
#include "view/result_files.h"

namespace spice::view {

using namespace query;
using std::size_t;
using std::string;
using std::string_view;
using std::uint64_t;

// --------------------------------------------------------------------- the text

namespace {

bool has(string_view text, string_view part) { return text.find(part) != string_view::npos; }

string_view trimmed(string_view text) {
    const size_t from = std::min(text.find_first_not_of(" \t"), text.size());
    text.remove_prefix(from);
    return text.substr(0, text.find_last_not_of(" \t") + 1);
}

// The next word from `at` on, which goes behind it; empty at the end
string_view next_word(string_view text, size_t& at) {
    const size_t from = std::min(text.find_first_not_of(" \t", at), text.size());
    at = std::min(text.find_first_of(" \t", from), text.size());
    return text.substr(from, at - from);
}

// `12.3456u`, `-1.0000`, `9.107e-20`, `0.`; NaN: it is no number
double number(string_view word) {
    char text[40];
    if (word.empty() || word.size() >= sizeof text ||
        !(is_ascii_digit(word[0]) ||
          (word.size() > 1 && string_view("+-.").find(word[0]) != string_view::npos))) {
        return NAN;
    }
    *std::copy(word.begin(), word.end(), text) = 0;
    char* end = nullptr;
    const double x = std::strtod(text, &end);
    if (end == text) return NAN;
    if (*end == 0) return x;
    static constexpr string_view kUnits = "afpnumkxgt";
    static constexpr double kFactors[] = {1e-18, 1e-15, 1e-12, 1e-9, 1e-6,
                                          1e-3,  1e3,   1e6,   1e9,  1e12};
    const size_t unit = kUnits.find(ascii_lower(*end));
    return unit == string_view::npos || end[1] != 0 ? NAN : x * kFactors[unit];
}

// Calls `f(line, its place)` with the lines of a part of a file. False: the file cannot be read
template <class F>
bool for_each_line(const string& path, uint64_t from, uint64_t to, F f) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) return false;
    std::vector<char> buffer(size_t{1} << 20);
    string rest; // the start of a line that goes on in the next part
    uint64_t at = from;
    bool is_good = fseeko(file, static_cast<off_t>(from), SEEK_SET) == 0;
    auto line = [&](string_view text, uint64_t place) {
        if (!text.empty() && text.back() == '\r') text.remove_suffix(1);
        if (text.find('\0') == string_view::npos) return f(text, place);
        string clean(text);
        clean.erase(std::remove(clean.begin(), clean.end(), '\0'), clean.end());
        f(string_view(clean), place);
    };
    while (is_good && at < to) {
        const size_t size =
            std::fread(buffer.data(), 1,
                       static_cast<size_t>(std::min<uint64_t>(buffer.size(), to - at)), file);
        if (size == 0) break;
        const string_view part(buffer.data(), size);
        size_t start = 0;
        for (size_t end; (end = part.find('\n', start)) != string_view::npos; start = end + 1) {
            if (rest.empty()) {
                line(part.substr(start, end - start), at + start);
            } else {
                const uint64_t place = at + start - rest.size();
                rest.append(part.substr(start, end - start));
                line(rest, place);
                rest.clear();
            }
        }
        if (rest.size() < buffer.size()) {
            rest.append(part.substr(start)); // (a file without lines is no listing)
        }
        at += size;
    }
    if (is_good && !rest.empty()) line(rest, at - rest.size());
    is_good = is_good && std::ferror(file) == 0;
    std::fclose(file);
    return is_good;
}

// ` +0:in      = 500.0000m 0:out     =  10.7581m`: calls `f(circuit, name, value)` with each node.
// False: another line. (The sign comes after 8 places for the name, which can hold one itself)
template <class F>
bool for_each_node(string_view line, F f) {
    size_t at = line.find_first_not_of(' ');
    if (at == string_view::npos || line[at] != '+') return false;
    bool has_one = false;
    for (++at; (at = line.find_first_not_of(' ', at)) != string_view::npos;) {
        const size_t colon = line.find_first_not_of("0123456789", at);
        if (colon == at || colon == string_view::npos || line[colon] != ':') break;
        const string_view circuit = line.substr(at, colon - at);
        size_t sign =
            colon + 9 < line.size() && line[colon + 9] == '=' ? colon + 9 : line.find('=', colon);
        double x = NAN;
        for (; sign != string_view::npos; sign = line.find('=', sign + 1)) {
            at = sign + 1;
            x = number(next_word(line, at));
            if (!std::isnan(x)) break;
        }
        const string_view name = sign == string_view::npos
                                     ? string_view()
                                     : trimmed(line.substr(colon + 1, sign - colon - 1));
        if (name.empty()) break;
        f(circuit, name, x);
        has_one = true;
    }
    return has_one;
}

std::uint32_t number_of_circuit(string_view digits) {
    std::uint32_t n = 0;
    if (digits.empty() || digits.size() > 9) return Results::kNone;
    for (char c : digits) {
        if (!is_ascii_digit(c)) return Results::kNone;
        n = n * 10 + static_cast<std::uint32_t>(c - '0');
    }
    return n;
}

// `*** parameter k =    1.000E+00 ***` as `k = 1`, `*** monte carlo  index = 2 ***` as `Monte Carlo
// 2`
string sweep_text(string_view line) {
    std::vector<string_view> words;
    for (size_t at = 0;;) {
        const string_view word = next_word(line, at);
        if (word.empty()) break;
        words.push_back(word);
    }
    const auto sign = std::find(words.rbegin(), words.rend(), "=");
    if (words.size() < 3 || sign == words.rend() || sign == words.rbegin()) return "";
    const string kind = ascii_lower(words[0]), last(*(sign - 1)),
                 name(sign + 1 == words.rend() ? "" : *(sign + 1));
    const double x = number(last);
    char value[32];
    std::snprintf(value, sizeof value, "%.6g", x);
    const string text = std::isnan(x) ? last : value;
    if (kind == "temperature" || ascii_lower(name) == "temperature") {
        return ""; // (the heading has it)
    }
    if (kind == "monte") return "Monte Carlo " + text;
    if (kind == "data" && words.size() > 3) return string(words[3]) + " " + text;
    if (kind == "parameter" || kind == "source") {
        return (has(name, ":") ? name.substr(name.find(':') + 1) : name) + " = " + text;
    }
    return "";
}

} // namespace

// Goes through the listing once, and notes where the points are
class Results::Index {
  public:
    explicit Index(Results& to) : to_(to) {}

    void line(string_view text, uint64_t at) {
        const size_t first = text.find_first_not_of(" \t");
        const bool is_title = is_title_;
        is_title_ = false;
        if (first == string_view::npos) return;
        if (want_ != Want::Nothing && directory(text)) return;
        text.remove_prefix(first);
        if (text.size() > 1 && text[0] == '1' && text[1] == '*') {
            text.remove_prefix(1); // (a new page)
        }
        const size_t stars = std::min(text.find_first_not_of('*'), text.size());
        if (is_title && !(stars >= 5 && has(text, " temp="))) {
            title_ = string(trimmed(text.substr(0, 200)));
            return;
        }
        if (stars >= 5) return heading(text.substr(stars), at);
        if (stars == 4) {
            if (is_open_) to_.points_.back().has_devices = true;
            return;
        }
        if (stars == 3 && text.size() > 6 &&
            text.substr(text.find_last_not_of(" \t") - 2, 3) == "***") {
            string sweep = sweep_text(text.substr(3, text.find_last_not_of(" \t") - 5));
            if (has(text, "=")) close(at), next_.sweep = std::move(sweep), is_sweep_new_ = true;
            return;
        }
        if (stars != 0) return;
        is_sweep_new_ = false;
        if (text[0] == '+') {
            if (!is_open_ && for_each_node(text, [](string_view, string_view, double) {})) {
                start(at);
            }
        } else if (text[0] == '#') {
            if (text.substr(0, 7) == "# nodes") end_of_run(at);
        } else if (has(text, "circuitname") && has(text, "multiplier")) {
            begin_run();
            names_ = {};
            want_ = Want::Number;
        }
    }

    void end(uint64_t at) {
        close(at);
        keep_directory();
    }

  private:
    // The instances: number, path, cell and multiplier. A word that is too long for its column puts
    // the next one on a new line
    enum class Want { Nothing, Number, Path, Cell, Times };
    bool directory(string_view text) {
        for (size_t at = 0;;) {
            const string_view word = next_word(text, at);
            if (word.empty()) return true;
            if (word[0] == '*' ||
                (want_ == Want::Number && number_of_circuit(word) != names_.paths.size() + 1)) {
                if (word == "0" && names_.paths.empty()) return true; // `0 main circuit`
                keep_directory();
                return false;
            }
            if (want_ == Want::Path) {
                if (word == ".") names_.is_confused = true;
                names_.paths.push_back(
                    ascii_lower(word.substr(0, word.size() - (word.back() == '.' ? 1 : 0))));
            }
            if (want_ == Want::Cell) names_.cells.push_back(ascii_lower(word));
            want_ = want_ == Want::Number ? Want::Path
                    : want_ == Want::Path ? Want::Cell
                    : want_ == Want::Cell ? Want::Times
                                          : Want::Number;
        }
    }
    void keep_directory() {
        if (want_ == Want::Nothing) return;
        want_ = Want::Nothing;
        names_.cells.resize(names_.paths.size());
        if (to_.directories_.empty() || to_.directories_.back().paths != names_.paths ||
            to_.directories_.back().cells != names_.cells) {
            to_.directories_.push_back(std::move(names_));
        }
    }

    void heading(string_view text, uint64_t at) {
        if (has(text, "operating point status")) {
            close(at);
            size_t place = text.find("time is");
            if (place == string_view::npos) return;
            place += 7;
            const double time = number(next_word(text, place));
            next_.time = std::isnan(time) ? 0 : time;
        } else if (has(text, "job concluded") || has(text, "job aborted")) {
            end_of_run(at);
        } else if (size_t place = text.find(" temp="); place != string_view::npos) {
            close(at);
            place += 6;
            next_.temperature = number(next_word(text, place));
            next_.time = 0;
            if (!is_sweep_new_) next_.sweep.clear();
        } else {
            is_title_ = trimmed(text).empty();
        }
    }

    void begin_run() {
        if (is_run_over_) ++run_;
        is_run_over_ = false;
    }
    void end_of_run(uint64_t at) {
        close(at);
        is_run_over_ = !to_.points_.empty() || !to_.directories_.empty() || is_run_over_;
        next_.sweep.clear();
    }
    void start(uint64_t at) {
        begin_run();
        next_.from = at;
        next_.run = run_;
        next_.directory = to_.directories_.size();
        next_.title = title_;
        to_.points_.push_back(next_);
        is_open_ = true;
    }
    void close(uint64_t at) {
        if (is_open_) to_.points_.back().to = at;
        is_open_ = false;
    }

    Results& to_;
    Point next_; // what the headings say of the next one
    bool is_open_ = false, is_run_over_ = false, is_title_ = false, is_sweep_new_ = false;
    unsigned run_ = 1;
    string title_;
    Want want_ = Want::Nothing;
    Directory names_;
};

bool Results::read(const string& file, string& fault) {
    points_.clear();
    directories_.clear();
    circuits_.clear();
    file_ = file;
    std::error_code failed;
    file_size_ = std::filesystem::file_size(file, failed);
    if (!failed) file_time_ = std::filesystem::last_write_time(file, failed);
    Index index(*this);
    if (failed || !for_each_line(file, 0, file_size_,
                                 [&](string_view line, uint64_t at) { index.line(line, at); })) {
        return fault = "The file cannot be read.", false;
    }
    index.end(file_size_);
    if (points_.empty()) return fault = "The file has no operating point.", false;
    const auto first = std::find_if(points_.begin(), points_.end(),
                                    [](const Point& point) { return point.has_devices; });
    if (!open(first == points_.end() ? 0 : static_cast<size_t>(first - points_.begin()), fault)) {
        return false;
    }
    return fits() || (fault = "The listing is of another circuit.", false);
}

// Some names are in every netlist (`vdd`, `x1`), and a netlist can be changed after its simulation.
// Of a netlist of definitions, only its cells count: the rest of the listing is the test bench
bool Results::fits() const {
    const size_t found = placed_ + found_nodes_, lost = unplaced_ + lost_nodes_;
    return found > 0 && (in_.session_.root_kind() == RootKind::None || 5 * found >= found + lost);
}

bool Results::open(size_t point, string& fault) {
    std::error_code failed;
    if (std::filesystem::file_size(file_, failed) != file_size_ || failed ||
        std::filesystem::last_write_time(file_, failed) != file_time_) {
        return fault = "The file was changed.", false;
    }
    if (point >= points_.size()) {
        return fault = "The listing does not have this operating point.", false;
    }
    open_ = point;
    if (!parse(points_[point])) return fault = "The file cannot be read.", false;
    place_circuits();
    place_nets();
    return true;
}

// Reads the nodes and the tables of one point
bool Results::parse(const Point& point) {
    nodes_.clear();
    elements_.clear();
    blocks_.clear();
    power_ = NAN;
    string kind;
    bool is_in_block = false;
    std::vector<size_t> columns; // where the names of the elements start
    std::vector<string_view> values;
    const size_t circuits =
        point.directory == 0 ? 1 : directories_[point.directory - 1].paths.size() + 1;

    auto take_names = [&](string_view text, size_t at) {
        is_in_block = false;
        Block block;
        block.kind = kind;
        block.first = static_cast<std::uint32_t>(elements_.size());
        columns.clear();
        for (;;) {
            const string_view word = next_word(text, at);
            if (word.empty()) break;
            const size_t colon = std::min(word.find(':'), word.size());
            const Number circuit = number_of_circuit(word.substr(0, colon));
            columns.push_back(at - word.size());
            elements_.push_back({circuit < circuits ? circuit : kNone,
                                 static_cast<std::uint32_t>(blocks_.size()),
                                 ascii_lower(word.substr(std::min(colon + 1, word.size())))});
            ++block.count;
        }
        if (block.count == 0) return;
        blocks_.push_back(std::move(block));
        is_in_block = true;
    };
    // The words of a row, each in the column of its element. (A value can be missing, and the label
    // can have a blank: `r value`)
    auto take_row = [&](string_view text) {
        const size_t n = columns.size();
        string label;
        values.clear();
        std::vector<size_t> ends;
        for (size_t at = 0;;) {
            const string_view word = next_word(text, at);
            if (word.empty()) break;
            if (at <= columns[0]) {
                label += (label.empty() ? "" : " ") + string(word);
            } else {
                values.push_back(word), ends.push_back(at);
            }
        }
        if (values.size() == n || values.empty()) return label;
        std::vector<string_view> placed(n);
        for (size_t k = 0; k < values.size(); ++k) {
            const auto after = std::upper_bound(columns.begin(), columns.end(), ends[k] - 1);
            string_view& place = placed[static_cast<size_t>(after - columns.begin()) - 1];
            if (!place.empty()) return string(); // (two values in one column: the row is damaged)
            place = values[k];
        }
        values = placed;
        return label;
    };

    const bool is_good =
        for_each_line(file_, point.from, point.to, [&](string_view text, uint64_t) {
            const auto add = [&](string_view circuit, string_view name, double x) {
                const Number n = number_of_circuit(circuit);
                if (n < circuits) nodes_.push_back({n, ascii_lower(name), x});
            };
            if (for_each_node(text, add)) return;
            size_t at = 0;
            const string_view word = next_word(text, at);
            if (word.empty()) return;
            if (word[0] == '*') {
                is_in_block = false;
                kind = word == "****" ? ascii_lower(trimmed(text.substr(at))) : "";
            } else if (word == "total" && has(text, "power dissipation=")) {
                at = text.find('=') + 1;
                power_ = number(next_word(text, at));
            } else if (kind.empty()) {
                return;
            } else if (word == "subckt") {
                is_in_block = false;
            } else if (word == "element") {
                take_names(text, at);
            } else if (is_in_block && word != "model") {
                const string label = take_row(text);
                Block& block = blocks_.back();
                if (label.empty() || values.size() != block.count) return;
                if (label == "region") {
                    block.regions.assign(values.begin(), values.end());
                    return;
                }
                block.labels.push_back(label);
                for (string_view value : values) block.values.push_back(number(value));
            }
        });

    std::stable_sort(nodes_.begin(), nodes_.end(),
                     [](const Node& a, const Node& b) { return a.circuit < b.circuit; });
    node_letters_ = element_letters_ = 8;
    first_node_.assign(circuits + 1, 0);
    first_element_.assign(circuits + 1, 0);
    for (const Node& node : nodes_) {
        node_letters_ = std::max(node_letters_, node.name.size());
        ++first_node_[node.circuit + 1];
    }
    for (const Element& element : elements_) {
        element_letters_ = std::max(element_letters_, element.name.size());
        if (element.circuit != kNone) ++first_element_[element.circuit + 1];
    }
    for (size_t k = 0; k < circuits; ++k) {
        first_node_[k + 1] += first_node_[k], first_element_[k + 1] += first_element_[k];
    }
    by_circuit_.assign(first_element_.back(), 0);
    std::vector<size_t> next = first_element_;
    for (size_t k = 0; k < elements_.size(); ++k) {
        if (elements_[k].circuit != kNone) {
            by_circuit_[next[elements_[k].circuit]++] = static_cast<std::uint32_t>(k);
        }
    }
    return is_good;
}

// ------------------------------------------------------- its places in the netlist

const Results::Names& Results::names_of(const Cell& cell) {
    const auto [place, is_new] = names_.emplace(&cell, Names{});
    Names& names = place->second;
    if (!is_new) return names;
    for (size_t k = 0; k < cell.nodes.size(); ++k) {
        names.nets[name_key(cell.nodes[k]).substr(0, node_letters_)].push_back(
            static_cast<std::uint32_t>(k));
    }
    for_each_list(cell, [&](const auto& list) {
        for (const auto& device : list) {
            const auto part = static_cast<std::uint32_t>(names.lines.size());
            names.lines.push_back(device.line);
            if (device.line->kind() != RecordKind::SubcktCall) {
                names.parts[name_key(device.name()).substr(0, element_letters_)].push_back(part);
            }
        }
    });
    names.devices = names.lines.size();
    for (const Call& call : cell.calls) names.lines.push_back(call.line);
    return names;
}

Results::Number Results::child(Number circuit, string_view name) const {
    const auto one =
        numbers_.find((paths_[circuit].empty() ? "" : paths_[circuit] + ".") + name_key(name));
    return one == numbers_.end() ? kNone : one->second;
}

void Results::place_circuits() {
    names_.clear();
    numbers_.clear();
    tops_.clear();
    twins_.clear();
    placed_ = unplaced_ = silent_ = 0;
    static const Directory kEmpty;
    const size_t which = points_[open_].directory;
    const Directory& names = which == 0 ? kEmpty : directories_[which - 1];
    paths_.assign(1, "");
    numbers_.emplace("", 0);
    for (const string& path : names.paths) {
        if (!names.is_confused) numbers_.emplace(path, static_cast<Number>(paths_.size()));
        paths_.push_back(path);
    }
    const size_t count = paths_.size();
    circuits_.assign(count, {});
    inside_.assign(count, {});
    if (in_.session_.root_kind() != RootKind::None) {
        circuits_[0].cell = circuit_.root().cell;
    } else {
        for (CellId top : in_.tops_) {
            const string name = ascii_lower(in_.name_of(circuit_.cells[top]));
            const auto one = std::find(names.cells.begin(), names.cells.end(), name);
            if (one == names.cells.end() || names.is_confused) continue;
            const size_t n = static_cast<size_t>(one - names.cells.begin()) + 1;
            circuits_[n].cell = &circuit_.cells[top];
            tops_.emplace_back(paths_[n], top);
        }
    }
    // the netlist does not have it, but the instance that it would be in
    std::vector<bool> is_foreign(count);
    for (Number k = 1; k < count && !names.is_confused; ++k) {
        // (a name can hold a `.`: the longest one that is an instance, and has it, counts)
        const string& path = paths_[k];
        for (size_t end = path.size(); end != string::npos;) {
            end = end == 0 ? string::npos : path.rfind('.', end - 1);
            const auto above = numbers_.find(end == string::npos ? string() : path.substr(0, end));
            if (above == numbers_.end() || above->second >= k) continue;
            const Number parent = above->second;
            if (circuits_[k].parent == kNone) circuits_[k].parent = parent;
            const Cell* cell = circuits_[parent].cell;
            if (cell == nullptr || circuits_[k].cell != nullptr) break;
            const string_view name = string_view(path).substr(end == string::npos ? 0 : end + 1);
            const std::uint32_t call =
                in_.names_.calls(in_.id_of(*cell)).find(name, [&](std::uint32_t n) {
                    return cell->calls[n].name();
                });
            if (call != NameTable::kNone) {
                circuits_[k].parent = parent;
                circuits_[k].call = &cell->calls[call];
                circuits_[k].cell = &circuit_.cells[cell->calls[call].cell];
                break;
            }
            // (an instance of a cell that the netlist does not have is no surprise)
            is_foreign[k] =
                std::none_of(cell->black_boxes.begin(), cell->black_boxes.end(),
                             [&](const BlackBox& box) { return same_name(box.name(), name); });
            if (!is_foreign[k]) break;
        }
        if (circuits_[k].parent != kNone) inside_[circuits_[k].parent].push_back(k);
    }

    size_t nets = 0, parts = 0;
    for (Instance& one : circuits_) {
        one.net = nets;
        one.part = parts;
        if (one.cell == nullptr) continue;
        nets += one.cell->nodes.size();
        parts += names_of(*one.cell).lines.size();
    }
    shared_ = nets;
    ports_.clear();
    for (const auto& [path, top] : tops_) {
        const Instance& at = circuits_[numbers_.at(path)];
        for (NodeId node : in_.port_nodes(*at.cell)) {
            if (node != kNoId && node >= circuit_.shared_nodes.size()) {
                ports_.insert(at.net + node - circuit_.shared_nodes.size());
            }
        }
    }
    volts_.assign(nets + circuit_.shared_nodes.size(), NAN);
    volts_[shared_ + kGround] = 0;
    parts_.assign(parts, {});
    for (Number k = 0; k < count; ++k) {
        if (circuits_[k].cell != nullptr) {
            place_elements(k);
        } else if (is_foreign[k]) {
            unplaced_ += first_element_[k + 1] - first_element_[k];
        }
    }
    for (Number k = 0; k < count; ++k) {
        if (circuits_[k].cell != nullptr) place_devices_of_pdk(k);
    }
    for (Number k = 0; k < count; ++k) {
        if (circuits_[k].cell != nullptr) find_twins(k);
    }
    if (!points_[open_].has_devices) {
        silent_ = 0; // (a `.tran` without an `.op` prints the nets alone)
    }
    sum_currents();
}

// The elements of the tables that are devices of a cell. Those that have one name there come as in
// the netlist
void Results::place_elements(Number circuit) {
    std::unordered_map<string_view, std::vector<std::uint32_t>> printed;
    for (size_t k = first_element_[circuit]; k < first_element_[circuit + 1]; ++k) {
        printed[elements_[by_circuit_[k]].name].push_back(by_circuit_[k]);
    }
    const Instance& at = circuits_[circuit];
    size_t used = 0;
    for (const auto& [name, parts] : names_of(*at.cell).parts) {
        const auto one = printed.find(name);
        const char kind = name[0];
        if (one == printed.end()) {
            if (kind == 'm' || kind == 'q' || kind == 'j') silent_ += parts.size();
            continue;
        }
        const std::vector<std::uint32_t>& elements = one->second;
        used += elements.size();
        const string& table = blocks_[elements_[elements.front()].block].kind;
        const bool is_sure = elements.size() == parts.size() &&
                             std::all_of(elements.begin(), elements.end(), [&](std::uint32_t k) {
                                 return blocks_[elements_[k].block].kind == table;
                             });
        if (!is_sure) {
            silent_ += parts.size();
            continue;
        }
        placed_ += parts.size();
        for (size_t k = 0; k < parts.size(); ++k) parts_[at.part + parts[k]].element = elements[k];
    }
    unplaced_ += first_element_[circuit + 1] - first_element_[circuit] - used;
}

// The nets at the pins of a part: two ports of a cell can be one net
std::vector<Results::Pin> Results::pins_of(Number circuit, const std::vector<NodeId>& nodes) const {
    std::vector<Pin> pins;
    for (NodeId node : nodes) {
        const size_t net = net_of(circuit, node);
        pins.emplace_back(net, net == kNoNet ? node : 0);
    }
    return pins;
}

// Of a netlist of definitions: the test bench that is not known can connect two pins of a top cell
// to one net
bool Results::can_be_one(const std::vector<Pin>& one, const std::vector<Pin>& other) const {
    if (one.size() != other.size()) return false;
    for (size_t k = 0; k < one.size(); ++k) {
        if (one[k] == other[k]) continue;
        auto is_port = [&](const Pin& pin) { return ports_.count(pin.first) != 0; };
        auto is_shared = [&](const Pin& pin) {
            return pin.first != kNoNet && pin.first >= shared_;
        };
        if (!(is_port(one[k]) && (is_port(other[k]) || is_shared(other[k]))) &&
            !(is_port(other[k]) && is_shared(one[k]))) {
            return false;
        }
    }
    return true;
}

// The only element of a kind in an instance and in all below it
std::uint32_t Results::only_element(Number circuit, string_view kind) const {
    std::uint32_t found = kNone;
    std::vector<Number> rest{circuit};
    while (!rest.empty()) {
        const Number at = rest.back();
        rest.pop_back();
        for (size_t k = first_element_[at]; k < first_element_[at + 1]; ++k) {
            if (blocks_[elements_[by_circuit_[k]].block].kind != kind) continue;
            if (found != kNone) return kNone;
            found = by_circuit_[k];
        }
        rest.insert(rest.end(), inside_[at].begin(), inside_[at].end());
    }
    return found;
}

// `X1 d g s b nch_mac` is a device: it has the values of the only transistor in it. Of several ones
// of the same cell on the same nets the simulator makes one, and prints the sum of their currents
// for the first
void Results::place_devices_of_pdk(Number circuit) {
    const Instance& at = circuits_[circuit];
    const Cell& cell = *at.cell;
    const size_t devices = names_of(cell).devices;
    struct Device {
        size_t part;
        CellId cell;
        ModelId model;
        std::vector<Pin> pins;
        double m;
        std::vector<std::pair<string_view, double>> params;
    };
    std::vector<Device> silent, printed;
    auto place = [&](size_t part, string_view name, string_view kind, CellId callee, ModelId model,
                     const std::vector<NodeId>& nodes, double m, const std::vector<Param>* params) {
        const string_view table = is_transistor(kind)              ? "mosfets"
                                  : kind == "npn" || kind == "pnp" ? "bipolar junction transistors"
                                  : kind == "diode"                ? "diodes"
                                  : kind == "resistor"             ? "resistors"
                                                                   : "";
        if (table.empty()) return;
        const Number inside = child(circuit, name);
        const std::uint32_t element = inside == kNone ? kNone : only_element(inside, table);
        Device one{part, callee, model, pins_of(circuit, nodes), m, {}};
        if (params != nullptr) {
            for (const Param& p : *params) one.params.emplace_back(p.name, p.value);
        }
        if (element != kNone) parts_[at.part + part].element = element, ++placed_;
        (element == kNone ? silent : printed).push_back(std::move(one));
    };
    size_t part = devices - cell.black_boxes.size();
    for (const BlackBox& box : cell.black_boxes) {
        place(part, box.name(), in_.devices_.kind_of(box), 0, box.model, box.nodes, box.m,
              &box.params);
        ++part;
    }
    for (const Call& call : cell.calls) {
        place(part, call.name(), in_.devices_.kind_of(call), call.cell, kNoId, call.nodes, call.m,
              nullptr);
        ++part;
    }
    if (silent.empty()) return;
    // the silent ones that each has the current of
    std::vector<std::vector<const Device*>> merged(printed.size());
    for (const Device& one : silent) {
        for (const bool is_sure : {true, false}) {
            size_t found = printed.size(), count = 0;
            for (size_t k = 0; k < printed.size(); ++k) {
                const Device& other = printed[k];
                if (one.cell != other.cell || one.model != other.model ||
                    one.params != other.params ||
                    !(is_sure ? one.pins == other.pins : can_be_one(one.pins, other.pins))) {
                    continue;
                }
                found = k;
                ++count;
            }
            if (count == 1) merged[found].push_back(&one);
            if (count != 0) break;
        }
    }
    for (size_t k = 0; k < printed.size(); ++k) {
        const Device& one = printed[k];
        double sum = one.m;
        std::vector<const Device*> all{&one};
        for (const Device* other : merged[k]) all.push_back(other), sum += other->m;
        if (all.size() == 1 || !(sum > 0)) continue;
        const std::uint32_t element = parts_[at.part + one.part].element;
        for (const Device* other : all) parts_[at.part + other->part] = {element, other->m / sum};
        placed_ += all.size() - 1;
    }
    for (const Device& one : silent) silent_ += parts_[at.part + one.part].element == kNone;
}

// Blocks that are the same on the same nets are one in the listing as well
void Results::find_twins(Number circuit) {
    const Cell& cell = *circuits_[circuit].cell;
    if (cell.calls.size() < 2) return;
    struct Group {
        CellId cell;
        std::vector<Pin> pins;
        double m;
        std::vector<Number> all, with_elements, with_nodes;
    };
    std::map<std::pair<CellId, std::vector<Pin>>, std::vector<const Call*>> same;
    for (const Call& call : cell.calls) {
        same[{call.cell, pins_of(circuit, call.nodes)}].push_back(&call);
    }
    auto has_some =
        [&](Number at,
            const std::vector<size_t>& first) { // elements or nodes in it or in what is below it
            std::vector<Number> rest{at};
            while (!rest.empty()) {
                const Number one = rest.back();
                rest.pop_back();
                if (first[one] != first[one + 1]) return true;
                rest.insert(rest.end(), inside_[one].begin(), inside_[one].end());
            }
            return false;
        };
    const bool is_open = in_.session_.root_kind() == RootKind::None;
    std::vector<Group> groups;
    for (const auto& [key, calls] : same) {
        if (calls.size() < 2 && !is_open) continue;
        Group group{key.first, key.second, 0, {}, {}, {}};
        for (const Call* call : calls) {
            const Number one = child(circuit, call->name());
            group.m += call->m;
            if (one != kNone) group.all.push_back(one);
        }
        if (group.all.size() != calls.size()) continue;
        for (Number one : group.all) {
            if (has_some(one, first_element_)) group.with_elements.push_back(one);
            if (has_some(one, first_node_)) group.with_nodes.push_back(one);
        }
        groups.push_back(std::move(group));
    }
    if (is_open) { // what the test bench connects to one net
        for (Group& one : groups) {
            if (!one.with_elements.empty()) continue;
            Group* found = nullptr;
            size_t count = 0;
            for (Group& other : groups) {
                if (other.cell == one.cell && !other.with_elements.empty() &&
                    can_be_one(one.pins, other.pins)) {
                    found = &other, ++count;
                }
            }
            if (count != 1 || found->with_elements.size() != 1) continue;
            found->m += one.m;
            found->all.insert(found->all.end(), one.all.begin(), one.all.end());
            one.all.clear();
        }
    }
    for (const Group& group : groups) {
        const std::vector<Number>& printed =
            group.with_elements.empty() ? group.with_nodes : group.with_elements;
        if (group.all.size() < 2 || printed.size() != 1) continue;
        for (Number one : group.all) twins_[one] = {printed[0], group.m};
    }
}

// HSPICE prints the current of an inductor as 0, whatever flows there
bool Results::is_blank(std::uint32_t element) const {
    return blocks_[elements_[element].block].kind == "inductors" &&
           value_of(element, "current") == 0;
}

bool Results::currents_of(std::uint32_t element, std::vector<double>& into) const {
    const string& kind = blocks_[elements_[element].block].kind;
    auto small = [&](string_view label) { // (a leakage that the model may not have)
        const double x = value_of(element, label);
        return std::isnan(x) ? 0 : x;
    };
    if (kind == "mosfets") {
        const double id = value_of(element, "id"), ibs = small("ibs"), ibd = small("ibd");
        into = {id - ibd, 0, -id - ibs, ibs + ibd};
    } else if (kind == "jfets") {
        const double id = value_of(element, "ids"), igs = small("igs"), igd = small("igd");
        into = {id - igd, igs + igd, -id - igs};
    } else if (kind == "bipolar junction transistors") {
        const double ic = value_of(element, "ic"), ib = value_of(element, "ib");
        into = {ic, ib, -ic - ib};
    } else {
        const double i =
            is_blank(element) ? NAN : value_of(element, kind == "diodes" ? "id" : "current");
        into = {i, -i};
    }
    return !std::isnan(into[0]);
}

// The currents into all instances, from the lowest level upwards (an instance has a higher number
// than the one that it is in)
void Results::sum_currents() {
    const size_t count = circuits_.size(), shared = circuit_.shared_nodes.size();
    flows_.assign(count, {});
    if (!points_[open_].has_devices) return;
    std::vector<bool> is_silent(count); // its currents are in those of its twin
    for (Number k = 1; k < count; ++k) {
        const auto twin = twins_.find(k);
        is_silent[k] = (twin != twins_.end() && twin->second.first != k) ||
                       (circuits_[k].parent != kNone && is_silent[circuits_[k].parent]);
    }
    std::vector<double> into;
    for (Number k = static_cast<Number>(count); k-- > 0;) {
        const Instance& at = circuits_[k];
        if (at.cell == nullptr || is_silent[k]) continue;
        Flow& flow = flows_[k];
        flow.ports.assign(at.cell->ports, 0);
        auto add = [&](NodeId node, double x) {
            if (node == kNoId) return;
            if (node >= shared) {
                if (node - shared < flow.ports.size()) flow.ports[node - shared] += x;
                return;
            }
            const auto one = std::find_if(flow.shared.begin(), flow.shared.end(),
                                          [&](const auto& other) { return other.first == node; });
            if (one == flow.shared.end()) {
                flow.shared.emplace_back(node, x);
            } else {
                one->second += x;
            }
        };
        size_t part = at.part;
        for_each_list(*at.cell, [&](const auto& list) {
            for (const auto& device : list) {
                const Share& share = parts_[part++];
                if (share.element != kNone && currents_of(share.element, into)) {
                    for (size_t n = 0; n < device.nodes.size() && n < into.size(); ++n) {
                        add(device.nodes[n], into[n] * share.of);
                    }
                } else if (const string_view kind = in_.devices_.kind_of(device);
                           kind != "capacitor") {
                    for (NodeId node : device.nodes) add(node, NAN);
                }
            }
        });
        for (const Call& call : at.cell->calls) {
            Number inside = child(k, call.name());
            if (inside == kNone || circuits_[inside].cell == nullptr) {
                for (NodeId node : call.nodes) add(node, NAN);
                continue;
            }
            double share =
                1; // (of several ones that are printed as one, each has its part at its own pins)
            if (const auto twin = twins_.find(inside); twin != twins_.end()) {
                inside = twin->second.first, share = call.m / twin->second.second;
            }
            const Flow& below = flows_[inside];
            for (size_t n = 0; n < below.ports.size() && n < call.nodes.size(); ++n) {
                add(call.nodes[n], below.ports[n] * share);
            }
            for (const auto& [node, x] : below.shared) add(node, x * share);
        }
    }
}

size_t Results::net_of(Number circuit, NodeId node) const {
    if (circuit == kNone || node == kNoId) return kNoNet;
    for (;;) {
        const Instance& at = circuits_[circuit];
        if (node < circuit_.shared_nodes.size()) return shared_ + node;
        size_t k = node - circuit_.shared_nodes.size();
        if (k < at.cell->ports) {
            if (at.call == nullptr) return kNoNet;
            node = at.call->nodes[k];
            circuit = at.parent;
            if (node == kNoId) return kNoNet;
            continue;
        }
        k -= at.cell->ports;
        if (k < at.cell->nodes.size()) return at.net + k;
        FlatNode place = at.cell->inner_nodes[k - at.cell->nodes.size()]; // `V1 Xb.vreg 0 1`: a net
                                                                          // in an instance below
        while (place >= circuits_[circuit].cell->nodes.size()) {
            const Call& call = circuits_[circuit].cell->call_with(place, &Call::first_node);
            circuit = child(circuit, call.name());
            if (circuit == kNone || circuits_[circuit].call != &call) return kNoNet;
            place -= call.first_node;
        }
        return circuits_[circuit].net + static_cast<size_t>(place);
    }
}

// The nodes of the listing that are nets of the cells, by their names. What several nets can be is
// a doubt
void Results::place_nets() {
    doubts_.clear();
    found_nodes_ = lost_nodes_ = 0;
    auto place = [&](const Groups& groups, Number circuit, size_t first) {
        std::unordered_map<string_view, std::vector<double>> printed;
        for (size_t k = first_node_[circuit]; k < first_node_[circuit + 1]; ++k) {
            printed[nodes_[k].name].push_back(nodes_[k].value);
        }
        for (const auto& [name, values] : printed) {
            (groups.count(string(name)) != 0 ? found_nodes_ : lost_nodes_) += values.size();
        }
        for (const auto& [name, nets] : groups) {
            const auto one = printed.find(name);
            if (one == printed.end()) continue;
            const std::vector<double>& values = one->second;
            const bool are_equal =
                std::all_of(values.begin(), values.end(), [&](double x) { return x == values[0]; });
            Doubt doubt;
            for (std::uint32_t net : nets) {
                if (std::isnan(volts_[first + net])) doubt.nets.push_back(first + net);
            }
            if (doubt.nets.empty()) continue;
            if (are_equal && values.size() == nets.size()) {
                for (size_t net : doubt.nets) volts_[net] = values[0];
                continue;
            }
            doubt.values = values;
            doubts_.push_back(std::move(doubt));
        }
    };
    // Those of the top level: its own ones and those of all levels are one list there
    Groups top;
    if (circuits_[0].cell != nullptr) {
        for (const auto& [name, nets] : names_of(*circuits_[0].cell).nets) {
            for (std::uint32_t net : nets) top[name].push_back(net);
        }
    }
    for (size_t k = 1; k < circuit_.shared_nodes.size(); ++k) {
        top[name_key(circuit_.shared_nodes[k]).substr(0, node_letters_)].push_back(
            static_cast<std::uint32_t>(shared_ + k));
    }
    place(top, 0, 0);
    for (Number k = 1; k < circuits_.size(); ++k) {
        if (circuits_[k].cell == nullptr) continue;
        if (circuits_[k].call != nullptr) {
            place(names_of(*circuits_[k].cell).nets, k, circuits_[k].net);
            continue;
        }
        // The top cell of a netlist of definitions: its ports are nets of the test bench, which
        // have other names there
        const Cell& cell = *circuits_[k].cell;
        const size_t first = circuit_.shared_nodes.size();
        Groups own = names_of(cell).nets;
        for (NodeId node : in_.port_nodes(cell)) {
            if (node == kNoId || node < first) continue;
            const std::uint32_t net = node - static_cast<NodeId>(first);
            auto& nets = own[name_key(cell.nodes[net]).substr(0, node_letters_)];
            nets.erase(std::remove(nets.begin(), nets.end(), net), nets.end());
        }
        place(own, k, circuits_[k].net);
    }
    tell_apart();

    known_ = checked_ = odd_ = 0;
    for (double x : volts_) known_ += !std::isnan(x);
    std::uint32_t last = kNone;
    bool was_odd = false;
    for_each_voltage([&](std::uint32_t element, size_t a, size_t b, double x) {
        const double y = volts_at(a) - volts_at(b);
        if (std::isnan(y)) return;
        const bool is_odd = std::abs(y - x) > 0.005 + 0.02 * std::abs(x);
        if (element != last) ++checked_, was_odd = false;
        if (is_odd && !was_odd) ++odd_, was_odd = true;
        last = element;
    });
}

// Calls `f(element, net, other net, voltage)` with the voltages between the pins of the devices
template <class F>
void Results::for_each_voltage(F f) const {
    struct Pair {
        string_view label;
        size_t a = 0, b = 0;
    };
    static constexpr Pair kMos[] = {
        {"vgs", kGate, kSource}, {"vds", kDrain, kSource}, {"vbs", kBulk, kSource}};
    static constexpr Pair kBipolar[] = {
        {"vbe", kBase, kEmitter}, {"vce", kCollector, kEmitter}, {"vbc", kBase, kCollector}};
    static constexpr Pair kOther[] = {{"v drop", 0, 1}, {"volts", 0, 1}, {"vd", 0, 1}};
    for (Number k = 0; k < circuits_.size(); ++k) {
        if (circuits_[k].cell == nullptr) continue;
        const Cell& cell = *circuits_[k].cell;
        size_t part = circuits_[k].part;
        auto look = [&](const std::vector<NodeId>& nodes) {
            const std::uint32_t element = parts_[part++].element;
            if (element == kNone) return;
            const string& kind = blocks_[elements_[element].block].kind;
            auto each = [&](const auto& pairs) {
                for (const Pair& pair : pairs) {
                    if (pair.a >= nodes.size() || pair.b >= nodes.size()) continue;
                    const double x = value_of(element, pair.label);
                    if (!std::isnan(x)) {
                        f(element, net_of(k, nodes[pair.a]), net_of(k, nodes[pair.b]), x);
                    }
                }
            };
            if (kind == "mosfets" || kind == "jfets") {
                each(kMos);
            } else if (kind == "bipolar junction transistors") {
                each(kBipolar);
            } else {
                each(kOther);
            }
        };
        for_each_list(cell, [&](const auto& list) {
            for (const auto& device : list) look(device.nodes);
        });
        for (const Call& call : cell.calls) look(call.nodes);
    }
}

// Of nets with one name in the listing, the voltages at the devices tell which is which: from a net
// that is known to its neighbour. The value has to be nearer than all others by far. So the ports
// of a top cell get their voltage as well
void Results::tell_apart() {
    unsure_.clear();
    unsure_count_ = 0;
    if (doubts_.empty() && ports_.empty()) return;
    std::unordered_map<size_t, size_t> places; // of the nets in `doubts_`
    for (size_t k = 0; k < doubts_.size(); ++k) {
        for (size_t net : doubts_[k].nets) places.emplace(net, k);
    }
    struct Voltage {
        size_t a, b;
        double x;
    };
    std::vector<Voltage> open;
    for_each_voltage([&](std::uint32_t, size_t a, size_t b, double x) {
        if (a != kNoNet && b != kNoNet && a != b &&
            (std::isnan(volts_[a]) || std::isnan(volts_[b]))) {
            open.push_back({a, b, x});
        }
    });
    struct Guess {
        double x, error;
    };
    for (bool is_new = true; is_new;) {
        is_new = false;
        std::map<size_t, std::vector<Guess>> guesses;
        for (const Voltage& v : open) {
            const double a = volts_[v.a], b = volts_[v.b];
            if (std::isnan(a) == std::isnan(b)) continue;
            const double x = std::isnan(a) ? b + v.x : a - v.x;
            guesses[std::isnan(a) ? v.a : v.b].push_back(
                {x, 1e-4 * (std::abs(std::isnan(a) ? b : a) + std::abs(v.x))});
        }
        auto fits = [&](size_t net, double x) { // (nothing speaks against it)
            const auto list = guesses.find(net);
            return list == guesses.end() ||
                   std::all_of(list->second.begin(), list->second.end(), [&](const Guess& g) {
                       return std::abs(g.x - x) < 0.02 + 2 * g.error;
                   });
        };
        for (const auto& [net, list] : guesses) {
            if (ports_.count(net) != 0) {
                if (!fits(net, list[0].x)) continue;
                volts_[net] = list[0].x;
                is_new = true;
                continue;
            }
            const auto place = places.find(net);
            if (place == places.end()) continue;
            Doubt& doubt = doubts_[place->second];
            size_t best = doubt.values.size();
            for (const Guess& g : list) {
                size_t nearest = 0;
                for (size_t k = 1; k < doubt.values.size(); ++k) {
                    if (std::abs(doubt.values[k] - g.x) < std::abs(doubt.values[nearest] - g.x)) {
                        nearest = k;
                    }
                }
                if (doubt.values.empty()) break;
                const double far = std::abs(doubt.values[nearest] - g.x);
                const bool is_clear =
                    std::all_of(doubt.values.begin(), doubt.values.end(), [&](double x) {
                        return x == doubt.values[nearest] ||
                               std::abs(x - g.x) > 5 * far + 2 * g.error;
                    });
                if (is_clear && far < 0.02 + 2 * g.error) best = nearest;
            }
            if (best == doubt.values.size() || !fits(net, doubt.values[best])) continue;
            volts_[net] = doubt.values[best];
            doubt.values.erase(doubt.values.begin() + static_cast<std::ptrdiff_t>(best));
            doubt.nets.erase(std::find(doubt.nets.begin(), doubt.nets.end(), net));
            is_new = true;
        }
        for (Doubt& doubt : doubts_) { // the last one of a name, or several with one value
            if (doubt.nets.empty() || doubt.nets.size() != doubt.values.size()) continue;
            const double x = doubt.values[0];
            if (!std::all_of(doubt.values.begin(), doubt.values.end(),
                             [&](double y) { return x == y; })) {
                continue;
            }
            if (!std::all_of(doubt.nets.begin(), doubt.nets.end(),
                             [&](size_t net) { return fits(net, x); })) {
                continue;
            }
            for (size_t net : doubt.nets) volts_[net] = x;
            doubt.nets.clear();
            is_new = true;
        }
    }
    static constexpr size_t kMost = 50; // names in the answer
    for (const Doubt& doubt : doubts_) {
        for (size_t net : doubt.nets) {
            if (++unsure_count_ > kMost) continue;
            if (net >= shared_) {
                unsure_.emplace_back(circuit_.shared_nodes[net - shared_]);
                continue;
            }
            const auto after =
                std::upper_bound(circuits_.begin(), circuits_.end(), net,
                                 [](size_t n, const Instance& one) { return n < one.net; });
            Number k = static_cast<Number>(after - circuits_.begin()) - 1;
            while (circuits_[k].cell == nullptr || circuits_[k].cell->nodes.empty()) --k;
            const string path = path_of(k);
            unsure_.push_back((path.empty() ? "" : path + ".") +
                              string(circuits_[k].cell->nodes[net - circuits_[k].net]));
        }
    }
}

// --------------------------------------------------------------------- answers

string Results::path_of(Number circuit) const {
    string path;
    for (; circuit != kNone && circuits_[circuit].call != nullptr;
         circuit = circuits_[circuit].parent) {
        path = string(circuits_[circuit].call->name()) + (path.empty() ? "" : ".") + path;
    }
    if (circuit == kNone || circuit == 0) return path;
    const string top = in_.name_of(*circuits_[circuit].cell); // of a netlist of definitions
    return path.empty() ? top : top + "." + path;
}

bool Results::is_in_device(Number circuit) const {
    for (; circuit != kNone && circuits_[circuit].call != nullptr;
         circuit = circuits_[circuit].parent) {
        if (!in_.devices_.kind_of(*circuits_[circuit].call).empty()) return true;
    }
    return false;
}

Results::Number Results::number_of(const Place& at) const {
    if (circuits_.empty()) return kNone;
    Number k = 0;
    auto go = [&](Number next) { // (of several equal blocks the one that has the values)
        const auto twin = twins_.find(next);
        k = twin == twins_.end() ? next : twin->second.first;
    };
    if (!at.top.empty()) {
        const auto top = std::find_if(tops_.begin(), tops_.end(),
                                      [&](const auto& one) { return one.second == at.start; });
        if (top == tops_.end()) return kNone;
        k = numbers_.at(top->first);
    }
    for (const Call* call : at.way) {
        go(child(k, call->name()));
        if (k == kNone) return kNone;
    }
    return circuits_[k].cell == at.cell ? k : kNone;
}

double Results::copies(Number circuit) const {
    double product = 1;
    for (; circuit != kNone && circuits_[circuit].call != nullptr;
         circuit = circuits_[circuit].parent) {
        const auto twin = twins_.find(circuit);
        product *= twin == twins_.end() ? circuits_[circuit].call->m : twin->second.second;
    }
    return product;
}

size_t Results::part_of(const Cell& cell, const ElementLine& line) {
    const auto& lines = names_of(cell).lines;
    return static_cast<size_t>(std::find(lines.begin(), lines.end(), &line) - lines.begin());
}

double Results::value_of(std::uint32_t element, string_view label) const {
    const Block& block = blocks_[elements_[element].block];
    for (size_t row = 0; row < block.labels.size(); ++row) {
        if (block.labels[row] == label) {
            return block.values[row * block.count + element - block.first];
        }
    }
    return NAN;
}

double Results::value(Number circuit, size_t part, string_view label) const {
    const std::uint32_t element = element_of(circuit, part);
    return element == kNone ? NAN : value_of(element, label);
}

string_view Results::region(Number circuit, size_t part) const {
    const std::uint32_t element = element_of(circuit, part);
    if (element == kNone) return "";
    const Block& block = blocks_[elements_[element].block];
    return block.regions.empty() ? string_view() : block.regions[element - block.first];
}

bool Results::values_of(Number circuit, size_t part, string& region, const OnValue& f) const {
    const std::uint32_t element = element_of(circuit, part);
    if (element == kNone) return false;
    const double share = parts_[circuits_[circuit].part + part].of;
    const Block& block = blocks_[elements_[element].block];
    static const std::unordered_map<string_view, string_view> kNames = {
        {"r value", "r"}, {"l value", "l"}, {"c value", "c"},      {"v drop", "v"},
        {"volts", "v"},   {"current", "i"}, {"gam eff", "gameff"}, {"ids", "id"}};
    static const std::unordered_set<string_view> kAlways = {
        "vgs", "vds", "vbs",   "vth",    "vdsat", "vod", "gameff", "vbe", "vce",
        "vbc", "vs",  "betad", "betaac", "ft",    "vd",  "v"}; // they are not a part of a sum
    region = block.regions.empty() ? "" : ascii_lower(block.regions[element - block.first]);
    for (size_t row = 0; row < block.labels.size(); ++row) {
        const double x = block.values[row * block.count + element - block.first];
        const auto short_name = kNames.find(block.labels[row]);
        const string_view name =
            short_name == kNames.end() ? string_view(block.labels[row]) : short_name->second;
        if (!std::isfinite(x) || (name == "i" && is_blank(element))) continue;
        f(name, share == 1 || kAlways.count(name) != 0 ? x
                : name == "r" || name == "l"           ? x / share
                                                       : x * share);
    }
    return true;
}

void Results::write_part(JsonWriter& out, Number circuit, size_t part, bool are_all) const {
    static const std::unordered_set<string_view> kMain = {
        "id", "vgs", "vds", "vbs", "vth",   "vdsat", "vod", "gm", "gds",
        "ic", "ib",  "vbe", "vce", "betad", "vd",    "i",   "v"};
    std::vector<std::pair<string_view, double>> values;
    string region;
    if (!values_of(circuit, part, region, [&](string_view name, double x) {
            if (are_all || kMain.count(name) != 0) values.emplace_back(name, x);
        })) {
        return;
    }
    out.key("op");
    out.begin_object();
    if (!region.empty()) out.string("region", region);
    for (const auto& [name, x] : values) out.real(name, x);
    out.end_object();
}

void Results::write_block(JsonWriter& out, Number circuit, const Call& call) const {
    const Number k = child(circuit, call.name());
    if (k == kNone) return;
    const auto twin = twins_.find(k);
    if (twin == twins_.end()) {
        write_flow(out, k, 1);
    } else {
        write_flow(out, twin->second.first, call.m / twin->second.second);
    }
}

void Results::write_flow(JsonWriter& out, Number circuit, double share) const {
    const Flow& flow = flows_[circuit];
    if (!points_[open_].has_devices ||
        (std::none_of(flow.ports.begin(), flow.ports.end(),
                      [](double x) { return std::isfinite(x); }) &&
         std::none_of(flow.shared.begin(), flow.shared.end(),
                      [](const auto& one) { return std::isfinite(one.second); }))) {
        return;
    }
    auto write = [&](double x) { std::isfinite(x) ? out.real(x * share) : out.null(); };
    out.key("op");
    out.begin_object();
    out.key("into");
    out.begin_array();
    for (double x : flow.ports) write(x);
    out.end_array();
    if (!flow.shared.empty()) {
        out.key("shared");
        out.begin_object();
        for (const auto& [node, x] : flow.shared) out.key(circuit_.shared_nodes[node]), write(x);
        out.end_object();
    }
    out.end_object();
}

string Results::summary() const {
    JsonWriter out;
    out.begin_object();
    out.string("file", file_);
    out.number("open", open_);
    out.key("points");
    out.begin_array();
    for (const Point& point : points_) {
        out.begin_object();
        out.number("run", point.run);
        if (std::isfinite(point.temperature)) out.real("temperature", point.temperature);
        if (point.time != 0) out.real("time", point.time);
        if (!point.sweep.empty()) out.string("sweep", point.sweep);
        if (!point.title.empty()) out.string("title", point.title);
        out.boolean("devices", point.has_devices);
        out.end_object();
    }
    out.end_array();
    out.number("nets", known_);
    out.number("unsure", unsure_count_);
    out.key("unsure_names");
    out.begin_array();
    for (const string& name : unsure_) out.string(name);
    out.end_array();
    out.number("placed", placed_);     // the devices that have values
    out.number("silent", silent_);     // those that should have some
    out.number("unplaced", unplaced_); // the elements of the listing that the netlist does not have
    // the devices whose voltages can be compared with those of their nets
    out.number("checked", checked_);
    out.number("odd", odd_); // those where they differ
    if (std::isfinite(power_)) out.real("power", power_);
    // (the netlist was changed after this simulation)
    out.boolean("isOld", is_outdated(file_, in_.file_paths()));
    out.end_object();
    return out.take();
}

} // namespace spice::view
