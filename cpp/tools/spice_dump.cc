// spice_dump [options] deck.sp [more files...]
//
// Prints the parse of a netlist, one record a line, in the netlist order of
// each level. The Rust parser of this repository has a tool that prints the
// same lines (`examples/dump_parse.rs`), and `tests/parity.py` compares the
// two: that is the test of this parser.
//
// This file is also the shortest example of how to walk a Deck.
//
// Options:
//   --title notdot|auto|yes|no   how line 1 of a top file is read (default notdot)
//   --skip-prot                  do not read the text of `.prot` regions
//   --lib-override FILE:FROM:TO  load the section TO where `.lib FILE FROM` is called
//   --threads N                  the number of threads (default: one a processor)
//
// The format:
//   a text of the file is  <line>:<start>:"<text>"
//   a number is            #<the 16 hex digits of its bits>
//   an expression is       '<text of the file>'
//   a missing item is      -
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "spice/parser.h"

namespace {

using namespace spice;
using std::string;
using std::string_view;

// `s` with the characters that would break a line or a quoted text escaped
string escape(string_view s) {
    string out;
    for (char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: out.push_back(c);
        }
    }
    return out;
}

string quoted(string_view s) { return "\"" + escape(s) + "\""; }

string file_name(const SourceFile& file) {
    string name = quoted(file.path);
    if (!file.section.empty()) name += " section " + quoted(file.section);
    return name;
}

string number(double value) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof bits);
    char text[32];
    std::snprintf(text, sizeof text, "#%016" PRIx64, bits);
    return text;
}

string pos(Pos p) {
    if (!p.is_set()) return "-";
    return std::to_string(p.line) + ":" + std::to_string(p.start);
}

const char* model_type_name(ModelType type) {
    switch (type) {
    case ModelType::Amp: return "AMP";
    case ModelType::C: return "C";
    case ModelType::Core: return "CORE";
    case ModelType::D: return "D";
    case ModelType::L: return "L";
    case ModelType::Njf: return "NJF";
    case ModelType::Nmos: return "NMOS";
    case ModelType::Npn: return "NPN";
    case ModelType::Opt: return "OPT";
    case ModelType::Pjf: return "PJF";
    case ModelType::Pmos: return "PMOS";
    case ModelType::Pnp: return "PNP";
    case ModelType::R: return "R";
    case ModelType::U: return "U";
    case ModelType::W: return "W";
    case ModelType::S: return "S";
    case ModelType::Unknown: break;
    }
    return "?";
}

// `items` printed by `print`, with a space between them
template <class Items, class Print>
string join(const Items& items, Print print) {
    string out;
    for (const auto& item : items) {
        if (!out.empty()) out.push_back(' ');
        out += print(item);
    }
    return out;
}

// The printer of one file
class Dump {
  public:
    Dump(const Deck& deck, const SourceFile& file, string& out)
        : deck_(deck), file_(file), out_(out) {}

    void file() {
        out_ += "file " + file_name(file_) + "\n";
        if (file_.has_title_info) {
            const TitleLineInfo& info = file_.title_info;
            line(1, "title-line skipped=" + string(info.skipped ? "true" : "false") + " line=1:0+" +
                        std::to_string(info.line.len) + " " + quoted(info.message));
        }
        if (file_.has_after_end) {
            const AfterEnd& end = file_.after_end;
            line(1, "after-end line=" + std::to_string(end.line) +
                        " start=" + std::to_string(end.start) +
                        " lines=" + std::to_string(end.lines));
        }
        if (file_.non_utf8_line != 0) line(1, "non-utf8 line=" + std::to_string(file_.non_utf8_line));
        if (file_.title.is_set()) line(1, "title " + span(file_.title));
        level(1, file_.root);
    }

  private:
    void line(std::size_t depth, const string& text) {
        out_.append(depth * 2, ' ');
        out_ += text;
        out_.push_back('\n');
    }

    // ------------------------------------------------------------ items

    string span(Span s) const {
        return std::to_string(s.line) + ":" + std::to_string(s.start) + ":" +
               quoted(text_of(file_.text, s));
    }
    string opt_span(Span s) const { return s.is_set() ? span(s) : "-"; }
    string spans(const std::vector<Span>& list) const {
        return "(" + join(list, [&](Span s) { return span(s); }) + ")";
    }

    string value(const Value& v) const {
        if (v.is_number()) return number(v.as_number());
        return "'" + span(v.as_expr()) + "'";
    }
    string opt_value(const Value& v) const { return v.is_set() ? value(v) : "-"; }

    string kv(const KeyValue& item) const { return span(item.key) + "=" + value(item.value); }
    string kvs(const std::vector<KeyValue>& params) const {
        return "[" + join(params, [&](const KeyValue& item) { return kv(item); }) + "]";
    }

