// The JSON writer and the JSON form of each answer.
#include "query/json.h"

#include <cmath>
#include <string_view>
#include <unordered_map>

#include "text/number_text.h"

namespace spice::query {

// ------------------------------------------------------------ the writer

void JsonWriter::before_value() {
    if (needs_comma_) text_ += ',';
    needs_comma_ = true;
}

void JsonWriter::begin_object() {
    before_value();
    text_ += '{';
    needs_comma_ = false;
}

void JsonWriter::end_object() {
    text_ += '}';
    needs_comma_ = true;
}

void JsonWriter::begin_array() {
    before_value();
    text_ += '[';
    needs_comma_ = false;
}

void JsonWriter::end_array() {
    text_ += ']';
    needs_comma_ = true;
}

void JsonWriter::key(std::string_view name) {
    string(name);
    text_ += ':';
    needs_comma_ = false;
}

void JsonWriter::string(std::string_view text) {
    static constexpr char kHex[] = "0123456789abcdef";
    before_value();
    text_ += '"';
    for (char c : text) {
        switch (c) {
        case '"': text_ += "\\\""; break;
        case '\\': text_ += "\\\\"; break;
        case '\n': text_ += "\\n"; break;
        case '\r': text_ += "\\r"; break;
        case '\t': text_ += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                text_ += "\\u00";
                text_ += kHex[(c >> 4) & 0xf];
                text_ += kHex[c & 0xf];
            } else {
                text_ += c;
            }
        }
    }
    text_ += '"';
}

void JsonWriter::number(std::uint64_t value) {
    before_value();
    text_ += std::to_string(value);
}

void JsonWriter::integer(std::int64_t value) {
    before_value();
    text_ += std::to_string(value);
}

void JsonWriter::real(double value) {
    if (!std::isfinite(value)) return null();
    before_value();
    text_ += exp_text(value);
}

void JsonWriter::boolean(bool value) {
    before_value();
    text_ += value ? "true" : "false";
}

void JsonWriter::null() {
    before_value();
    text_ += "null";
}

void JsonWriter::string(std::string_view name, std::string_view text) {
    key(name);
    string(text);
}

void JsonWriter::number(std::string_view name, std::uint64_t value) {
    key(name);
    number(value);
}

void JsonWriter::real(std::string_view name, double value) {
    key(name);
    real(value);
}

void JsonWriter::boolean(std::string_view name, bool value) {
    key(name);
    boolean(value);
}

// ----------------------------------------------------------- the answers

// Each `write` is static, not in an unnamed namespace: the list writers find
// it by the type of its item, so its place in the file is free.
static void write(JsonWriter& out, const std::string& text) { out.string(text); }
static void write(JsonWriter& out, double value) { out.real(value); }

template <class T>
static void write(JsonWriter& out, const std::vector<T>& items) {
    out.begin_array();
    for (const T& item : items) write(out, item);
    out.end_array();
}

template <class T>
static void field(JsonWriter& out, const char* name, const T& value) {
    out.key(name);
    write(out, value);
}

// These write `null` for a value that is absent, or a text that is empty.
static void count(JsonWriter& out, const char* name, bool has, std::uint64_t value) {
    out.key(name);
    has ? out.number(value) : out.null();
}

static void real(JsonWriter& out, const char* name, bool has, double value) {
    out.key(name);
    has ? out.real(value) : out.null();
}

static void note(JsonWriter& out, const char* name, const std::string& text) {
    out.key(name);
    text.empty() ? out.null() : out.string(text);
}

template <class T>
static void field_if(JsonWriter& out, const char* name, bool has, const T& value) {
    out.key(name);
    if (has) {
        write(out, value);
    } else {
        out.null();
    }
}

template <class T>
static void write(JsonWriter& out, const Paged<T>& page) {
    out.begin_object();
    field(out, "items", page.items);
    out.number("total", page.total);
    note(out, "next_cursor", page.next_cursor);
    out.end_object();
}

static void write(JsonWriter& out, const Loc& loc) {
    out.begin_object();
    out.string("file", loc.file);
    out.number("line", loc.line);
    out.end_object();
}

static void write(JsonWriter& out, const NameText& item) {
    out.begin_object();
    out.string("name", item.name);
    out.string("text", item.text);
    out.end_object();
}

