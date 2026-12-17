// The levels, definitions and sites of a document, read from its Netlists.
#include "editor/names.h"

#include <algorithm>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace spice::editor {

namespace {

// The pin number of a site has 24 bits.
constexpr std::size_t kMaxPin = (std::size_t{1} << 24) - 1;

// The tables of a file keep offsets of 32 bits.
bool fits(std::size_t start) { return start <= UINT32_MAX; }

// Sorts `items` by `less`, keeping the order of equal ones. A walk by levels
// gives a few long sorted runs, which are merged.
template <class T, class Less>
void sort_runs(std::vector<T>& items, Less less) {
    constexpr std::size_t kMaxRuns = 64;
    std::vector<std::size_t> starts = {0};
    for (std::size_t k = 1; k < items.size(); ++k) {
        if (less(items[k], items[k - 1])) starts.push_back(k);
    }
    starts.push_back(items.size());
    if (starts.size() > kMaxRuns + 1) {
        std::stable_sort(items.begin(), items.end(), less);
        return;
    }
    auto at = [&](std::size_t k) { return items.begin() + static_cast<std::ptrdiff_t>(k); };
    while (starts.size() > 2) {
        std::vector<std::size_t> merged;
        std::size_t k = 0;
        for (; k + 2 < starts.size(); k += 2) {
            std::inplace_merge(at(starts[k]), at(starts[k + 1]), at(starts[k + 2]), less);
            merged.push_back(starts[k]);
        }
        for (; k < starts.size(); ++k) merged.push_back(starts[k]);
        starts = std::move(merged);
    }
}

// The words that the sites of one element line share.
struct Line {
    Span element;
    Span callee = Span::none(); // an `X` line: the subckt that it calls
};

class Names {
  public:
    Names(const Deck& deck, Document& document);

    void read(const std::vector<const Netlist*>& netlists);

  private:
    std::uint32_t new_level(std::uint32_t parent, std::uint32_t owner, const LevelSource& source);
    std::uint32_t define(spice_def_kind kind, std::uint32_t file, Span name, std::uint32_t level);

    void site(std::uint32_t file, Span span, spice_site_kind kind, std::uint32_t level,
              std::uint32_t of = 0, std::size_t pin = 0);
    void line_site(std::uint32_t file, Span span, spice_site_kind kind, std::uint32_t level,
                   const Line& line, std::size_t pin = 0);
    void expr(std::uint32_t file, const Value& value, std::uint32_t level);
    void value(std::uint32_t file, const Value& value, spice_value_owner kind, Span owner,
               Span key = Span::none());

    void level(const Level& level, std::uint32_t at);
    void subckt(const SubcktDef& subckt, std::uint32_t level);
    void model(const Model& model, std::uint32_t file, std::uint32_t level);
    void param(const KeyValue& param, std::uint32_t file, std::uint32_t level);
    void function(const ParamFunction& function, std::uint32_t file, std::uint32_t level);
    void global(Span name, std::uint32_t file, std::uint32_t level);
    void includes(const Scope& scope, std::uint32_t file);
    void alters(std::uint32_t file, std::vector<std::pair<std::uint32_t, Pos>>& found,
                std::vector<bool>& visited) const;

    // The element lines: each notes its words in the order of the line.
    void element(const ElementLine& line, std::uint32_t level);
    void passive(const Passive& element, std::uint32_t file, std::uint32_t level);
    void source(const Source& element, std::uint32_t file, std::uint32_t level);
    void mosfet(const Mosfet& element, std::uint32_t file, std::uint32_t level);
    void bjt(const Bjt& element, std::uint32_t file, std::uint32_t level);
    void diode(const Diode& element, std::uint32_t file, std::uint32_t level);
    void call(const SubcktCall& element, std::uint32_t file, std::uint32_t level);
    void controlled(const ControlledSource& element, std::uint32_t file, std::uint32_t level);
    void other(const OtherElement& element, std::uint32_t file, std::uint32_t level);
    void node(std::uint32_t file, Span node, std::uint32_t level);
    void positional(std::uint32_t file, const std::vector<TextValue>& values,
                    std::uint32_t level);
    void keys(std::uint32_t file, const Line& line, const std::vector<KeyValue>& params,
              std::uint32_t level);

    void finish_files();

