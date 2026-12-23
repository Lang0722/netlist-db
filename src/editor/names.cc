// The levels, definitions and sites of a document, read from its Netlists.
#include "editor/names.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace spice::editor {

namespace {

// The pin number of a site has 24 bits.
constexpr std::size_t kMaxPin = (std::size_t{1} << 24) - 1;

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

class Names {
  public:
    Names(const Deck& deck, Document& document);

    void read(const std::vector<const Netlist*>& netlists);

  private:
    std::uint32_t new_level(NameLevel level);
    std::uint32_t define(DefKind kind, std::uint32_t file, Span name, std::uint32_t level);

    void site(std::uint32_t file, Span span, SiteKind kind, std::uint32_t level,
              std::size_t pin = 0);
    void expr(std::uint32_t file, const Value& value, std::uint32_t level);
    void value(std::uint32_t file, const Value& value, std::uint32_t level, bool param,
               Span owner);

    void level(const Level& level, std::uint32_t at);
    void subckt(const SubcktDef& subckt, std::uint32_t level);
    void model(const Model& model, std::uint32_t file, std::uint32_t level);
    void param(const KeyValue& param, std::uint32_t file, std::uint32_t level);
    void function(const ParamFunction& function, std::uint32_t file, std::uint32_t level);
    void global(Span name, std::uint32_t file, std::uint32_t level);
    void includes(const Scope& scope, std::uint32_t file);

    // The element lines: each notes its words in the order of the line.
    void element(const ElementLine& line, std::uint32_t level);
    void model_or_value(std::uint32_t file, const Value& word, std::uint32_t level);
    void passive(const Passive& element, std::uint32_t file, std::uint32_t level);
    void source(const Source& element, std::uint32_t file, std::uint32_t level);
    void mosfet(const Mosfet& element, std::uint32_t file, std::uint32_t level);
    void model_element(const ModelElement& element, std::uint32_t file, std::uint32_t level);
    void call(const SubcktCall& element, std::uint32_t file, std::uint32_t level);
    void controlled(const ControlledSource& element, std::uint32_t file, std::uint32_t level);
    void multiport(const Multiport& element, std::uint32_t file, std::uint32_t level);
    void node(std::uint32_t file, Span node, std::uint32_t level);
    void positional(std::uint32_t file, const std::vector<Value>& values, std::uint32_t level);
    void keys(std::uint32_t file, Span element, const std::vector<KeyValue>& params,
              std::uint32_t level);

    void finish_files();

    const Deck& deck_;
    Document& document_;
    std::unordered_map<const SourceFile*, std::uint32_t> file_index_;
    // Where the level being read is in the Netlists
    NameLevel at_;
    // What the words being read are of (Site::of)
    std::uint32_t of_ = kNone;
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
        at_ = NameLevel{kNone, &netlist.top, k, 0, nullptr, nullptr};
        std::uint32_t run = new_level(at_);
        level(netlist.top, run);
        // A later run is a level inside the one before it, so that a name of
        // the first run does not find what a later run defines again, and a
        // name of the run finds both.
        for (std::size_t j = 0; j < netlist.alters.size(); ++j) {
            at_ = NameLevel{run, &netlist.alters[j], k, j + 1, nullptr, nullptr};
            run = new_level(at_);
            level(netlist.alters[j], run);
            const WrittenAt& line = netlist.alter_lines[j];
            document_.files[file_index_.at(line.file)].extents.push_back(
                {line.pos.start, line.file->text.size(), run});
        }
    }
    for (std::size_t f = 0; f < deck_.files.size(); ++f) {
        includes(deck_.files[f]->root, static_cast<std::uint32_t>(f));
    }
    finish_files();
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

        sort_runs(file.sites, [](const Site& a, const Site& b) {
            return a.start < b.start;
        });
        sort_runs(file.values, [](const ValueSite& a, const ValueSite& b) {
            return a.end() < b.end();
        });
        // The lists grew by doubling.
        file.sites.shrink_to_fit();
        file.values.shrink_to_fit();
        file.elements.shrink_to_fit();
    }
}

std::uint32_t Names::new_level(NameLevel level) {
    document_.levels.push_back(level);
    return static_cast<std::uint32_t>(document_.levels.size() - 1);
}

std::uint32_t Names::define(DefKind kind, std::uint32_t file, Span name,
                            std::uint32_t level) {
    NameDef def = {};
    def.kind = kind;
    def.file = file;
    def.level = level;
    def.name = span_of(name);
    document_.defs.push_back(def);
    return static_cast<std::uint32_t>(document_.defs.size() - 1);
}

void Names::site(std::uint32_t file, Span span, SiteKind kind, std::uint32_t level,
                 std::size_t pin) {
    if (pin > kMaxPin) return;
    Site site = {};
    site.start = static_cast<std::uint32_t>(span.start);
    site.len = span.len;
    site.level = level;
    site.of = of_;
    site.kind_and_pin = static_cast<std::uint32_t>(kind) | static_cast<std::uint32_t>(pin << 8);
    document_.files[file].sites.push_back(site);
}