static void write(JsonWriter& out, const SubcktRow& row) {
    out.begin_object();
    out.string("name", row.name);
    out.number("ports", row.ports);
    out.number("devices", row.devices);
    out.number("x_lines", row.x_lines);
    count(out, "copies", row.has_copies, row.copies);
    note(out, "copies_note", row.copies_note);
    field(out, "loc", row.loc);
    out.end_object();
}

static void write(JsonWriter& out, const InstanceRef& ref) {
    out.begin_object();
    out.string("parent", ref.parent);
    out.string("instance", ref.instance);
    field(out, "loc", ref.loc);
    field(out, "overrides", ref.overrides);
    field_if(out, "m", ref.has_m, ref.m);
    count(out, "copies", ref.has_copies, ref.copies);
    field(out, "caveats", ref.caveats);
    out.end_object();
}

static void write(JsonWriter& out, const DiagnosticRow& item) {
    out.begin_object();
    out.string("level", item.level);
    out.string("code", item.code);
    out.string("message", item.message);
    field_if(out, "loc", item.has_loc, item.loc);
    out.end_object();
}

static void write(JsonWriter& out, const ConnectStatement& statement) {
    out.begin_object();
    out.string("node1", statement.node1);
    out.string("node2", statement.node2);
    field(out, "loc", statement.loc);
    count(out, "alter", statement.alter != 0, statement.alter);
    out.boolean("in_if", statement.in_if);
    out.end_object();
}

static void write(JsonWriter& out, const DeviceGroup& group) {
    out.begin_object();
    out.string("type", group.type);
    out.number("count", group.count);
    field(out, "models", group.models);
    out.end_object();
}

static void write(JsonWriter& out, const ChildCall& call) {
    out.begin_object();
    out.string("subckt", call.subckt);
    out.number("x_lines", call.x_lines);
    field(out, "binds_to", call.binds_to);
    out.boolean("unresolved", call.unresolved);
    out.end_object();
}

static void write(JsonWriter& out, const ElementBrief& element) {
    out.begin_object();
    out.string("name", element.name);
    out.string("kind", element.kind);
    note(out, "model", element.model);
    note(out, "callee", element.callee);
    field(out, "loc", element.loc);
    out.end_object();
}

static void write(JsonWriter& out, const PinNet& pin) {
    out.begin_object();
    out.string("role", pin.role);
    out.string("net", pin.net);
    if (!pin.joined_net.empty()) out.string("joined_net", pin.joined_net);
    out.end_object();
}

static const char* kind_name(StepKind kind) {
    switch (kind) {
    case StepKind::InstanceOverride: return "InstanceOverride";
    case StepKind::LocalParam: return "LocalParam";
    case StepKind::SubcktDefault: return "SubcktDefault";
    case StepKind::GlobalParam: return "GlobalParam";
    case StepKind::Sweep: return "Sweep";
    case StepKind::ParamFunction: return "ParamFunction";
    case StepKind::ElementParam: return "ElementParam";
    case StepKind::ModelParam: return "ModelParam";
    case StepKind::Builtin: return "Builtin";
    }
    return "";
}

static void write(JsonWriter& out, const ChainStep& step) {
    out.begin_object();
    out.string("kind", kind_name(step.kind));
    out.string("scope", step.scope);
    out.string("name", step.name);
    out.string("text", step.text);
    real(out, "value", step.has_value, step.value);
    field_if(out, "loc", step.has_loc, step.loc);
    out.end_object();
}

static void write(JsonWriter& out, const Resolved& value) {
    out.begin_object();
    out.string("name", value.name);
    real(out, "value", value.has_value, value.value);
    note(out, "unresolved", value.unresolved);
    field(out, "chain", value.chain);
    field(out, "caveats", value.caveats);
    out.end_object();
}

// Totals by type, as an object: `{"mosfet": 4, "resistor": 2}`
static void write(JsonWriter& out, const std::map<std::string, std::uint64_t>& totals) {
    out.begin_object();
    for (const auto& [type, count] : totals) out.number(type, count);
    out.end_object();
}