    const Deck& deck_;
    Document& document_;
    std::unordered_map<const SourceFile*, std::uint32_t> file_index_;
    // Where the level being read is in the Netlists
    LevelSource at_;
    // The subckts of the parse that the Netlists hold
    std::unordered_set<const Subckt*> held_;
};

Names::Names(const Deck& deck, Document& document) : deck_(deck), document_(document) {
    for (std::size_t f = 0; f < deck.files.size(); ++f) {
        file_index_.emplace(deck.files[f].get(), static_cast<std::uint32_t>(f));
    }
}

void Names::read(const std::vector<const Netlist*>& netlists) {
    for (std::size_t k = 0; k < netlists.size(); ++k) {
        const Netlist& netlist = *netlists[k];
        at_ = LevelSource{&netlist.top, k, 0, nullptr, nullptr};
        std::uint32_t run = new_level(SPICE_NONE, SPICE_NONE, at_);
        level(netlist.top, run);
        // A later run is a level inside the one before it, so that a name of
        // the first run does not find what a later run defines again, and a
        // name of the run finds both.
        std::vector<std::pair<std::uint32_t, Pos>> lines;
        std::vector<bool> visited(deck_.files.size(), false);
        alters(deck_.top_files[k], lines, visited);
        for (std::size_t j = 0; j < netlist.alters.size(); ++j) {
            at_ = LevelSource{&netlist.alters[j], k, j + 1, nullptr, nullptr};
            run = new_level(run, SPICE_NONE, at_);
            level(netlist.alters[j], run);
            if (j < lines.size()) {
                std::uint32_t file = lines[j].first;
                std::size_t end = deck_.files[file]->text.size();
                document_.files[file].extents.push_back({lines[j].second.start, end, run});
            }
        }
    }
    for (std::size_t f = 0; f < deck_.files.size(); ++f) {
        includes(deck_.files[f]->root, static_cast<std::uint32_t>(f));
    }
    finish_files();
}

// The `.alter` lines of the first level of `file` and of the files it
// includes there, in the order the Netlist reads them
void Names::alters(std::uint32_t file, std::vector<std::pair<std::uint32_t, Pos>>& found,
                   std::vector<bool>& visited) const {
    if (visited[file]) return;
    visited[file] = true;
    const Scope& scope = deck_.files[file]->root;
    for (Record record : scope.order) {
        if (record.kind == RecordKind::Alter) {
            Pos pos = scope.alters[record.index].pos;
            if (pos.is_set()) found.push_back({file, pos});
        } else if (record.kind == RecordKind::Include) {
            const IncludeResult& result = deck_.includes[scope.includes[record.index].request];
            if (result.ok()) alters(result.file, found, visited);
        }
    }
}

// What does not come from the statements, and the order of the tables: a
// line notes its words in text order, except a key before a positional value.
void Names::finish_files() {
    for (std::size_t f = 0; f < document_.files.size(); ++f) {
        const SourceFile& parsed = *deck_.files[f];
        File& file = document_.files[f];
        file.base_line = parsed.first_line - 1;
        file.has_title = parsed.has_title_info && parsed.title_info.skipped;
        if (file.has_title) file.title = span_of(parsed.title_info.line);

        sort_runs(file.sites, [](const spice_site& a, const spice_site& b) {
            return a.start < b.start;
        });
        sort_runs(file.values, [](const spice_value_site& a, const spice_value_site& b) {
            return a.end < b.end;
        });
        sort_runs(file.elements, [](const ElementAt& a, const ElementAt& b) {
            return a.start < b.start;
        });
        // The lists grew by doubling.
        file.sites.shrink_to_fit();
        file.statements.shrink_to_fit();
        file.values.shrink_to_fit();
        file.elements.shrink_to_fit();
    }
}

std::uint32_t Names::new_level(std::uint32_t parent, std::uint32_t owner,
                               const LevelSource& source) {
    document_.levels.push_back({parent, owner});
    document_.sources.push_back(source);
    return static_cast<std::uint32_t>(document_.levels.size() - 1);
}

std::uint32_t Names::define(spice_def_kind kind, std::uint32_t file, Span name,
                            std::uint32_t level) {
    spice_def def = {};
    def.kind = kind;
    def.file = file;
    def.level = level;
    def.body = SPICE_NONE;
    def.name = span_of(name);
    document_.defs.push_back(def);
    document_.subckts.push_back(nullptr);
    return static_cast<std::uint32_t>(document_.defs.size() - 1);
}

void Names::site(std::uint32_t file, Span span, spice_site_kind kind, std::uint32_t level,
                 std::uint32_t of, std::size_t pin) {
    if (!fits(span.start) || pin > kMaxPin) return;
    spice_site site = {};
    site.start = static_cast<std::uint32_t>(span.start);
    site.len = span.len;
    site.level = level;
    site.of = of;
    site.kind_and_pin = static_cast<std::uint32_t>(kind) | static_cast<std::uint32_t>(pin << 8);
    document_.files[file].sites.push_back(site);
}

// A pin, a key or the subckt name of `line`. The sites of one line come one
// after the other, so they share the last statement of the file.
void Names::line_site(std::uint32_t file, Span span, spice_site_kind kind, std::uint32_t level,
                      const Line& line, std::size_t pin) {
    bool has_callee = line.callee.is_set();
    if (!fits(line.element.start) || (has_callee && !fits(line.callee.start))) return;
    spice_statement shared = {};
    shared.element_start = static_cast<std::uint32_t>(line.element.start);
    shared.element_len = line.element.len;
    if (has_callee) {
        shared.callee_start = static_cast<std::uint32_t>(line.callee.start);
        shared.callee_len = line.callee.len;
    }
    std::vector<spice_statement>& statements = document_.files[file].statements;
    bool is_last = !statements.empty() &&
                   statements.back().element_start == shared.element_start &&
                   statements.back().element_len == shared.element_len &&
                   statements.back().callee_start == shared.callee_start &&
                   statements.back().callee_len == shared.callee_len;
    if (!is_last) statements.push_back(shared);
    site(file, span, kind, level, static_cast<std::uint32_t>(statements.size() - 1), pin);
}

void Names::expr(std::uint32_t file, const Value& value, std::uint32_t level) {
    if (value.is_expr() && value.text().len > 0) {
        site(file, value.text(), SPICE_SITE_EXPR, level);
    }
}

// An expression, where an editor shows what it evaluates to.
void Names::value(std::uint32_t file, const Value& value, spice_value_owner kind, Span owner,
                  Span key) {
    if (!value.is_expr()) return;
    // The span of a quoted text is the text in the quotes.
    std::size_t end = value.text().end() + (value.quoted() ? 1 : 0);
    if (!fits(end) || !fits(owner.start) || !fits(key.start)) return;
    spice_value_site site = {};
    site.end = static_cast<std::uint32_t>(end);
    site.owner_kind = kind;
    site.owner_start = static_cast<std::uint32_t>(owner.start);
    site.owner_len = owner.len;
    site.key_start = static_cast<std::uint32_t>(key.start);
    site.key_len = key.len;
    document_.files[file].values.push_back(site);
}

// ------------------------------------------------------------ statements

// The statements of `level`, which is level `at` of the tables
void Names::level(const Level& level, std::uint32_t at) {
    for (const SourceFile* read : level.files) {
        std::uint32_t& file_level = document_.files[file_index_.at(read)].level;
        if (file_level == SPICE_NONE) file_level = at;
    }
    auto file_of = [&](const SourceFile* file) { return file_index_.at(file); };
    for (const Item<KeyValue>& item : level.params) param(*item, file_of(item.file), at);
    for (const Item<ParamFunction>& item : level.functions) {
        function(*item, file_of(item.file), at);
    }
    for (const Item<Model>& item : level.models) model(*item, file_of(item.file), at);
    for (const Item<Span>& item : level.globals) global(*item, file_of(item.file), at);
    for (const ElementLine& line : level.elements) element(line, at);
    for (const SubcktDef& def : level.subckts) subckt(def, at);
    LevelSource around = at_;
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) {
            at_ = LevelSource{&branch.level, around.netlist, around.alter, nullptr, &block};
            this->level(branch.level, new_level(at, SPICE_NONE, at_));
        }
    }
    at_ = around;
}