void Names::expr(std::uint32_t file, const Value& value, std::uint32_t level) {
    if (value.is_expr() && value.text().len > 0) {
        site(file, value.text(), SiteKind::Expr, level);
    }
}

// An expression, where an editor shows what it evaluates to.
void Names::value(std::uint32_t file, const Value& value, std::uint32_t level, bool param,
                  Span owner) {
    if (value.is_expr()) document_.files[file].values.push_back({&value, level, param, owner});
}

// ------------------------------------------------------------ statements

// The statements of `level`, which is level `at` of the tables
void Names::level(const Level& level, std::uint32_t at) {
    for (const SourceFile* read : level.files) {
        std::uint32_t& file_level = document_.files[file_index_.at(read)].level;
        if (file_level == kNone) file_level = at;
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
    NameLevel around = at_;
    for (const IfBlock& block : level.blocks) {
        for (const IfBranch& branch : block.branches) {
            at_ = NameLevel{at, &branch.level, around.netlist, around.alter, nullptr, &block};
            this->level(branch.level, new_level(at_));
        }
    }
    at_ = around;
}

void Names::subckt(const SubcktDef& subckt, std::uint32_t level) {
    std::uint32_t file = file_index_.at(subckt.file);
    const Subckt& written = *subckt.def;
    held_.insert(&written);
    std::uint32_t def = define(DefKind::Subckt, file, written.name, level);
    document_.defs[def].subckt = &subckt;
    NameLevel around = at_;
    at_ = NameLevel{level, &subckt.body, around.netlist, around.alter, &subckt, nullptr};
    std::uint32_t body = new_level(at_);
    for (Span port : written.ports) define(DefKind::Port, file, port, body);
    for (const KeyValue& param : written.params) {
        define(DefKind::Param, file, param.key, body);
        // A default is read where the subckt is written.
        expr(file, param.value, level);
    }
    document_.files[file].extents.push_back({written.text.start, written.text.end(), body});
    this->level(subckt.body, body);
    at_ = around;
}

void Names::model(const Model& model, std::uint32_t file, std::uint32_t level) {
    define(DefKind::Model, file, model.name, level);
    std::uint32_t last_key = kNone; // (the values of one list have one key)
    for (const KeyValue& param : model.params) {
        if (param.key.start != last_key) site(file, param.key, SiteKind::CardKey, level);
        last_key = param.key.start;
        expr(file, param.value, level);
    }
}

void Names::param(const KeyValue& param, std::uint32_t file, std::uint32_t level) {
    define(DefKind::Param, file, param.key, level);
    expr(file, param.value, level);
    value(file, param.value, level, true, param.key);
}

void Names::function(const ParamFunction& function, std::uint32_t file, std::uint32_t level) {
    define(DefKind::Func, file, function.name, level);
    of_ = static_cast<std::uint32_t>(document_.functions.size());
    document_.functions.push_back(&function);
    for (Span argument : function.args) site(file, argument, SiteKind::Function, level);
    Span body = function.body.text();
    if (body.len > 0) site(file, body, SiteKind::Function, level);
    of_ = kNone;
}

void Names::global(Span name, std::uint32_t file, std::uint32_t level) {
    site(file, name, SiteKind::Node, level);
}

// The include lines of `scope` and of the bodies in it, and the text of each
// subckt in it that no level holds
void Names::includes(const Scope& scope, std::uint32_t file) {
    for (Record record : scope.order) {
        if (record.kind == RecordKind::Subckt) {
            const Subckt& written = scope.subckts[record.index];
            if (held_.count(&written) == 0) {
                document_.files[file].extents.push_back(
                    {written.text.start, written.text.end(), kNone});
            }
            includes(written.body, file);
            continue;
        }
        if (record.kind != RecordKind::Include) continue;
        const Include& include = scope.includes[record.index];
        const IncludeResult& result = deck_.includes[include.request];
        std::uint32_t target = result.ok() ? result.file : kNone;
        if (include.pos.is_set()) {
            document_.files[file].includes.push_back({include.pos.line, target});
        }
    }
}

// -------------------------------------------------------------- elements

void Names::element(const ElementLine& line, std::uint32_t level) {
    const Scope& scope = *line.scope;
    std::uint32_t file = file_index_.at(line.file);
    std::vector<const ElementLine*>& elements = document_.files[file].elements;
    of_ = static_cast<std::uint32_t>(elements.size());
    elements.push_back(&line);
    std::uint32_t at = line.record.index;
    switch (line.record.kind) {
    case RecordKind::Resistor: passive(scope.resistors[at], file, level); break;
    case RecordKind::Capacitor: passive(scope.capacitors[at], file, level); break;
    case RecordKind::Inductor: passive(scope.inductors[at], file, level); break;
    case RecordKind::VoltageSource:
    case RecordKind::CurrentSource:
    case RecordKind::Port: source(line.source(), file, level); break;
    case RecordKind::Mosfet: mosfet(scope.mosfets[at], file, level); break;
    case RecordKind::Bjt:
    case RecordKind::Jfet:
    case RecordKind::Diode: model_element(line.model_element(), file, level); break;
    case RecordKind::SubcktCall: call(scope.subckt_calls[at], file, level); break;
    case RecordKind::ControlledSource: controlled(scope.controlled_sources[at], file, level); break;
    case RecordKind::MutualInductor:
        site(file, scope.mutual_inductors[at].name, SiteKind::Element, level);
        model_or_value(file, scope.mutual_inductors[at].word, level);
        keys(file, scope.mutual_inductors[at].name, scope.mutual_inductors[at].params, level);
        break;
    case RecordKind::Multiport: multiport(scope.multiports[at], file, level); break;
    default: break;
    }
    of_ = kNone;
}

void Names::node(std::uint32_t file, Span node, std::uint32_t level) {
    if (node.is_set()) site(file, node, SiteKind::Node, level);
}

void Names::positional(std::uint32_t file, const std::vector<Value>& values, std::uint32_t level) {
    for (const Value& value : values) expr(file, value, level);
}

// On an `X` line a key names a parameter of the subckt.
void Names::keys(std::uint32_t file, Span element, const std::vector<KeyValue>& params,
                 std::uint32_t level) {
    std::uint64_t last_key = 0; // the values of a list have one key
    for (const KeyValue& param : params) {
        if (param.key.start != last_key) site(file, param.key, SiteKind::Key, level);
        last_key = param.key.start;
        expr(file, param.value, level);
        value(file, param.value, level, false, element);
    }
}

// A word that can be a model name or a value (elab/rcl_line.h)
void Names::model_or_value(std::uint32_t file, const Value& word, std::uint32_t level) {
    if (word.is_expr() && word.text().len > 0) {
        site(file, word.text(), SiteKind::ModelOrValue, level);
    }
}

void Names::passive(const Passive& element, std::uint32_t file, std::uint32_t level) {
    site(file, element.name, SiteKind::Element, level);
    node(file, element.n1, level);
    node(file, element.n2, level);
    model_or_value(file, element.word, level);
    for (const Value& more : element.more_words) model_or_value(file, more, level);
    expr(file, element.key, level);
    value(file, element.word.is_set() ? element.word : element.key, level, false, element.name);
    keys(file, element.name, element.params, level);
}

void Names::source(const Source& element, std::uint32_t file, std::uint32_t level) {
    site(file, element.name, SiteKind::Element, level);
    node(file, element.n1, level);
    node(file, element.n2, level);
    for (Span pin : element.more_nodes) node(file, pin, level);
    expr(file, element.dc, level);
    expr(file, element.ac_mag, level);
    expr(file, element.ac_phase, level);
    // The arguments of a transient function: `PWL(0 0 1n vdd)`.
    if (!element.func_args.empty()) site(file, element.func_text(), SiteKind::Expr, level);
    keys(file, element.name, element.params, level);
}

void Names::mosfet(const Mosfet& element, std::uint32_t file, std::uint32_t level) {
    site(file, element.name, SiteKind::Element, level);
    node(file, element.nd, level);
    node(file, element.ng, level);
    node(file, element.ns, level);
    node(file, element.nb, level);
    for (Span extra : element.extra_nodes) node(file, extra, level);
    site(file, element.model, SiteKind::Model, level);
    positional(file, element.positional, level);
    keys(file, element.name, element.params, level);
}

void Names::model_element(const ModelElement& element, std::uint32_t file, std::uint32_t level) {
    site(file, element.name, SiteKind::Element, level);
    for (Span pin : element.nodes) node(file, pin, level);
    site(file, element.model, SiteKind::Model, level);
    positional(file, element.positional, level);
    keys(file, element.name, element.params, level);
}

void Names::call(const SubcktCall& element, std::uint32_t file, std::uint32_t level) {
    site(file, element.name, SiteKind::Element, level);
    for (std::size_t pin = 0; pin < element.nodes.size(); ++pin) {
        site(file, element.nodes[pin], SiteKind::Pin, level, pin);
    }
    site(file, element.subckt, SiteKind::Callee, level);
    keys(file, element.name, element.params, level);
}

void Names::controlled(const ControlledSource& element, std::uint32_t file,
                       std::uint32_t level) {
    site(file, element.name, SiteKind::Element, level);
    node(file, element.n1, level);
    node(file, element.n2, level);
    if (element.by_nodes()) {
        for (Span input : element.inputs) node(file, input, level);
    }
    for (const Value& coeff : element.coeffs) expr(file, coeff, level);
    keys(file, element.name, element.params, level);
}

void Names::multiport(const Multiport& element, std::uint32_t file, std::uint32_t level) {
    site(file, element.name, SiteKind::Element, level);
    for (Span pin : element.nodes) node(file, pin, level);
    site(file, element.model, SiteKind::Model, level);
    keys(file, element.name, element.params, level);
}

} // namespace

void read_names(const Deck& deck, const std::vector<const Netlist*>& netlists,
                Document& document) {
    Names names(deck, document);
    names.read(netlists);
}

} // namespace spice::editor