// Opens `{"error": {"kind", "message", "suggestions"`; `end_error` closes it.
static void begin_error(JsonWriter& out, const char* kind, const std::string& message,
                        const std::vector<std::string>& suggestions) {
    out.begin_object();
    out.key("error");
    out.begin_object();
    out.string("kind", kind);
    out.string("message", message);
    field(out, "suggestions", suggestions);
}

static std::string end_error(JsonWriter& out) {
    out.end_object();
    out.end_object();
    return out.take();
}

static void write(JsonWriter& out, const ModelCard& card) {
    out.begin_object();
    out.string("name", card.name);
    out.string("type", card.type);
    out.string("def", card.def);
    out.string("scope", card.scope);
    field(out, "loc", card.loc);
    out.number("params_total", card.params_total);
    out.end_object();
}

static void write(JsonWriter& out, const BinRange& range) {
    out.begin_object();
    out.string("name", range.name);
    out.real("value", range.value);
    out.real("min", range.min);
    out.real("max", range.max);
    out.end_object();
}

static void write(JsonWriter& out, const BinChoice& choice) {
    out.begin_object();
    out.string("by", choice.by);
    real(out, "l", choice.has_size, choice.l);
    real(out, "w", choice.has_size, choice.w);
    real(out, "nf", choice.has_size, choice.nf);
    field(out, "ranges", choice.ranges);
    out.number("bins_passed", choice.bins_passed);
    out.end_object();
}

static void write(JsonWriter& out, const Conn& conn) {
    out.begin_object();
    out.string("element", conn.element);
    out.string("kind", conn.kind);
    out.string("pin_role", conn.pin_role);
    note(out, "callee", conn.callee);
    note(out, "node", conn.node);
    out.end_object();
}

static void write(JsonWriter& out, const DspfFile& file) {
    out.begin_object();
    out.string("file", file.file);
    out.string("mode", file.mode);
    note(out, "scope", file.scope);
    note(out, "subckt", file.subckt);
    out.number("nets", file.nets);
    out.number("resistors", file.resistors);
    out.number("capacitors", file.capacitors);
    out.number("unmatched_nets", file.unmatched_nets);
    if (file.nets_below != 0) out.number("nets_below", file.nets_below);
    if (file.nets_not_expanded != 0) out.number("nets_not_expanded", file.nets_not_expanded);
    if (file.has_instance_pins) {
        out.key("instance_pins");
        out.begin_object();
        out.number("records", file.instance_pins.records);
        out.number("resolved", file.instance_pins.resolved);
        out.end_object();
    }
    out.end_object();
}

static void write(JsonWriter& out, const DefParasitics& parasitics) {
    out.begin_object();
    out.number("nets", parasitics.nets);
    out.number("resistors", parasitics.resistors);
    out.number("capacitors", parasitics.capacitors);
    out.end_object();
}

static void write(JsonWriter& out, const Parasitics& parasitics) {
    out.begin_object();
    out.string("file", parasitics.file);
    real(out, "total_cap", parasitics.has_total_cap, parasitics.total_cap);
    out.number("r_count", parasitics.r_count);
    real(out, "r_sum", parasitics.has_r_sum, parasitics.r_sum);
    out.number("c_count", parasitics.c_count);
    real(out, "c_sum", parasitics.has_c_sum, parasitics.c_sum);
    out.number("pins", parasitics.pins);
    field(out, "caveats", parasitics.caveats);
    if (parasitics.from_other_level) {
        out.string("dspf_net", parasitics.dspf_net);
        out.string("dspf_scope", parasitics.dspf_scope);
    }
    out.end_object();
}

static void write(JsonWriter& out, const Hop& hop) {
    out.begin_object();
    out.string("from_scope", hop.from_scope);
    out.string("from_net", hop.from_net);
    out.string("via_instance", hop.via_instance);
    out.string("to_scope", hop.to_scope);
    out.string("to_net", hop.to_net);
    out.string("direction", hop.up ? "up" : "down");
    out.number("depth", hop.depth);
    out.boolean("connectivity_incomplete", hop.connectivity_incomplete);
    out.end_object();
}