void Names::subckt(const SubcktDef& subckt, std::uint32_t level) {
    std::uint32_t file = file_index_.at(subckt.file);
    const Subckt& written = *subckt.def;
    held_.insert(&written);
    std::uint32_t def = define(SPICE_DEF_SUBCKT, file, written.name, level);
    LevelSource around = at_;
    at_ = LevelSource{&subckt.body, around.netlist, around.alter, &subckt, nullptr};
    std::uint32_t body = new_level(level, def, at_);
    for (Span port : written.ports) define(SPICE_DEF_PORT, file, port, body);
    for (const KeyValue& param : written.params) {
        define(SPICE_DEF_PARAM, file, param.key, body);
        // A default is read where the subckt is written.
        expr(file, param.value, level);
    }
    document_.defs[def].body = body;
    document_.defs[def].ports = static_cast<std::uint32_t>(written.ports.size());
    document_.defs[def].text = span_of(written.text);
    document_.subckts[def] = &subckt;
    document_.files[file].extents.push_back({written.text.start, written.text.end(), body});
    this->level(subckt.body, body);
    at_ = around;
}

void Names::model(const Model& model, std::uint32_t file, std::uint32_t level) {
    define(SPICE_DEF_MODEL, file, model.name, level);
    for (const KeyValue& param : model.params) {
        site(file, param.key, SPICE_SITE_CARD_KEY, level);
        expr(file, param.value, level);
    }
}

