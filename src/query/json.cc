#include "query/json.h"

#include <cmath>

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

// ----------------------------------------------------------- the answers

namespace {

// The parts of the answers: each has a `write`. They are declared here,
// before the lists that hold them.
void write(JsonWriter& out, const std::string& text);
void write(JsonWriter& out, const Loc& loc);
void write(JsonWriter& out, const NameText& item);
void write(JsonWriter& out, const SubcktRow& row);
void write(JsonWriter& out, const InstanceRef& ref);
void write(JsonWriter& out, const DiagnosticRow& item);
void write(JsonWriter& out, const ConnectStatement& statement);
void write(JsonWriter& out, const DeviceGroup& group);
void write(JsonWriter& out, const ChildCall& call);
void write(JsonWriter& out, const ElementBrief& element);
void write(JsonWriter& out, const PinNet& pin);
void write(JsonWriter& out, const ChainStep& step);
void write(JsonWriter& out, const Resolved& value);
void write(JsonWriter& out, const BinRange& range);
void write(JsonWriter& out, const Conn& conn);
void write(JsonWriter& out, const DspfFile& file);
void write(JsonWriter& out, const DefParasitics& parasitics);
void write(JsonWriter& out, const Parasitics& parasitics);
void write(JsonWriter& out, const Hop& hop);

template <class T>
void write(JsonWriter& out, const std::vector<T>& items) {
    out.begin_array();
    for (const T& item : items) write(out, item);
    out.end_array();
}

template <class T>
void write(JsonWriter& out, const Paged<T>& page) {
    out.begin_object();
    out.key("items");
    write(out, page.items);
    out.key("total");
    out.number(page.total);
    out.key("next_cursor");
    if (page.has_next) {
        out.string(page.next_cursor);
    } else {
        out.null();
    }
    out.end_object();
}

void write(JsonWriter& out, const std::string& text) { out.string(text); }

void write(JsonWriter& out, const Loc& loc) {
    out.begin_object();
    out.key("file");
    out.string(loc.file);
    out.key("line");
    out.number(loc.line);
    out.end_object();
}

// A number that an answer may not have: `null` then
void write_count(JsonWriter& out, bool has_count, std::uint64_t count) {
    if (has_count) {
        out.number(count);
    } else {
        out.null();
    }
}

// A value that an answer may not have: `null` then
void write_value(JsonWriter& out, bool has_value, double value) {
    if (has_value) {
        out.real(value);
    } else {
        out.null();
    }
}

// A note that an answer may not have (an empty text): `null` then
void write_note(JsonWriter& out, const std::string& note) {
    if (note.empty()) {
        out.null();
    } else {
        out.string(note);
    }
}

void write(JsonWriter& out, const NameText& item) {
    out.begin_object();
    out.key("name");
    out.string(item.name);
    out.key("text");
    out.string(item.text);
    out.end_object();
}

void write(JsonWriter& out, const SubcktRow& row) {
    out.begin_object();
    out.key("name");
    out.string(row.name);
    out.key("ports");
    out.number(row.ports);
    out.key("devices");
    out.number(row.devices);
    out.key("x_lines");
    write_count(out, row.has_x_lines, row.x_lines);
    out.key("copies");
    write_count(out, row.has_copies, row.copies);
    out.key("copies_note");
    write_note(out, row.copies_note);
    out.key("loc");
    write(out, row.loc);
    out.end_object();
}

void write(JsonWriter& out, const InstanceRef& ref) {
    out.begin_object();
    out.key("parent");
    out.string(ref.parent);
    out.key("instance");
    out.string(ref.instance);
    out.key("loc");
    write(out, ref.loc);
    out.key("overrides");
    write(out, ref.overrides);
    out.key("m");
    if (ref.has_m) {
        out.string(ref.m);
    } else {
        out.null();
    }
    out.key("copies");
    write_count(out, ref.has_copies, ref.copies);
    out.key("caveats");
    write(out, ref.caveats);
    out.end_object();
}

void write(JsonWriter& out, const DiagnosticRow& item) {
    out.begin_object();
    out.key("level");
    out.string(item.level);
    out.key("code");
    out.string(item.code);
    out.key("message");
    out.string(item.message);
    out.key("loc");
    if (item.has_loc) {
        write(out, item.loc);
    } else {
        out.null();
    }
    out.end_object();
}

void write(JsonWriter& out, const ConnectStatement& statement) {
    out.begin_object();
    out.key("node1");
    out.string(statement.node1);
    out.key("node2");
    out.string(statement.node2);
    out.key("loc");
    write(out, statement.loc);
    out.key("alter");
    write_count(out, statement.alter != 0, statement.alter);
    out.key("in_if");
    out.boolean(statement.in_if);
    out.end_object();
}

void write(JsonWriter& out, const DeviceGroup& group) {
    out.begin_object();
    out.key("type");
    out.string(group.type);
    out.key("count");
    out.number(group.count);
    out.key("models");
    write(out, group.models);
    out.end_object();
}

void write(JsonWriter& out, const ChildCall& call) {
    out.begin_object();
    out.key("subckt");
    out.string(call.subckt);
    out.key("x_lines");
    out.number(call.x_lines);
    out.key("binds_to");
    if (call.analysed) {
        write(out, call.binds_to);
    } else {
        out.null();
    }
    out.key("unresolved");
    if (call.analysed) {
        out.boolean(call.unresolved);
    } else {
        out.null();
    }
    out.end_object();
}

void write(JsonWriter& out, const ElementBrief& element) {
    out.begin_object();
    out.key("name");
    out.string(element.name);
    out.key("kind");
    out.string(element.kind);
    out.key("model");
    write_note(out, element.model);
    out.key("callee");
    write_note(out, element.callee);
    out.key("loc");
    write(out, element.loc);
    out.end_object();
}

void write(JsonWriter& out, const PinNet& pin) {
    out.begin_object();
    out.key("role");
    out.string(pin.role);
    out.key("net");
    out.string(pin.net);
    if (!pin.joined_net.empty()) {
        out.key("joined_net");
        out.string(pin.joined_net);
    }
    out.end_object();
}

// Totals by type, as an object: `{"mosfet": 4, "resistor": 2}`
const char* kind_name(StepKind kind) {
    switch (kind) {
    case StepKind::InstanceOverride: return "InstanceOverride";
    case StepKind::LocalParam: return "LocalParam";
    case StepKind::SubcktDefault: return "SubcktDefault";
    case StepKind::GlobalParam: return "GlobalParam";
    case StepKind::ParamFunction: return "ParamFunction";
    case StepKind::ElementParam: return "ElementParam";
    case StepKind::ModelParam: return "ModelParam";
    case StepKind::Builtin: return "Builtin";
    }
    return "";
}

void write(JsonWriter& out, const ChainStep& step) {
    out.begin_object();
    out.key("kind");
    out.string(kind_name(step.kind));
    out.key("scope");
    out.string(step.scope);
    out.key("name");
    out.string(step.name);
    out.key("text");
    out.string(step.text);
    out.key("value");
    write_value(out, step.has_value, step.value);
    out.key("loc");
    if (step.has_loc) {
        write(out, step.loc);
    } else {
        out.null();
    }
    out.end_object();
}

void write(JsonWriter& out, const Resolved& value) {
    out.begin_object();
    out.key("name");
    out.string(value.name);
    out.key("value");
    write_value(out, value.has_value, value.value);
    out.key("unresolved");
    write_note(out, value.unresolved);
    out.key("chain");
    write(out, value.chain);
    out.key("caveats");
    write(out, value.caveats);
    out.end_object();
}

void write_totals(JsonWriter& out, const std::vector<TypeTotal>& totals) {
    out.begin_object();
    for (const TypeTotal& total : totals) {
        out.key(total.type);
        out.number(total.count);
    }
    out.end_object();
}

// Opens `{"error": {"kind": kind, "message": message, "suggestions":
// [...]`: `end_error` closes it.
void begin_error(JsonWriter& out, const char* kind, const std::string& message,
                 const std::vector<std::string>& suggestions) {
    out.begin_object();
    out.key("error");
    out.begin_object();
    out.key("kind");
    out.string(kind);
    out.key("message");
    out.string(message);
    out.key("suggestions");
    write(out, suggestions);
}

std::string end_error(JsonWriter& out) {
    out.end_object();
    out.end_object();
    return out.take();
}

// A page of a list as the whole answer
template <class T>
std::string page_json(const Paged<T>& page) {
    JsonWriter out;
    write(out, page);
    return out.take();
}

// The card of an answer; `null` when it has none
void write_card(JsonWriter& out, bool has_card, const ModelCard& card) {
    if (!has_card) {
        out.null();
        return;
    }
    out.begin_object();
    out.key("name");
    out.string(card.name);
    out.key("type");
    out.string(card.type);
    out.key("def");
    out.string(card.def);
    out.key("scope");
    out.string(card.scope);
    out.key("loc");
    write(out, card.loc);
    out.key("params_total");
    out.number(card.params_total);
    out.end_object();
}

void write(JsonWriter& out, const BinRange& range) {
    out.begin_object();
    out.key("name");
    out.string(range.name);
    out.key("value");
    out.real(range.value);
    out.key("min");
    out.real(range.min);
    out.key("max");
    out.real(range.max);
    out.end_object();
}

// How the card of a MOSFET was chosen; `null` for another element
void write_selection(JsonWriter& out, bool has_selection, const BinChoice& choice) {
    if (!has_selection) {
        out.null();
        return;
    }
    out.begin_object();
    out.key("by");
    out.string(choice.by);
    out.key("l");
    write_value(out, choice.has_l, choice.l);
    out.key("w");
    write_value(out, choice.has_w, choice.w);
    out.key("nf");
    write_value(out, choice.has_nf, choice.nf);
    out.key("ranges");
    write(out, choice.ranges);
    out.key("bins_passed");
    out.number(choice.bins_passed);
    out.end_object();
}

void write(JsonWriter& out, const Conn& conn) {
    out.begin_object();
    out.key("element");
    out.string(conn.element);
    out.key("kind");
    out.string(conn.kind);
    out.key("pin_role");
    out.string(conn.pin_role);
    out.key("callee");
    write_note(out, conn.callee);
    out.key("node");
    write_note(out, conn.node);
    out.end_object();
}

void write(JsonWriter& out, const DspfFile& file) {
    out.begin_object();
    out.key("file");
    out.string(file.file);
    out.key("mode");
    out.string(file.mode);
    out.key("scope");
    write_note(out, file.scope);
    out.key("subckt");
    write_note(out, file.subckt);
    out.key("nets");
    out.number(file.nets);
    out.key("resistors");
    out.number(file.resistors);
    out.key("capacitors");
    out.number(file.capacitors);
    out.key("unmatched_nets");
    out.number(file.unmatched_nets);
    if (file.nets_below != 0) {
        out.key("nets_below");
        out.number(file.nets_below);
    }
    if (file.nets_not_expanded != 0) {
        out.key("nets_not_expanded");
        out.number(file.nets_not_expanded);
    }
    if (file.has_instance_pins) {
        out.key("instance_pins");
        out.begin_object();
        out.key("records");
        out.number(file.instance_pins.records);
        out.key("resolved");
        out.number(file.instance_pins.resolved);
        out.end_object();
    }
    out.end_object();
}

void write(JsonWriter& out, const DefParasitics& parasitics) {
    out.begin_object();
    out.key("nets");
    out.number(parasitics.nets);
    out.key("resistors");
    out.number(parasitics.resistors);
    out.key("capacitors");
    out.number(parasitics.capacitors);
    out.end_object();
}

void write(JsonWriter& out, const Parasitics& parasitics) {
    out.begin_object();
    out.key("file");
    out.string(parasitics.file);
    out.key("total_cap");
    write_value(out, parasitics.has_total_cap, parasitics.total_cap);
    out.key("r_count");
    out.number(parasitics.r_count);
    out.key("r_sum");
    write_value(out, parasitics.has_r_sum, parasitics.r_sum);
    out.key("c_count");
    out.number(parasitics.c_count);
    out.key("c_sum");
    write_value(out, parasitics.has_c_sum, parasitics.c_sum);
    out.key("pins");
    out.number(parasitics.pins);
    out.key("caveats");
    write(out, parasitics.caveats);
    if (parasitics.from_other_level) {
        out.key("dspf_net");
        out.string(parasitics.dspf_net);
        out.key("dspf_scope");
        out.string(parasitics.dspf_scope);
    }
    out.end_object();
}

void write(JsonWriter& out, const Hop& hop) {
    out.begin_object();
    out.key("from_scope");
    out.string(hop.from_scope);
    out.key("from_net");
    out.string(hop.from_net);
    out.key("via_instance");
    out.string(hop.via_instance);
    out.key("to_scope");
    out.string(hop.to_scope);
    out.key("to_net");
    out.string(hop.to_net);
    out.key("direction");
    out.string(hop.up ? "up" : "down");
    out.key("depth");
    out.number(hop.depth);
    out.key("connectivity_incomplete");
    out.boolean(hop.connectivity_incomplete);
    out.end_object();
}

} // namespace