static void write(JsonWriter& out, const Summary& answer) {
    out.begin_object();
    out.number("files", answer.files);
    out.number("definitions", answer.definitions);
    out.number("alter_definitions", answer.alter_definitions);
    out.string("root", answer.root);
    out.number("top_level_instances", answer.top_level_instances);
    field_if(out, "expanded_devices", answer.has_expanded, answer.expanded_devices);
    count(out, "expanded_instances", answer.has_expanded, answer.expanded_instances);
    note(out, "expanded_note", answer.expanded_note);
    field(out, "analyses", answer.analyses);
    out.string("parhier", answer.parhier);
    out.number("diagnostics_count", answer.diagnostics_count);
    out.number("errors", answer.errors);
    out.key("missing");
    out.begin_object();
    out.number("files", answer.missing_files);
    out.number("subckts", answer.missing_subckts);
    out.number("models", answer.missing_models);
    out.end_object();
    out.number("alter_runs", answer.alter_runs);
    field_if(out, "expanded_parasitics",
             answer.has_expanded && !answer.expanded_parasitics.empty(),
             answer.expanded_parasitics);
    field(out, "dspf", answer.dspf);
    if (!answer.top_level_connects.empty()) {
        field(out, "top_level_connects", answer.top_level_connects);
    }
    out.end_object();
}

static void write(JsonWriter& out, const SubcktInfo& answer) {
    out.begin_object();
    out.string("name", answer.name);
    field(out, "loc", answer.loc);
    field(out, "ports", answer.ports);
    field(out, "defaults", answer.defaults);
    field(out, "params", answer.params);
    field(out, "funcs", answer.funcs);
    field(out, "devices_by_type", answer.devices_by_type);
    field(out, "children", answer.children);
    out.number("x_lines", answer.x_lines);
    count(out, "copies", answer.has_copies, answer.copies);
    note(out, "copies_note", answer.copies_note);
    field(out, "caveats", answer.caveats);
    field(out, "elements", answer.elements);
    field_if(out, "parasitics", answer.has_parasitics, answer.parasitics);
    if (!answer.connects.empty()) field(out, "connects", answer.connects);
    out.end_object();
}

static void write(JsonWriter& out, const SubcktText& answer) {
    out.begin_object();
    out.string("name", answer.name);
    field(out, "loc", answer.loc);
    out.number("first_line", answer.first_line);
    field(out, "lines", answer.lines);
    field(out, "caveats", answer.caveats);
    out.end_object();
}

static void write(JsonWriter& out, const ElementInfo& answer) {
    out.begin_object();
    out.string("path", answer.path);
    out.string("kind", answer.kind);
    out.string("def", answer.def);
    field(out, "pins", answer.pins);
    note(out, "model", answer.model);
    note(out, "callee", answer.callee);
    note(out, "binds_to", answer.binds_to);
    field(out, "params", answer.params);
    field(out, "loc", answer.loc);
    field(out, "caveats", answer.caveats);
    out.end_object();
}

static void write(JsonWriter& out, const ElementParams& answer) {
    out.begin_object();
    out.string("path", answer.path);
    out.string("kind", answer.kind);
    note(out, "model", answer.model);
    field(out, "params", answer.params);
    field(out, "caveats", answer.caveats);
    out.end_object();
}

static void write(JsonWriter& out, const ModelParams& answer) {
    out.begin_object();
    out.string("path", answer.path);
    out.string("kind", answer.kind);
    out.string("model", answer.model);
    field_if(out, "card", answer.has_card, answer.card);
    note(out, "unresolved", answer.unresolved);
    field_if(out, "selection", answer.has_selection, answer.selection);
    field(out, "params", answer.params);
    field(out, "caveats", answer.caveats);
    out.end_object();
}

std::string to_json(const QueryError& error) {
    JsonWriter out;
    begin_error(out, kind_name(error.kind), error.message, error.suggestions);
    if (error.kind == QueryError::Kind::NotFound) {
        out.string("what", error.what);
        out.string("name", error.name);
    }
    return end_error(out);
}

std::string to_json(const LoadError& error) {
    JsonWriter out;
    begin_error(out, error.kind == LoadError::Kind::Io ? "io" : "no_top_level", error.message, {});
    return end_error(out);
}

std::string internal_error_json(std::string_view what) {
    JsonWriter out;
    begin_error(out, "internal", "internal error: " + std::string(what), {});
    return end_error(out);
}