void Names::param(const KeyValue& param, std::uint32_t file, std::uint32_t level) {
    define(SPICE_DEF_PARAM, file, param.key, level);
    expr(file, param.value, level);
    value(file, param.value, SPICE_VALUE_PARAM, param.key);
}

void Names::function(const ParamFunction& function, std::uint32_t file, std::uint32_t level) {
    define(SPICE_DEF_FUNC, file, function.name, level);
    std::uint32_t number = static_cast<std::uint32_t>(document_.functions.size() - 1);
    for (Span argument : function.args) {
        document_.arguments.push_back(span_of(argument));
        site(file, argument, SPICE_SITE_FUNCTION, level, number);
    }
    document_.functions.push_back(static_cast<std::uint32_t>(document_.arguments.size()));
    Span body = function.body.text();
    if (body.len > 0) site(file, body, SPICE_SITE_FUNCTION, level, number);
}

void Names::global(Span name, std::uint32_t file, std::uint32_t level) {
    site(file, name, SPICE_SITE_NODE, level);
    if (fits(name.start)) {
        document_.globals.push_back({file, static_cast<std::uint32_t>(name.start), name.len});
    }
}

// The include lines of `scope` and of the bodies in it, and the text of each
// subckt in it that no level holds
void Names::includes(const Scope& scope, std::uint32_t file) {
    for (Record record : scope.order) {
        if (record.kind == RecordKind::Subckt) {
            const Subckt& written = scope.subckts[record.index];
            if (held_.count(&written) == 0) {
                document_.files[file].extents.push_back(
                    {written.text.start, written.text.end(), SPICE_NONE});
            }
            includes(written.body, file);
            continue;
        }
        if (record.kind != RecordKind::Include) continue;
        const Include& include = scope.includes[record.index];
        const IncludeResult& result = deck_.includes[include.request];
        std::uint32_t target = result.ok() ? result.file : SPICE_NONE;
        if (include.pos.is_set()) {
            document_.files[file].includes.push_back({include.pos.line, target});
        }
    }
}

// -------------------------------------------------------------- elements

void Names::element(const ElementLine& line, std::uint32_t level) {
    const Scope& scope = *line.scope;
    std::uint32_t file = file_index_.at(line.file);
    std::size_t start = line.name_span().start;
    if (fits(start)) {
        document_.files[file].elements.push_back(
            ElementAt{static_cast<std::uint32_t>(start), level, &line});
    }
    std::uint32_t at = line.record.index;
    switch (line.record.kind) {
    case RecordKind::Resistor: passive(scope.resistors[at], file, level); break;
    case RecordKind::Capacitor: passive(scope.capacitors[at], file, level); break;
    case RecordKind::Inductor: passive(scope.inductors[at], file, level); break;
    case RecordKind::VoltageSource: source(scope.voltage_sources[at], file, level); break;
    case RecordKind::CurrentSource: source(scope.current_sources[at], file, level); break;
    case RecordKind::Mosfet: mosfet(scope.mosfets[at], file, level); break;
    case RecordKind::Bjt: bjt(scope.bjts[at], file, level); break;
    case RecordKind::Diode: diode(scope.diodes[at], file, level); break;
    case RecordKind::SubcktCall: call(scope.subckt_calls[at], file, level); break;
    case RecordKind::ControlledSource: controlled(scope.controlled_sources[at], file, level); break;
    case RecordKind::MutualInductor:
        site(file, scope.mutual_inductors[at].name, SPICE_SITE_ELEMENT, level);
        keys(file, {scope.mutual_inductors[at].name}, scope.mutual_inductors[at].params, level);
        break;
    case RecordKind::OtherElement: other(scope.other_elements[at], file, level); break;
    default: break;
    }
}

void Names::node(std::uint32_t file, Span node, std::uint32_t level) {
    if (node.is_set()) site(file, node, SPICE_SITE_NODE, level);
}

void Names::positional(std::uint32_t file, const std::vector<TextValue>& values,
                       std::uint32_t level) {
    for (const TextValue& value : values) expr(file, value.value, level);
}