    string text_value(const TextValue& v) const { return span(v.text) + ":" + value(v.value); }
    string opt_text_value(const TextValue& v) const { return v.is_set() ? text_value(v) : "-"; }
    string positional(const std::vector<TextValue>& values) const {
        return "<" + join(values, [&](const TextValue& v) { return text_value(v); }) + ">";
    }

    // --------------------------------------------------------- elements

    string passive(const char* letter, const Passive& e) const {
        return string("elem ") + letter + " " + span(e.name) + " nodes=" + spans({e.n1, e.n2}) +
               " model=" + opt_span(e.model) + " value=" + opt_value(e.value) +
               " pos=" + positional(e.positional) + " params=" + kvs(e.params);
    }

    string source(const char* letter, const Source& e) const {
        string func = "-";
        if (e.func_name.is_set()) func = span(e.func_name) + "{" + span(e.func_args) + "}";
        return string("elem ") + letter + " " + span(e.name) + " nodes=" + spans({e.n1, e.n2}) +
               " dc=" + opt_text_value(e.dc) + " ac=" + opt_text_value(e.ac_mag) +
               " phase=" + opt_text_value(e.ac_phase) + " func=" + func +
               " params=" + kvs(e.params);
    }

    string mosfet(const Mosfet& e) const {
        std::vector<Span> nodes = {e.nd, e.ng, e.ns};
        if (e.nb.is_set()) nodes.push_back(e.nb);
        return "elem M " + span(e.name) + " nodes=" + spans(nodes) +
               " extra=" + spans(e.extra_nodes) + " model=" + span(e.model) +
               " pos=" + positional(e.positional) + " params=" + kvs(e.params);
    }

    string bjt(const Bjt& e) const {
        std::vector<Span> nodes = {e.nc, e.nb, e.ne};
        if (e.ns.is_set()) nodes.push_back(e.ns);
        return "elem Q " + span(e.name) + " nodes=" + spans(nodes) + " model=" + span(e.model) +
               " pos=" + positional(e.positional) + " params=" + kvs(e.params);
    }

    string diode(const Diode& e) const {
        return "elem D " + span(e.name) + " nodes=" + spans({e.nplus, e.nminus}) +
               " model=" + span(e.model) + " pos=" + positional(e.positional) +
               " params=" + kvs(e.params);
    }

    string subckt_call(const SubcktCall& e) const {
        return "elem X " + span(e.name) + " nodes=" + spans(e.nodes) +
               " subckt=" + span(e.subckt) + " params=" + kvs(e.params);
    }

    string controlled(const ControlledSource& e) const {
        string pwl = "-";
        if (e.pwl) {
            string points = join(e.pwl->points, [&](const std::pair<Value, Value>& p) {
                return value(p.first) + "," + value(p.second);
            });
            pwl = span(e.pwl->function) + "/" + std::to_string(e.pwl->dimensions) + "/<" +
                  points + ">";
        }
        string ctrl = join(e.ctrl_nodes, [&](const std::pair<Span, Span>& pair) {
            return span(pair.first) + "," + span(pair.second);
        });
        string coeffs = join(e.coeffs, [&](const Value& v) { return value(v); });
        return string("elem ") + e.kind + " " + span(e.name) + " nodes=" + spans({e.n1, e.n2}) +
               " keyword=" + opt_span(e.keyword) +
               " poly=" + (e.has_poly ? std::to_string(e.poly) : "-") + " pwl=" + pwl +
               " ctrl=<" + ctrl + "> sources=" + spans(e.ctrl_sources) +
               " coeffs=<" + coeffs + "> params=" + kvs(e.params);
    }

    string mutual(const MutualInductor& e) const {
        return "elem K " + span(e.name) + " inductors=" + spans({e.l1, e.l2}) +
               " coupling=" + value(e.coupling) + " params=" + kvs(e.params);
    }

    string other(const OtherElement& e) const {
        return string("elem ?") + e.letter + " " + span(e.name) + " nodes=" + spans(e.nodes) +
               " params=" + kvs(e.params);
    }

    // ------------------------------------------------------- statements

    string model(const Model& m) const {
        string type = m.type == ModelType::Unknown ? "?" + span(m.type_text)
                                                   : string(model_type_name(m.type));
        return "model " + span(m.name) + " type=" + type + " params=" + kvs(m.params);
    }