std::string to_json(const Paged<SubcktRow>& answer) { return page_json(answer); }
std::string to_json(const Paged<InstanceRef>& answer) { return page_json(answer); }
std::string to_json(const Paged<DiagnosticRow>& answer) { return page_json(answer); }

std::string to_json(const Summary& answer) {
    JsonWriter out;
    out.begin_object();
    out.key("files");
    out.number(answer.files);
    out.key("definitions");
    out.number(answer.definitions);
    out.key("alter_definitions");
    out.number(answer.alter_definitions);
    out.key("root");
    out.string(answer.root);
    out.key("top_level_instances");
    out.number(answer.top_level_instances);
    out.key("expanded_devices");
    if (answer.has_expanded) {
        write_totals(out, answer.expanded_devices);
    } else {
        out.null();
    }
    out.key("expanded_instances");
    write_count(out, answer.has_expanded, answer.expanded_instances);
    out.key("expanded_note");
    write_note(out, answer.expanded_note);
    out.key("parhier");
    out.string(answer.parhier);
    out.key("diagnostics_count");
    out.number(answer.diagnostics_count);
    out.key("errors");
    out.number(answer.errors);
    out.key("alter_runs");
    out.number(answer.alter_runs);
    out.key("expanded_parasitics");
    if (answer.has_expanded && !answer.expanded_parasitics.empty()) {
        write_totals(out, answer.expanded_parasitics);
    } else {
        out.null();
    }
    out.key("dspf");
    write(out, answer.dspf);
    if (!answer.top_level_connects.empty()) {
        out.key("top_level_connects");
        write(out, answer.top_level_connects);
    }
    out.end_object();
    return out.take();
}