// On an `X` line a key names a parameter of the subckt.
void Names::keys(std::uint32_t file, const Line& line, const std::vector<KeyValue>& params,
                 std::uint32_t level) {
    for (const KeyValue& param : params) {
        line_site(file, param.key, SPICE_SITE_KEY, level, line);
        expr(file, param.value, level);
        value(file, param.value, SPICE_VALUE_ELEMENT_KEY, line.element, param.key);
    }
}

void Names::passive(const Passive& element, std::uint32_t file, std::uint32_t level) {
    site(file, element.name, SPICE_SITE_ELEMENT, level);
    node(file, element.n1, level);
    node(file, element.n2, level);
    bool has_model = element.model.is_set();
    if (has_model) site(file, element.model, SPICE_SITE_MODEL, level);
    const Value& main = element.value;
    // With no model after the nodes, a word that is the whole value can be
    // a model (query/rcl.h).
    if (main.is_expr() && !has_model && main.text().len > 0) {
        site(file, main.text(), SPICE_SITE_MODEL_OR_VALUE, level);
    } else {
        expr(file, main, level);
    }
    value(file, main, SPICE_VALUE_ELEMENT, element.name);
    positional(file, element.positional, level);
    keys(file, {element.name}, element.params, level);
}

void Names::source(const Source& element, std::uint32_t file, std::uint32_t level) {
    site(file, element.name, SPICE_SITE_ELEMENT, level);
    node(file, element.n1, level);
    node(file, element.n2, level);
    expr(file, element.dc.value, level);
    expr(file, element.ac_mag.value, level);
    expr(file, element.ac_phase.value, level);
    // The arguments of a transient function: `PWL(0 0 1n vdd)`.
    if (element.func_text.is_set() && element.func_text.len > 0) {
        site(file, element.func_text, SPICE_SITE_EXPR, level);
    }
    keys(file, {element.name}, element.params, level);
}

void Names::mosfet(const Mosfet& element, std::uint32_t file, std::uint32_t level) {
    site(file, element.name, SPICE_SITE_ELEMENT, level);
    node(file, element.nd, level);
    node(file, element.ng, level);
    node(file, element.ns, level);
    node(file, element.nb, level);
    for (Span extra : element.extra_nodes) node(file, extra, level);
    site(file, element.model, SPICE_SITE_MODEL, level);
    positional(file, element.positional, level);
    keys(file, {element.name}, element.params, level);
}

void Names::bjt(const Bjt& element, std::uint32_t file, std::uint32_t level) {
    site(file, element.name, SPICE_SITE_ELEMENT, level);
    node(file, element.nc, level);
    node(file, element.nb, level);
    node(file, element.ne, level);
    node(file, element.ns, level);
    site(file, element.model, SPICE_SITE_MODEL, level);
    positional(file, element.positional, level);
    keys(file, {element.name}, element.params, level);
}

void Names::diode(const Diode& element, std::uint32_t file, std::uint32_t level) {
    site(file, element.name, SPICE_SITE_ELEMENT, level);
    node(file, element.nplus, level);
    node(file, element.nminus, level);
    site(file, element.model, SPICE_SITE_MODEL, level);
    positional(file, element.positional, level);
    keys(file, {element.name}, element.params, level);
}

void Names::call(const SubcktCall& element, std::uint32_t file, std::uint32_t level) {
    site(file, element.name, SPICE_SITE_ELEMENT, level);
    Line line = {element.name, element.subckt};
    for (std::size_t pin = 0; pin < element.nodes.size(); ++pin) {
        line_site(file, element.nodes[pin], SPICE_SITE_PIN, level, line, pin);
    }
    line_site(file, element.subckt, SPICE_SITE_CALLEE, level, line);
    keys(file, line, element.params, level);
}

void Names::controlled(const ControlledSource& element, std::uint32_t file,
                       std::uint32_t level) {
    site(file, element.name, SPICE_SITE_ELEMENT, level);
    node(file, element.n1, level);
    node(file, element.n2, level);
    for (const std::pair<Span, Span>& pair : element.ctrl_nodes) {
        node(file, pair.first, level);
        node(file, pair.second, level);
    }
    for (const Value& coeff : element.coeffs) expr(file, coeff, level);
    keys(file, {element.name}, element.params, level);
}

void Names::other(const OtherElement& element, std::uint32_t file, std::uint32_t level) {
    site(file, element.name, SPICE_SITE_ELEMENT, level);
    for (Span word : element.nodes) node(file, word, level);
    keys(file, {element.name}, element.params, level);
}

} // namespace

void read_names(const Deck& deck, const std::vector<const Netlist*>& netlists,
                Document& document) {
    Names names(deck, document);
    names.read(netlists);
}

} // namespace spice::editor
