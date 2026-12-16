#include "editor/names.h"

#include <algorithm>
#include <string_view>

namespace spice::editor {

namespace {

// The most pins of an `X` line that have a site (the number of a pin has
// 24 bits)
constexpr std::size_t kMaxPin = (std::size_t{1} << 24) - 1;

// Whether a text that starts at `start` has a place in the tables of a
// file, which keep offsets of 32 bits
bool fits(std::size_t start) { return start <= UINT32_MAX; }

// The words that the sites of one element line share
struct Line {
    Span element;
    Span callee = Span::none(); // an `X` line: the subckt that it calls
};

class Names {
  public:
    Names(const Deck& deck, Document& document) : deck_(deck), document_(document) {}

    void read();

  private:
    std::uint32_t new_level(std::uint32_t parent, std::uint32_t owner);
    std::uint32_t define(spice_def_kind kind, std::uint32_t file, Span name, std::uint32_t level);

    void site(std::uint32_t file, Span span, spice_site_kind kind, std::uint32_t level,
              std::uint32_t of = 0, std::size_t pin = 0);
    void line_site(std::uint32_t file, Span span, spice_site_kind kind, std::uint32_t level,
                   const Line& line, std::size_t pin = 0);
    void expr(std::uint32_t file, const Value& value, std::uint32_t level);
    void value(std::uint32_t file, const Value& value, spice_value_owner kind, Span owner,
               Span key = Span::none());

    void file(std::uint32_t file, std::uint32_t level);
    void scope(const Scope& scope, std::uint32_t file, std::uint32_t level);
    void subckt(const Subckt& subckt, std::uint32_t file, std::uint32_t level);
    void model(const Model& model, std::uint32_t file, std::uint32_t level);
    void param(const KeyValue& param, std::uint32_t file, std::uint32_t level);
    void function(const ParamFunction& function, std::uint32_t file, std::uint32_t level);
    void global(Span name, std::uint32_t file, std::uint32_t level);
    void include(const Include& include, std::uint32_t file, std::uint32_t level);