std::string to_json(const SubcktInfo& answer) {
    JsonWriter out;
    out.begin_object();
    out.key("name");
    out.string(answer.name);
    out.key("loc");
    write(out, answer.loc);
    out.key("ports");
    write(out, answer.ports);
    out.key("defaults");
    write(out, answer.defaults);
    out.key("params");
    write(out, answer.params);
    out.key("funcs");
    write(out, answer.funcs);
    out.key("devices_by_type");
    write(out, answer.devices_by_type);
    out.key("children");
    write(out, answer.children);
    out.key("x_lines");
    write_count(out, answer.has_x_lines, answer.x_lines);
    out.key("copies");
    write_count(out, answer.has_copies, answer.copies);
    out.key("copies_note");
    write_note(out, answer.copies_note);
    out.key("caveats");
    write(out, answer.caveats);
    out.key("elements");
    write(out, answer.elements);
    out.key("parasitics");
    if (answer.has_parasitics) {
        write(out, answer.parasitics);
    } else {
        out.null();
    }
    if (!answer.connects.empty()) {
        out.key("connects");
        write(out, answer.connects);
    }
    out.end_object();
    return out.take();
}

std::string to_json(const SubcktText& answer) {
    JsonWriter out;
    out.begin_object();
    out.key("name");
    out.string(answer.name);
    out.key("loc");
    write(out, answer.loc);
    out.key("first_line");
    out.number(answer.first_line);
    out.key("lines");
    write(out, answer.lines);
    out.key("caveats");
    write(out, answer.caveats);
    out.end_object();
    return out.take();
}