static void write(JsonWriter& out, const NetInfo& answer) {
    out.begin_object();
    out.string("scope", answer.scope);
    out.string("def", answer.def);
    out.string("net", answer.net);
    out.boolean("is_port", answer.is_port);
    out.boolean("is_global", answer.is_global);
    out.boolean("is_ground", answer.is_ground);
    out.boolean("connectivity_incomplete", answer.connectivity_incomplete);
    field(out, "incomplete_due_to", answer.incomplete_due_to);
    out.number("total", answer.total);
    field(out, "connections", answer.connections);
    field_if(out, "parasitics", answer.has_parasitics, answer.parasitics);
    field(out, "caveats", answer.caveats);
    out.end_object();
}

static void write(JsonWriter& out, const NetTrace& answer) {
    out.begin_object();
    out.string("scope", answer.scope);
    out.string("net", answer.net);
    field(out, "hops", answer.hops);
    out.boolean("truncated", answer.truncated);
    out.boolean("connectivity_incomplete", answer.connectivity_incomplete);
    field(out, "incomplete_due_to", answer.incomplete_due_to);
    field(out, "caveats", answer.caveats);
    out.end_object();
}

static void write(JsonWriter& out, const LoopTarget& target) {
    out.begin_object();
    out.string("kind", target.kind);
    out.string("name", target.name);
    out.end_object();
}

static void write(JsonWriter& out, const LoopRow& loop) {
    out.begin_object();
    out.string("kind", loop.kind);
    field(out, "changes", loop.changes);
    out.number("points", loop.points);
    field(out, "first", loop.first);
    field(out, "last", loop.last);
    if (!loop.rows.empty()) field(out, "rows", loop.rows);
    if (!loop.block.empty()) {
        out.key("block");
        out.begin_object();
        out.string("name", loop.block);
        field(out, "loc", loop.block_loc);
        out.end_object();
    }
    out.end_object();
}

static void write(JsonWriter& out, const AnalysisRow::Interval& interval) {
    out.begin_object();
    out.real("step", interval.step);
    out.real("stop", interval.stop);
    out.end_object();
}

// An `op` has `times`, a `tran` has `intervals`, `start` and `uic`.
static void write(JsonWriter& out, const AnalysisRow& row) {
    out.begin_object();
    out.string("kind", row.kind);
    out.string("text", row.text);
    field(out, "loc", row.loc);
    if (row.kind == "op") field(out, "times", row.times);
    if (row.kind == "tran") {
        field(out, "intervals", row.intervals);
        out.real("start", row.start);
        out.boolean("uic", row.uic);
    }
    field(out, "loops", row.loops);
    out.end_object();
}

static void write(JsonWriter& out, const OutputRow& row) {
    out.begin_object();
    out.string("command", row.command);
    out.string("analysis", row.analysis);
    field(out, "variables", row.variables);
    field(out, "loc", row.loc);
    out.end_object();
}

// A value is a number, or the text of one that only the simulation has.
static void write(JsonWriter& out, const MeasureRow::Part& part) {
    out.begin_object();
    out.string("kind", part.kind);
    field(out, "variables", part.variables);
    out.key("values");
    out.begin_object();
    for (const MeasureNumber& value : part.values) {
        if (value.expression.empty()) {
            out.real(value.name, value.value);
        } else {
            out.string(value.name, value.expression);
        }
    }
    out.end_object();
    out.end_object();
}

static void write(JsonWriter& out, const MeasureRow& row) {
    out.begin_object();
    out.string("result", row.result);
    out.string("analysis", row.analysis);
    if (row.continuous) out.boolean("continuous", true);
    field(out, "parts", row.parts);
    out.string("text", row.text);
    field(out, "loc", row.loc);
    out.end_object();
}

static void write(JsonWriter& out, const Analyses& answer) {
    out.begin_object();
    field(out, "temperatures", answer.temperatures);
    field(out, "analyses", answer.analyses);
    field(out, "outputs", answer.outputs);
    field(out, "measures", answer.measures);
    field(out, "caveats", answer.caveats);
    out.end_object();
}

// The answers about signals are for a reader who pays for each letter: a field that is empty, or
// false, is left out.
static void field_of_text(JsonWriter& out, const char* name, const std::string& text) {
    if (!text.empty()) out.string(name, text);
}