    // The element lines: each notes its words in the order of the line.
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
};

void Names::read() {
    for (std::uint32_t top : deck_.top_files) {
        if (document_.files[top].level != SPICE_NONE) continue; // (read by a file before it)
        file(top, new_level(SPICE_NONE, SPICE_NONE));
    }
    finish_files();
}

// What does not come from the statements, and the order of the tables: a
// line notes its words in the order of the text, but for a key that
// stands before a positional value.
void Names::finish_files() {
    for (std::size_t f = 0; f < document_.files.size(); ++f) {
        const SourceFile& parsed = *deck_.files[f];
        File& file = document_.files[f];
        file.base_line = parsed.first_line - 1;
        file.has_title = parsed.has_title_info && parsed.title_info.skipped;
        if (file.has_title) file.title = span_of(parsed.title_info.line);

        auto by_start = [](const spice_site& a, const spice_site& b) { return a.start < b.start; };
        if (!std::is_sorted(file.sites.begin(), file.sites.end(), by_start)) {
            std::stable_sort(file.sites.begin(), file.sites.end(), by_start);
        }
        auto by_end = [](const spice_value_site& a, const spice_value_site& b) {
            return a.end < b.end;
        };
        if (!std::is_sorted(file.values.begin(), file.values.end(), by_end)) {
            std::stable_sort(file.values.begin(), file.values.end(), by_end);
        }
        // (the lists grew by doubling)
        file.sites.shrink_to_fit();
        file.statements.shrink_to_fit();
        file.values.shrink_to_fit();
    }
}

std::uint32_t Names::new_level(std::uint32_t parent, std::uint32_t owner) {
    document_.levels.push_back({parent, owner});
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

// A pin, a key or the subckt name of the element line `line`. The sites of one line come
// one after the other, so they share the last statement of the file.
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

// A value that is an expression is a place of names.
void Names::expr(std::uint32_t file, const Value& value, std::uint32_t level) {
    if (value.is_expr() && value.as_expr().len > 0) {
        site(file, value.as_expr(), SPICE_SITE_EXPR, level);
    }
}

// A value that is an expression is a place where an editor shows what it
// evaluates to.
void Names::value(std::uint32_t file, const Value& value, spice_value_owner kind, Span owner,
                  Span key) {
    if (!value.is_expr()) return;
    // (the span of a quoted text is the text in the quotes)
    std::string_view text = deck_.files[file]->text;
    std::size_t end = value.as_expr().end();
    if (end < text.size() && (text[end] == '\'' || text[end] == '"')) ++end;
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

void Names::file(std::uint32_t file, std::uint32_t level) {
    document_.files[file].level = level;
    scope(deck_.files[file]->root, file, level);
}

void Names::scope(const Scope& scope, std::uint32_t file, std::uint32_t level) {
    for (Record record : scope.order) {
        std::uint32_t at = record.index;
        switch (record.kind) {
        case RecordKind::Resistor: passive(scope.resistors[at], file, level); break;
        case RecordKind::Capacitor: passive(scope.capacitors[at], file, level); break;
        case RecordKind::Inductor: passive(scope.inductors[at], file, level); break;
        case RecordKind::VoltageSource: source(scope.voltage_sources[at], file, level); break;
        case RecordKind::CurrentSource: source(scope.current_sources[at], file, level); break;
        case RecordKind::Mosfet: mosfet(scope.mosfets[at], file, level); break;
        case RecordKind::Bjt: bjt(scope.bjts[at], file, level); break;
        case RecordKind::Diode: diode(scope.diodes[at], file, level); break;
        case RecordKind::SubcktCall: call(scope.subckt_calls[at], file, level); break;
        case RecordKind::ControlledSource:
            controlled(scope.controlled_sources[at], file, level);
            break;
        case RecordKind::MutualInductor:
            site(file, scope.mutual_inductors[at].name, SPICE_SITE_ELEMENT, level);
            keys(file, {scope.mutual_inductors[at].name}, scope.mutual_inductors[at].params,
                 level);
            break;
        case RecordKind::OtherElement: other(scope.other_elements[at], file, level); break;
        case RecordKind::Param: param(scope.params[at], file, level); break;
        case RecordKind::ParamFunction: function(scope.param_functions[at], file, level); break;
        case RecordKind::Global: global(scope.globals[at], file, level); break;
        case RecordKind::Model: model(scope.models[at], file, level); break;
        case RecordKind::Subckt: subckt(scope.subckts[at], file, level); break;
        case RecordKind::Include: include(scope.includes[at], file, level); break;
        case RecordKind::Alter: {
            // The statements after an `.alter` line are those of a later
            // run: a level of their own inside the level before the line,
            // so that a name of the first run does not find what a later
            // run defines again, and a name of the block finds both.
            level = new_level(level, SPICE_NONE);
            Pos pos = scope.alters[at].pos;
            if (pos.is_set()) {
                std::size_t end = deck_.files[file]->text.size();
                document_.files[file].extents.push_back({pos.start, end, level});
            }
            break;
        }
        default: break; // (a statement with no name that an editor follows)
        }
    }
}

void Names::subckt(const Subckt& subckt, std::uint32_t file, std::uint32_t level) {
    std::uint32_t def = define(SPICE_DEF_SUBCKT, file, subckt.name, level);
    std::uint32_t body = new_level(level, def);
    for (Span port : subckt.ports) define(SPICE_DEF_PORT, file, port, body);
    for (const KeyValue& param : subckt.params) {
        define(SPICE_DEF_PARAM, file, param.key, body);
        // (a default is read where the subckt is written)
        expr(file, param.value, level);
    }
    document_.defs[def].body = body;
    document_.defs[def].ports = static_cast<std::uint32_t>(subckt.ports.size());
    document_.defs[def].text = span_of(subckt.text);
    document_.files[file].extents.push_back({subckt.text.start, subckt.text.end(), body});
    scope(subckt.body, file, body);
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
    if (function.body.len > 0) site(file, function.body, SPICE_SITE_FUNCTION, level, number);
}

void Names::global(Span name, std::uint32_t file, std::uint32_t level) {
    site(file, name, SPICE_SITE_NODE, level);
    if (fits(name.start)) {
        document_.globals.push_back({file, static_cast<std::uint32_t>(name.start), name.len});
    }
}

void Names::include(const Include& include, std::uint32_t file, std::uint32_t level) {
    const IncludeResult& result = deck_.includes[include.request];
    std::uint32_t target = result.ok() ? result.file : SPICE_NONE;
    if (include.pos.is_set()) {
        document_.files[file].includes.push_back({include.pos.line, target});
    }
    // (a file is read once: an include cycle ends here)
    if (target != SPICE_NONE && document_.files[target].level == SPICE_NONE) {
        this->file(target, level);
    }
}

// -------------------------------------------------------------- elements

void Names::node(std::uint32_t file, Span node, std::uint32_t level) {
    if (node.is_set()) site(file, node, SPICE_SITE_NODE, level);
}

void Names::positional(std::uint32_t file, const std::vector<TextValue>& values,
                       std::uint32_t level) {
    for (const TextValue& value : values) expr(file, value.value, level);
}

// The `key=value` parameters of the element line `line`: on an `X` line a
// key names a parameter of the subckt.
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
    // With no model after the nodes, a word that is the whole value can
    // be a model: the query engine reads the line that way (query/rcl.h).
    if (main.is_expr() && !has_model && main.as_expr().len > 0) {
        site(file, main.as_expr(), SPICE_SITE_MODEL_OR_VALUE, level);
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
    // (the arguments of a transient function: `PWL(0 0 1n vdd)`)
    if (element.func_args.is_set() && element.func_args.len > 0) {
        site(file, element.func_args, SPICE_SITE_EXPR, level);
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

void read_names(const Deck& deck, Document& document) {
    Names names(deck, document);
    names.read();
}

} // namespace spice::editor