std::string to_json(const ElementInfo& answer) {
    JsonWriter out;
    out.begin_object();
    out.key("path");
    out.string(answer.path);
    out.key("kind");
    out.string(answer.kind);
    out.key("def");
    out.string(answer.def);
    out.key("pins");
    write(out, answer.pins);
    out.key("model");
    write_note(out, answer.model);
    out.key("callee");
    write_note(out, answer.callee);
    out.key("binds_to");
    write_note(out, answer.binds_to);
    out.key("params");
    write(out, answer.params);
    out.key("loc");
    write(out, answer.loc);
    out.key("caveats");
    write(out, answer.caveats);
    out.end_object();
    return out.take();
}

std::string to_json(const Resolved& answer) {
    JsonWriter out;
    write(out, answer);
    return out.take();
}

std::string to_json(const ElementParams& answer) {
    JsonWriter out;
    out.begin_object();
    out.key("path");
    out.string(answer.path);
    out.key("kind");
    out.string(answer.kind);
    out.key("model");
    write_note(out, answer.model);
    out.key("params");
    write(out, answer.params);
    out.key("caveats");
    write(out, answer.caveats);
    out.end_object();
    return out.take();
}

std::string to_json(const ModelParams& answer) {
    JsonWriter out;
    out.begin_object();
    out.key("path");
    out.string(answer.path);
    out.key("kind");
    out.string(answer.kind);
    out.key("model");
    out.string(answer.model);
    out.key("card");
    write_card(out, answer.has_card, answer.card);
    out.key("unresolved");
    write_note(out, answer.unresolved);
    out.key("selection");
    write_selection(out, answer.has_selection, answer.selection);
    out.key("params");
    write(out, answer.params);
    out.key("caveats");
    write(out, answer.caveats);
    out.end_object();
    return out.take();
}