static void field_of_range(JsonWriter& out, const std::string& range, std::size_t count) {
    if (range.empty()) return;
    out.string("for", range);
    out.number("count", count);
}

// Pins with their nets, as one object. A cell can have two ports of one name (`.subckt dup p p q`):
// the name is there once, with the nets of both
static void field_of_pins(JsonWriter& out, const char* name,
                          const std::vector<std::pair<std::string, std::string>>& pins) {
    out.key(name);
    out.begin_object();
    std::unordered_map<std::string_view, std::string> nets;
    for (const auto& [pin, net] : pins) {
        std::string& all = nets[pin];
        all += (all.empty() ? "" : ", ") + net;
    }
    for (const auto& [pin, net] : pins) {
        const auto all = nets.find(pin);
        if (all == nets.end()) continue; // (it is there)
        out.string(pin, all->second);
        nets.erase(all);
    }
    out.end_object();
}

static void write(JsonWriter& out, const SignalRow& row) {
    out.begin_object();
    out.number("step", row.step);
    out.string("net", row.net);
    field_of_text(out, "by", row.by);
    field_of_text(out, "cell", row.cell);
    field_of_text(out, "pin", row.pin);
    field_of_text(out, "through", row.through);
    if (row.is_register) out.boolean("register", true);
    if (!row.holds.empty()) field(out, "holds", row.holds);
    if (row.inverts) out.boolean("inverts", true);
    field_of_pins(out, "from", row.from);
    field_of_range(out, row.range, row.count);
    out.end_object();
}

static void write(JsonWriter& out, const SignalEnds& ends) {
    out.begin_object();
    out.string("end", ends.end);
    out.number("count", ends.count);
    field(out, "at", ends.at);
    out.end_object();
}

static void write(JsonWriter& out, const SignalTraceInfo& answer) {
    const bool is_path = answer.direction == "path";
    out.begin_object();
    out.string("net", answer.net);
    out.string("direction", answer.direction);
    if (is_path) {
        out.string("to", answer.to);
        out.boolean("found", answer.is_found);
        if (answer.has_sense) out.boolean("inverts", answer.inverts);
    }
    field(out, "steps", answer.steps);
    out.number("all_steps", answer.all_steps);
    if (!is_path) {
        field(out, "ends", answer.ends);
        field(out, "supplies", answer.supplies);
    }
    out.boolean("truncated", answer.truncated);
    field(out, "caveats", answer.caveats);
    out.end_object();
}

static void write(JsonWriter& out, const NetPins& pins) {
    out.begin_object();
    field_of_text(out, "kind", pins.kind);
    field_of_text(out, pins.kind.empty() ? "cell" : "model", pins.model);
    out.string("pin", pins.pin);
    out.number("count", pins.count);
    if (pins.drives) out.boolean("drives", true);
    out.string("first", pins.first);
    out.end_object();
}

static void write(JsonWriter& out, const NetPart& part) {
    out.begin_object();
    out.string("name", part.name);
    field_of_text(out, "kind", part.kind);
    field_of_text(out, part.kind.empty() ? "cell" : "model", part.model);
    field_of_text(out, "pin", part.pin);
    out.number("pins", part.pins);
    field_of_text(out, "for", part.range);
    if (part.count > 1) out.number("count", part.count);
    out.end_object();
}

static void write(JsonWriter& out, const NetSummary& answer) {
    out.begin_object();
    out.string("net", answer.net);
    field_of_text(out, "supply", answer.supply);
    if (!answer.names.empty()) field(out, "names", answer.names);
    out.number("pins", answer.pins);
    if (answer.wires > 0) out.number("wires", answer.wires);
    if (answer.has_outside) out.number("outside", answer.outside);
    field(out, "devices", answer.devices);
    field(out, "cells", answer.cells);
    out.string("level", answer.level);
    field(out, "parts", answer.parts);
    field(out, "caveats", answer.caveats);
    out.end_object();
}

static void field_of_values(JsonWriter& out, const char* name,
                            const std::vector<DeviceValue>& values) {
    out.key(name);
    out.begin_object();
    for (const DeviceValue& value : values) {
        if (!value.list.empty()) {
            field(out, value.name.c_str(), value.list);
        } else if (value.is_number) {
            out.real(value.name, value.number);
        } else {
            out.string(value.name, value.text);
        }
    }
    out.end_object();
}