    string data(const Data& d) const {
        string out = "data " + span(d.name) + " ";
        switch (d.kind) {
        case Data::Kind::Numbers:
            return out + "num params=" + spans(d.params) + " values=<" +
                   join(d.numbers, [](double v) { return number(v); }) + ">";
        case Data::Kind::Expressions:
            return out + "expr params=" + spans(d.params) + " values=<" +
                   join(d.expressions, [&](const Value& v) { return value(v); }) + ">";
        case Data::Kind::Merge:
        case Data::Kind::Laminate: break;
        }
        string files = join(d.files, [&](const DataFile& f) {
            string columns = join(f.columns, [&](const std::pair<Span, std::size_t>& column) {
                return span(column.first) + "=" + std::to_string(column.second);
            });
            return span(f.file) + "[" + columns + "]";
        });
        return out + (d.kind == Data::Kind::Merge ? "mer" : "lam") + " files=<" + files +
               "> out=" + opt_span(d.out);
    }

    string node_voltage(const char* what, const NodeVoltage& v) const {
        return string(what) + " " + span(v.node) + " " + value(v.value) +
               " subckt=" + opt_span(v.subckt);
    }

    string token(const Token& t) const {
        switch (t.kind) {
        case Token::Kind::KeyValue: return "kv(" + span(t.text) + "=" + value(t.value) + ")";
        case Token::Kind::Value: return "val(" + value(t.value) + ")";
        case Token::Kind::V: return "V(" + span(t.text) + ")";
        case Token::Kind::I: return "I(" + span(t.text) + ")";
        }
        return "";
    }

    string command(Span name, Span raw, const std::vector<Token>& tokens) const {
        return "cmd=" + span(name) + " raw=" + span(raw) + " tokens=<" +
               join(tokens, [&](const Token& t) { return token(t); }) + ">";
    }

    string cond_line(const CondLine& c) const {
        string text;
        switch (c.kind) {
        case CondLine::Kind::If: text = "cond if " + span(c.condition); break;
        case CondLine::Kind::ElseIf: text = "cond elseif " + span(c.condition); break;
        case CondLine::Kind::Else: text = "cond else"; break;
        case CondLine::Kind::EndIf: text = "cond endif"; break;
        }
        return text + " pos=" + pos(c.pos);
    }

    string include(const Include& include) const {
        const IncludeResult& result = deck_.includes[include.request];
        string target = result.ok() ? "file " + file_name(*deck_.files[result.file])
                                    : "failed " + diagnostic(result.error);
        return "include pos=" + pos(include.pos) + " -> " + target;
    }

    string diagnostic(const Diagnostic& d) const {
        string at = "-";
        if (d.at.is_set()) {
            at = std::to_string(d.at.line) + ":" + std::to_string(d.at.start) + "+" +
                 std::to_string(d.at.len);
        }
        // (the text of the system differs from one system to another)
        string message = d.kind == DiagnosticKind::Io ? "the file cannot be read" : d.message;
        return string("diag ") + kind_name(d.kind) + (d.is_warning() ? " warning" : " error") +
               " pos=" + pos(d.pos) + " at=" + at + " " + quoted(message);
    }

    // ----------------------------------------------------------- levels