std::string to_json(const QueryError& error) {
    JsonWriter out;
    begin_error(out, kind_name(error.kind), error.message, error.suggestions);
    if (error.kind == QueryError::Kind::NotFound) {
        out.key("what");
        out.string(error.what);
        out.key("name");
        out.string(error.name);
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

std::string to_json(const NetInfo& answer) {
    JsonWriter out;
    out.begin_object();
    out.key("scope");
    out.string(answer.scope);
    out.key("def");
    out.string(answer.def);
    out.key("net");
    out.string(answer.net);
    out.key("is_port");
    out.boolean(answer.is_port);
    out.key("is_global");
    out.boolean(answer.is_global);
    out.key("is_ground");
    out.boolean(answer.is_ground);
    out.key("connectivity_incomplete");
    out.boolean(answer.connectivity_incomplete);
    out.key("incomplete_due_to");
    write(out, answer.incomplete_due_to);
    out.key("total");
    out.number(answer.total);
    out.key("connections");
    write(out, answer.connections);
    out.key("parasitics");
    if (answer.has_parasitics) {
        write(out, answer.parasitics);
    } else {
        out.null();
    }
    out.key("caveats");
    write(out, answer.caveats);
    out.end_object();
    return out.take();
}

std::string to_json(const NetTrace& answer) {
    JsonWriter out;
    out.begin_object();
    out.key("scope");
    out.string(answer.scope);
    out.key("net");
    out.string(answer.net);
    out.key("hops");
    write(out, answer.hops);
    out.key("truncated");
    out.boolean(answer.truncated);
    out.key("connectivity_incomplete");
    out.boolean(answer.connectivity_incomplete);
    out.key("incomplete_due_to");
    write(out, answer.incomplete_due_to);
    out.key("caveats");
    write(out, answer.caveats);
    out.end_object();
    return out.take();
}

} // namespace spice::query