static void write(JsonWriter& out, const LevelKind& kind) {
    out.begin_object();
    field_of_text(out, "kind", kind.kind);
    field_of_text(out, kind.kind.empty() ? "cell" : "model", kind.model);
    out.number("count", kind.count);
    if (kind.transistors > 0) out.number("transistors", kind.transistors);
    out.end_object();
}

static void write(JsonWriter& out, const LevelLine& line) {
    out.begin_object();
    out.string("name", line.name);
    field_of_text(out, "kind", line.kind);
    field_of_text(out, line.kind.empty() ? "cell" : "model", line.model);
    for (const PinGroup& group : line.pins) field_of_pins(out, group.role.c_str(), group.pins);
    if (!line.params.empty()) field_of_values(out, "params", line.params);
    field_of_range(out, line.range, line.count);
    out.end_object();
}

static void write(JsonWriter& out, const LevelInfo& answer) {
    out.begin_object();
    out.string("path", answer.path);
    out.string("cell", answer.cell);
    out.number("transistors", answer.transistors);
    out.number("nets", answer.nets);
    out.key("ports");
    out.begin_object();
    for (const PinGroup& group : answer.ports) field_of_pins(out, group.role.c_str(), group.pins);
    out.end_object();
    field(out, "kinds", answer.kinds);
    if (answer.wire_resistors + answer.wire_capacitors > 0) {
        out.number("wire_resistors", answer.wire_resistors);
        out.number("wire_capacitors", answer.wire_capacitors);
    }
    field(out, "lines", answer.lines);
    out.number("all_lines", answer.all_lines);
    field(out, "caveats", answer.caveats);
    out.end_object();
}

static void write(JsonWriter& out, const DeviceRow& row) {
    out.begin_object();
    out.string("path", row.path);
    out.string("kind", row.kind);
    field(out, "nodes", row.nodes);
    if (!row.pins.empty()) field(out, "pins", row.pins);
    note(out, "model", row.model);
    note(out, "model_type", row.model_type);
    out.real("m", row.m);
    field_of_values(out, "params", row.params);
    if (!row.function.empty()) out.string("function", row.function);
    if (!row.form.empty()) out.string("form", row.form);
    if (!row.values.empty()) field(out, "values", row.values);
    if (row.denominator > 0) out.number("denominator", row.denominator);
    if (!row.controls.empty()) {
        out.key("controls");
        out.begin_array();
        for (const std::string& name : row.controls) {
            if (name.empty()) {
                out.null();
            } else {
                out.string(name);
            }
        }
        out.end_array();
    }
    out.end_object();
}

static void write(JsonWriter& out, const Devices& answer) {
    out.begin_object();
    if (!answer.nets.empty()) field(out, "nets", answer.nets);
    field(out, "devices", answer.devices);
    field(out, "caveats", answer.caveats);
    out.end_object();
}

template <class T>
static std::string written(const T& answer) {
    JsonWriter out;
    write(out, answer);
    return out.take();
}

std::string to_json(const Paged<SubcktRow>& answer) { return written(answer); }
std::string to_json(const Paged<InstanceRef>& answer) { return written(answer); }
std::string to_json(const Paged<DiagnosticRow>& answer) { return written(answer); }
std::string to_json(const Summary& answer) { return written(answer); }
std::string to_json(const SubcktInfo& answer) { return written(answer); }
std::string to_json(const SubcktText& answer) { return written(answer); }
std::string to_json(const ElementInfo& answer) { return written(answer); }
std::string to_json(const ElementParams& answer) { return written(answer); }
std::string to_json(const ModelParams& answer) { return written(answer); }
std::string to_json(const NetInfo& answer) { return written(answer); }
std::string to_json(const NetTrace& answer) { return written(answer); }
std::string to_json(const SignalTraceInfo& answer) { return written(answer); }
std::string to_json(const NetSummary& answer) { return written(answer); }
std::string to_json(const LevelInfo& answer) { return written(answer); }
std::string to_json(const Analyses& answer) { return written(answer); }
std::string to_json(const Devices& answer) { return written(answer); }
std::string to_json(const Resolved& answer) { return written(answer); }

} // namespace spice::query