    // The records of a level in the order of the netlist, then its
    // diagnostics.
    void level(std::size_t depth, const Scope& s) {
        for (Record r : s.order) {
            std::size_t k = r.index;
            switch (r.kind) {
            case RecordKind::Resistor: line(depth, passive("R", s.resistors[k])); break;
            case RecordKind::Capacitor: line(depth, passive("C", s.capacitors[k])); break;
            case RecordKind::Inductor: line(depth, passive("L", s.inductors[k])); break;
            case RecordKind::VoltageSource: line(depth, source("V", s.voltage_sources[k])); break;
            case RecordKind::CurrentSource: line(depth, source("I", s.current_sources[k])); break;
            case RecordKind::Mosfet: line(depth, mosfet(s.mosfets[k])); break;
            case RecordKind::Bjt: line(depth, bjt(s.bjts[k])); break;
            case RecordKind::Diode: line(depth, diode(s.diodes[k])); break;
            case RecordKind::SubcktCall: line(depth, subckt_call(s.subckt_calls[k])); break;
            case RecordKind::ControlledSource:
                line(depth, controlled(s.controlled_sources[k]));
                break;
            case RecordKind::MutualInductor: line(depth, mutual(s.mutual_inductors[k])); break;
            case RecordKind::OtherElement: line(depth, other(s.other_elements[k])); break;
            case RecordKind::Param: line(depth, "param " + kv(s.params[k])); break;
            case RecordKind::ParamFunction: {
                const ParamFunction& f = s.param_functions[k];
                line(depth, "func " + span(f.name) + " args=" + spans(f.args) +
                                " body=" + span(f.body));
                break;
            }
            case RecordKind::Global: line(depth, "global " + span(s.globals[k])); break;
            case RecordKind::Connect:
                line(depth, "connect " + span(s.connects[k].node1) + " " +
                                span(s.connects[k].node2));
                break;
            case RecordKind::Option:
                line(depth, "option " + span(s.options[k].name) + "=" +
                                opt_value(s.options[k].value));
                break;
            case RecordKind::Model: line(depth, model(s.models[k])); break;
            case RecordKind::Data: line(depth, data(s.data[k])); break;
            case RecordKind::InitialCondition:
                line(depth, node_voltage("ic", s.initial_conditions[k]));
                break;
            case RecordKind::Nodeset: line(depth, node_voltage("nodeset", s.nodesets[k])); break;
            case RecordKind::Command: {
                const Command& c = s.commands[k];
                line(depth, "command " + command(c.name, c.raw, c.tokens));
                break;
            }
            case RecordKind::ProtectedRegion:
                line(depth, "protected " + std::to_string(s.protected_regions[k].first_line) +
                                " " + std::to_string(s.protected_regions[k].last_line));
                break;
            case RecordKind::IgnoredEnd:
                line(depth, "ignored-end " + std::to_string(s.ignored_ends[k]));
                break;
            case RecordKind::Include: line(depth, include(s.includes[k])); break;
            case RecordKind::CondLine: line(depth, cond_line(s.cond_lines[k])); break;
            case RecordKind::Alter: {
                const Alter& a = s.alters[k];
                line(depth, "alter " + std::to_string(a.index) + " pos=" + pos(a.pos) + " " +
                                command(a.name, a.raw, {}));
                break;
            }
            case RecordKind::Subckt: {
                const Subckt& sub = s.subckts[k];
                line(depth, "subckt " + span(sub.name) + " ports=" + spans(sub.ports) +
                                " params=" + kvs(sub.params) +
                                " text=" + std::to_string(sub.text.line) + ":" +
                                std::to_string(sub.text.start) + "+" +
                                std::to_string(sub.text.len));
                level(depth + 1, sub.body);
                line(depth, "ends");
                break;
            }
            }
        }
        for (const Diagnostic& d : s.diagnostics) line(depth, diagnostic(d));
    }

    const Deck& deck_;
    const SourceFile& file_;
    string& out_;
};

[[noreturn]] void usage() {
    std::fputs("usage: spice_dump [--title notdot|auto|yes|no] [--skip-prot] "
               "[--lib-override FILE:FROM:TO] [--threads N] deck.sp [more files...]\n",
               stderr);
    std::exit(2);
}

bool read_title_mode(string_view word, TitleLine& mode) {
    if (word == "notdot") mode = TitleLine::NotDot;
    else if (word == "auto") mode = TitleLine::Auto;
    else if (word == "yes") mode = TitleLine::Yes;
    else if (word == "no") mode = TitleLine::No;
    else return false;
    return true;
}

// `FILE:FROM:TO`
bool read_lib_override(string_view spec, LibOverride& out) {
    std::size_t first = spec.find(':');
    std::size_t second = first == string_view::npos ? first : spec.find(':', first + 1);
    if (second == string_view::npos || spec.find(':', second + 1) != string_view::npos) {
        return false;
    }
    out.file = string(spec.substr(0, first));
    out.from = string(spec.substr(first + 1, second - first - 1));
    out.to = string(spec.substr(second + 1));
    return true;
}

} // namespace

int main(int argc, char** argv) {
    ParseOptions options;
    std::vector<string> paths;
    for (int k = 1; k < argc; ++k) {
        string_view arg = argv[k];
        const char* next = k + 1 < argc ? argv[k + 1] : nullptr;
        if (arg == "--skip-prot") {
            options.skip_prot = true;
        } else if (arg == "--title") {
            if (next == nullptr || !read_title_mode(next, options.title_line)) usage();
            ++k;
        } else if (arg == "--lib-override") {
            LibOverride override;
            if (next == nullptr || !read_lib_override(next, override)) usage();
            options.lib_overrides.push_back(override);
            ++k;
        } else if (arg == "--threads") {
            if (next == nullptr) usage();
            options.threads = static_cast<unsigned>(std::atoi(next));
            ++k;
        } else {
            paths.emplace_back(arg);
        }
    }
    if (paths.empty()) usage();

    Deck deck = parse_deck(paths, options);

    string out;
    for (const auto& file : deck.files) Dump(deck, *file, out).file();
    for (std::size_t k = 0; k < deck.lib_override_matched.size(); ++k) {
        out += "lib-override#" + std::to_string(k) + " matched=" +
               (deck.lib_override_matched[k] ? "true" : "false") + "\n";
    }
    std::fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
