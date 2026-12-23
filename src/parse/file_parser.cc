// The parse of one file: statements into the open level, with recovery after
// a statement that fails.
#include "parse/file_parser.h"

#include <string>
#include <utility>
#include <vector>

#include "element/element.h"
#include "failure.h"
#include "messages.h"
#include "parse/analysis.h"
#include "parse/blocks.h"
#include "parse/body.h"
#include "parse/kept_forms.h"
#include "parse/lib_line.h"
#include "parse/prot.h"
#include "parse/records.h"
#include "parse/simulator_lang.h"
#include "parse/title.h"
#include "parse/unread_block.h"
#include "parse/value_faults.h"
#include "scan/items.h"
#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/values.h"
#include "scan/words.h"
#include "text/chars.h"
#include "text/command_names.h"
#include "text/decode.h"
#include "text/name_set.h"

namespace spice {

namespace {

using std::string_view;

// ------------------------------------------------------- helpers on text

// Its line and its `+` lines
string_view statement_text(const Cursor& c) {
    Cursor end = c;
    skip_statement(end);
    return c.rest().substr(0, end.offset - c.offset);
}

// A line inside quotes that is not a `+` line. Outside quotes, comment and
// blank lines are passed over.
bool has_line_in_quotes(string_view s) {
    char quote = 0; // the quote that is open, or 0
    bool first = true;
    while (!s.empty()) {
        string_view line = trim_start(take_line(s));
        if (!first && !starts_with(line, '+')) {
            if (quote != 0) return true;
            continue;
        }
        first = false;
        for (char c : line) {
            if (quote == 0 && (c == '\'' || c == '"')) {
                quote = c;
            } else if (quote == 0 && c == '$') {
                break;
            } else if (c == quote) {
                quote = 0;
            }
        }
    }
    return false;
}

// A `(` outside quotes and the `$` comment
bool has_group_outside_quotes(string_view s) {
    s = s.substr(0, s.find('$'));
    bool in_quotes = false;
    for (char c : s) {
        if (c == '\'' || c == '"') {
            in_quotes = !in_quotes;
        } else if (c == '(' && !in_quotes) {
            return true;
        }
    }
    return false;
}

// The `)` that closes the `(` at the start of `line`, or kNotFound.
// Parentheses inside quotes do not count.
std::size_t closing_paren(string_view line) {
    std::size_t depth = 0;
    char quote = 0; // the quote that is open, or 0
    for (std::size_t k = 0; k < line.size(); ++k) {
        char ch = line[k];
        if (quote != 0) {
            if (ch == quote) quote = 0;
        } else if (ch == '\'' || ch == '"') {
            quote = ch;
        } else if (ch == '(') {
            ++depth;
        } else if (ch == ')' && --depth == 0) {
            return k;
        }
    }
    return kNotFound;
}

// ------------------------------------------------------------ the parser

class FileParser {
  public:
    FileParser(SourceFile& file, const FileParseOptions& options, IncludeSink& includes)
        : file_(file), options_(options), includes_(includes), scope_(&file.root) {}

    void run();

  private:
    void read_statements(Cursor c);
    void check_values(Scope& scope, const Value& faulty, const Cursor& start, const Cursor& end);

    // True: `c` is at the next statement (after an include line: at the end
    // of its line). False: `failure_` says why, nothing was added, and `c` is
    // not to be used.
    bool read_statement(Cursor& c);
    bool read_element(Cursor& c);
    bool read_dot_command(Cursor& c);

    // `start` is the `.` of the statement, `c` is after its keyword, and
    // `cmd` is the keyword as written
    bool dot_lib(const Cursor& start, Cursor& c);
    bool dot_include(Cursor& c);
    bool dot_model(const Cursor& start, Cursor& c);
    bool dot_subckt(const Cursor& start, Cursor& c, string_view keyword);
    bool dot_ends(const Cursor& start, Cursor& c, string_view keyword);
    bool dot_data(Cursor& c);
    bool dot_option(Cursor& c);
    bool dot_param(Cursor& c);
    bool dot_global(Cursor& c);
    bool dot_connect(Cursor& c);
    bool dot_protect_read(const Cursor& start, Cursor& c, Span cmd);
    bool dot_protect_skipped(const Cursor& start, Cursor& c);
    bool dot_alter(const Cursor& start, Cursor& c, Span cmd);
    bool dot_unread_block(const Cursor& start, Cursor& c, string_view command, Span cmd);
    bool dot_analysis(const Cursor& start, Cursor& c, string_view command, Span cmd);
    bool dot_words(const Cursor& start, Cursor& c, string_view command, Span cmd);
    bool dot_if(const Cursor& start, Cursor& c, CondLine::Kind kind);
    bool dot_else(const Cursor& start, Cursor& c, CondLine::Kind kind);
    bool dot_node_voltages(Cursor& c, RecordKind kind, std::vector<NodeVoltage>& into);
    bool dot_end(const Cursor& start, Cursor& c);
    Command& keep_as_written(Cursor& c, Span cmd, bool all_or_none);
    // The lines from `c` on that hold more than a comment, without those of a
    // `.lib <section>` definition, which a call can read
    std::uint32_t unread_lines(Cursor c);

    // Moves `c` to the next statement, or fails with TrailingText
    bool end_statement(Cursor& c);
    // The same for a line that closes a block (`start`: the statement): the
    // block is closed also with an error in the rest of the line
    void end_block(const Cursor& start, Cursor& c);

    // Where to go on after the statement at `start` failed: after its lines,
    // or after its whole block when it opens one
    Cursor recover(const Cursor& start);

    void add_diagnostic(Scope& scope, Diagnostic d, Pos pos);
    void add_include(string_view file_name, std::string section, Pos pos);
    // Ends the innermost open body, whose definition ends at byte `end`
    void close_body(std::size_t end);

    SourceFile& file_;
    const FileParseOptions& options_;
    IncludeSink& includes_;
    Blocks* blocks_ = nullptr;

    // The open `.subckt` bodies, innermost last: a list, not the call stack,
    // so deep nesting uses no stack space
    std::vector<OpenBody> bodies_;
    // The body of the innermost open `.subckt`, or the root of the file
    Scope* scope_;
    EndlSearch endl_search_; // for the `.lib <section>` lines
    // The parse of a top file stopped at its `.end`, at this byte
    bool ended_ = false;
    std::size_t end_offset_ = 0;
    Failure failure_;
};

void FileParser::run() {
    Cursor c;
    c.text = file_.text;
    c.line = options_.first_line;
    read_title(c, options_.title_line, file_);
    Blocks blocks(c, options_.top, options_.skip_prot);
    blocks_ = &blocks;
    read_statements(c);

    // A body with no `.ends` keeps the rest of the text, with an error at its
    // `.subckt`
    while (!bodies_.empty()) {
        const OpenBody& open = bodies_.back();
        add_diagnostic(*scope_, messages::missing_ends(open.keyword, open.name), open.header.pos());
        close_body(end_offset_);
    }
}

void FileParser::read_statements(Cursor c) {
    skip_blank(c);
    while (!c.at_end() && !ended_) {
        const Cursor start = c;
        Scope& scope = *scope_; // the level of this statement
        const std::size_t first_record = scope.order.size();
        const std::size_t first_diagnostic = scope.diagnostics.size();
        if (read_statement(c)) {
            Value faulty;
            for (std::size_t k = first_record; k < scope.order.size(); ++k) {
                const Value found = mark_value_faults(file_.text, scope, scope.order[k]);
                if (!faulty.is_set()) faulty = found;
                kept_form_diagnostics(file_.text, scope, scope.order[k], start.pos());
            }
            // One diagnostic for each statement
            const bool has_diagnostic = scope.diagnostics.size() > first_diagnostic;
            if (!has_diagnostic) check_values(scope, faulty, start, c);
        } else {
            // (an element line stays when its nodes are read: Record::has_error)
            for (std::size_t k = first_record; k < scope.order.size(); ++k) {
                mark_value_faults(file_.text, scope, scope.order[k]);
                if (failure_.diagnostic.kind == DiagnosticKind::TrailingText) {
                    mark_cut_value(scope, scope.order[k], c.offset);
                }
            }
            failure_.diagnostic.kept = scope.order.size() > first_record
                                           ? Diagnostic::Kept::Nodes
                                           : Diagnostic::Kept::Nothing;
            add_diagnostic(scope, std::move(failure_.diagnostic), start.pos());
            c = recover(start);
        }
        skip_blank(c);
    }
    if (!ended_) end_offset_ = c.offset;
}

// `faulty`: the first value with a fault of the statement from `start` to `end`,
// if any
void FileParser::check_values(Scope& scope, const Value& faulty, const Cursor& start,
                              const Cursor& end) {
    Value::Fault fault = faulty.fault();
    if (fault == Value::Fault::None) {
        // A line inside quotes counts also outside the values. (Tested only for
        // statements of several lines.)
        if (end.line <= start.line + 1 || !has_line_in_quotes(statement_text(start))) return;
        fault = Value::Fault::LineInQuotes;
    }
    Diagnostic d = messages::value_fault(fault, false);
    if (faulty.is_set()) d.at = faulty.written();
    add_diagnostic(scope, std::move(d), start.pos());
}

Cursor FileParser::recover(const Cursor& start) {
    Cursor next = start;
    std::string command;
    read_command(next, command);
    if (command == "subckt" || command == "macro") return blocks_->skip(start, bodies_);
    if (command == "data") {
        std::size_t enddata = enddata_line(next.rest());
        if (enddata != kNotFound) next.skip_lines(enddata);
    }
    skip_statement(next);
    return next;
}

void FileParser::add_diagnostic(Scope& scope, Diagnostic d, Pos pos) {
    d.pos = pos;
    scope.diagnostics.push_back(std::move(d));
}

void FileParser::add_include(string_view file_name, std::string section, Pos pos) {
    Include include;
    include.pos = pos;
    include.request = includes_.request_include(file_name, std::move(section), pos);
    scope_->add(RecordKind::Include, scope_->includes, include);
}

void FileParser::close_body(std::size_t end) {
    const OpenBody& open = bodies_.back();
    open.subckt->text = Span(open.header.offset, end, open.header.line);
    bodies_.pop_back();
    scope_ = bodies_.empty() ? &file_.root : &bodies_.back().subckt->body;
}

bool FileParser::end_statement(Cursor& c) {
    Cursor next;
    if (!statement_ends(c, next)) return failure_.at_place(messages::trailing_text(), next);
    c = next;
    return true;
}

void FileParser::end_block(const Cursor& start, Cursor& c) {
    if (end_statement(c)) return;
    add_diagnostic(*scope_, std::move(failure_.diagnostic), start.pos());
    skip_statement(c);
}

// ------------------------------------------------------------ statements

bool FileParser::read_statement(Cursor& c) {
    if (c.starts_with('+')) return failure_.set(messages::orphan_continuation());
    return c.starts_with('.') ? read_dot_command(c) : read_element(c);
}

// An element, or a `simulator lang=` line
bool FileParser::read_element(Cursor& c) {
    Diagnostic report;
    if (read_simulator_lang(c, report)) {
        scope_->diagnostics.push_back(std::move(report));
        return true;
    }
    return read_element_line(c, *scope_, failure_);
}

bool FileParser::read_dot_command(Cursor& c) {
    const Cursor start = c;
    c.skip(1);
    Span cmd;
    if (!read_key(c, cmd)) return failure_.syntax(c);
    std::string command = command_of(text_at(start, cmd));

    if (command == "lib") return dot_lib(start, c);
    if (command == "include") return dot_include(c);
    if (command == "model") return dot_model(start, c);
    // `.macro` and `.eom` are `.subckt` and `.ends`
    if (command == "subckt" || command == "macro") return dot_subckt(start, c, command);
    if (command == "ends" || command == "eom") return dot_ends(start, c, command);
    if (command == "data") return dot_data(c);
    if (command == "option") return dot_option(c);
    if (command == "param") return dot_param(c);
    if (command == "global") return dot_global(c);
    if (command == "connect") return dot_connect(c);
    if (command == "protect") {
        return options_.skip_prot ? dot_protect_skipped(start, c)
                                  : dot_protect_read(start, c, cmd);
    }
    if (command == "alter") return dot_alter(start, c, cmd);
    if (opens_unread_block(command)) return dot_unread_block(start, c, command, cmd);
    if (command == "if") return dot_if(start, c, CondLine::Kind::If);
    if (command == "elseif") return dot_if(start, c, CondLine::Kind::ElseIf);
    if (command == "else") return dot_else(start, c, CondLine::Kind::Else);
    if (command == "endif") return dot_else(start, c, CondLine::Kind::EndIf);
    if (command == "ic" || command == "dcvolt") {
        return dot_node_voltages(c, RecordKind::InitialCondition, scope_->initial_conditions);
    }
    if (command == "nodeset") return dot_node_voltages(c, RecordKind::Nodeset, scope_->nodesets);
    if (command == "end") return dot_end(start, c);
    if (is_analysis(command)) return dot_analysis(start, c, command, cmd);
    if (is_one_of(command, {"temp", "print", "probe", "meas", "measure", "hdl", "save", "tf",
                            "noise", "sens", "four"})) {
        return dot_words(start, c, command, cmd);
    }
    // Any other command is kept as written, with a warning when HSPICE does
    // not know it
    if (!is_known_command(command)) {
        Diagnostic unknown = messages::unknown_command(text_of(file_.text, cmd));
        unknown.at = cmd;
        add_diagnostic(*scope_, std::move(unknown), c.pos());
    }
    keep_as_written(c, cmd, false);
    return true;
}

// `.lib 'file' section` includes a section; `.lib section` defines one,
// which is skipped to its `.endl`.
bool FileParser::dot_lib(const Cursor& start, Cursor& c) {
    LibLine line;
    if (!read_lib_line(c, line, endl_search_)) {
        skip_optional_sep(c);
        return failure_.syntax(c);
    }
    if (!line.is_call) {
        end_block(start, c);
        return true;
    }
    Cursor next = c;
    if (!end_statement(next)) return false;
    // `c` stays at the end of the line: the place of the include
    add_include(line.file, std::move(line.section), c.pos());
    return true;
}

// `.include 'file'`
bool FileParser::dot_include(Cursor& c) {
    skip_optional_sep(c);
    Span path;
    if (!read_path(c, path)) return failure_.syntax(c);
    Cursor next = c;
    if (!end_statement(next)) return false;
    add_include(text_at(c, path), "", c.pos());
    return true;
}

bool FileParser::dot_model(const Cursor& start, Cursor& c) {
    Model model;
    if (!read_model(c, model, failure_)) return false;
    if (!end_statement(c)) return false;
    string_view name = text_at(start, model.name);
    if (is_ascii_digit(name.front())) {
        return failure_.at_word(messages::digit_first_model("a `.model`", name, false),
                                model.name);
    }
    scope_->add(RecordKind::Model, scope_->models, std::move(model));
    return true;
}

// `.subckt name ports... [key=value...]` (or `.macro`) opens a body
bool FileParser::dot_subckt(const Cursor& start, Cursor& c, string_view keyword) {
    Subckt subckt;
    if (!read_node_sep(c) || !read_name(c, subckt.name)) return failure_.syntax(c);
    read_ports_params(c, subckt.ports, subckt.params); // optional
    // Text left over would change the ports or become a part of the body
    if (!end_statement(c)) return false;
    string_view name = text_at(start, subckt.name);
    NameSet ports;
    for (Span port : subckt.ports) {
        const std::size_t known = ports.size();
        ports.add(text_at(start, port));
        if (ports.size() > known) continue;
        Diagnostic twice = messages::duplicate_port(text_at(start, port), name);
        twice.at = port;
        add_diagnostic(*scope_, std::move(twice), start.pos());
        break;
    }
    if (bodies_.size() == kMaxNesting) {
        add_diagnostic(*scope_, messages::nesting_too_deep(keyword, name, kMaxNesting),
                       start.pos());
        c = blocks_->skip_nested(start);
        return true;
    }

    scope_->add(RecordKind::Subckt, scope_->subckts, std::move(subckt));
    OpenBody open;
    open.header = start;
    open.name = name;
    // A literal: `keyword` does not live as long as the body
    open.keyword = keyword == "macro" ? "macro" : "subckt";
    // Stays good: this level gets no other `.subckt` while the body is open
    open.subckt = &scope_->subckts.back();
    bodies_.push_back(open);
    scope_ = &open.subckt->body;
    return true;
}

// `.ends` or `.eom`
bool FileParser::dot_ends(const Cursor& start, Cursor& c, string_view keyword) {
    // HSPICE rejects a `.ends` with no open `.subckt`; failing keeps it from
    // ending the file
    if (bodies_.empty()) return failure_.set(messages::stray_ends(keyword));
    // The name can be in parentheses (`.subckt (via) a b`), and a comma is a
    // delimiter: `.ends,c1`
    Cursor name_end = c;
    Span name;
    if (read_node_sep(name_end) && read_name(name_end, name)) c = name_end;
    while (c.starts_with(')') || c.starts_with(',')) c.skip(1);

    Cursor end = c;
    skip_statement(end);
    end_block(start, c);
    close_body(end.offset);
    return true;
}

bool FileParser::dot_data(Cursor& c) {
    Data data;
    if (!read_data(c, data, failure_)) return false;
    if (!end_statement(c)) return false;
    scope_->add(RecordKind::Data, scope_->data, std::move(data));
    return true;
}

bool FileParser::dot_option(Cursor& c) {
    std::vector<Option> options;
    for (;;) {
        Cursor next = c;
        Option option;
        if (!read_list_sep(next) || !read_option(next, option)) break;
        options.push_back(option);
        c = next;
    }
    read_trailing_commas(c); // optional
    if (!end_statement(c)) return false;
    for (const Option& option : options) scope_->add(RecordKind::Option, scope_->options, option);
    return true;
}

// `.param`: an item with no value is skipped with a warning at its name, and
// the other items are read
bool FileParser::dot_param(Cursor& c) {
    const Cursor start = c;
    std::vector<ParamItem> items;
    for (;;) {
        Cursor at_item = c;
        ParamItem item;
        if (!read_list_sep(at_item)) break;
        Cursor next = at_item;
        if (!read_param_item(next, item)) break;
        // No name with no value right after a `+` in the middle of a line:
        // `.param x = a + b` is arithmetic with spaces, which is not read,
        // so the statement fails on the text left
        string_view separator = c.rest().substr(0, at_item.offset - c.offset);
        std::size_t first = separator.find_first_not_of(" \t");
        bool plus_on_the_line = first != kNotFound && separator[first] == '+';
        if (item.kind == ParamItem::Kind::NoValue && plus_on_the_line) break;
        items.push_back(std::move(item));
        c = next;
    }
    read_trailing_commas(c); // optional
    if (!end_statement(c)) return false;

    for (ParamItem& item : items) {
        switch (item.kind) {
        case ParamItem::Kind::Function:
            scope_->add(RecordKind::ParamFunction, scope_->param_functions,
                        std::move(item.function));
            break;
        case ParamItem::Kind::Value:
            scope_->add(RecordKind::Param, scope_->params, item.value);
            break;
        case ParamItem::Kind::NoValue:
            add_diagnostic(*scope_, messages::param_no_value(text_at(start, item.name)),
                           Pos{item.name.start, item.name.line});
            break;
        }
    }
    return true;
}

bool FileParser::dot_global(Cursor& c) {
    // HSPICE also takes commas: `.global vdd,vss`
    std::vector<Span> names;
    for (;;) {
        Cursor next = c;
        Span name;
        if (!read_node_sep(next) || !read_name(next, name)) break;
        names.push_back(name);
        c = next;
    }
    if (names.empty()) return failure_.syntax(c);
    if (!end_statement(c)) return false;
    for (Span name : names) scope_->add(RecordKind::Global, scope_->globals, name);
    return true;
}

bool FileParser::dot_connect(Cursor& c) {
    Connect connect;
    if (!read_connect(c, connect, failure_)) return false;
    scope_->add(RecordKind::Connect, scope_->connects, connect);
    return true;
}

// `.prot` without ParseOptions::skip_prot: only a `.prot freelib` block is
// skipped
bool FileParser::dot_protect_read(const Cursor& start, Cursor& c, Span cmd) {
    Diagnostic report;
    if (skip_encrypted_block(c, report)) {
        scope_->diagnostics.push_back(std::move(report));
        scope_->add(RecordKind::ProtectedRegion, scope_->protected_regions,
                    ProtectedRegion{start.line, c.line});
    } else {
        keep_as_written(c, cmd, false);
    }
    return true;
}

// `.prot` with ParseOptions::skip_prot: nothing up to the `.unprot` line is
// parsed, the rest of the `.prot` line included
bool FileParser::dot_protect_skipped(const Cursor& start, Cursor& c) {
    ProtectedRegion region;
    region.first_line = start.line;
    Cursor next;
    if (find_unprot(c, next, region.last_line)) {
        c = next;
    } else {
        // The region takes the rest of the text
        bool ends_with_line_break = !c.rest().empty() && c.rest().back() == '\n';
        c.skip_lines(c.rest().size());
        region.last_line = c.line;
        if (ends_with_line_break && region.last_line > region.first_line) --region.last_line;
        add_diagnostic(*scope_, messages::missing_unprot(), start.pos());
    }
    scope_->add(RecordKind::ProtectedRegion, scope_->protected_regions, region);
    return true;
}

// The statements after `.alter` belong to its run
bool FileParser::dot_alter(const Cursor& start, Cursor& c, Span cmd) {
    if (!bodies_.empty()) return failure_.set(messages::alter_in_subckt());
    Alter alter;
    alter.index = scope_->alters.size() + 1;
    alter.pos = start.pos();
    alter.name = cmd;
    Cursor end_of_text = c;
    end_of_text.skip(c.rest().size());
    alter.raw = trimmed_span_between(c, end_of_text);
    // The rest of the line is the title of the run
    skip_statement(c);
    scope_->add(RecordKind::Alter, scope_->alters, alter);
    return true;
}

// `.variation`, `.design_exploration` or `.control`: the block up to its closing
// line is one command whose `raw` is the text of the block, with a diagnostic that
// says it is not read (a warning, as for a `.prot freelib` block: no statement of
// the netlist is lost; an error for `.control`, which HSPICE does not have). Its
// lines are no element lines (`parameter a=...`, `nmos nch vth0=...`, `run`).
// With no closing line the block takes the rest of the file, which is an error.
bool FileParser::dot_unread_block(const Cursor& start, Cursor& c, string_view command,
                                  Span cmd) {
    Cursor end;
    bool closed = find_block_end(c, command, end);
    Command kept;
    kept.name = cmd;
    kept.raw = trimmed_span_between(c, end);
    scope_->add(RecordKind::Command, scope_->commands, std::move(kept));
    std::size_t lines = 1;
    for (char ch : trim_end(start.rest().substr(0, end.offset - start.offset))) lines += ch == '\n';
    add_diagnostic(*scope_,
                   closed ? messages::unread_block(command, lines)
                          : messages::unread_block_no_end(command, closing_command(command)),
                   start.pos());
    c = end;
    return true;
}

// `.op`, `.dc`, `.ac` or `.tran`. A line that does not read is kept as written.
bool FileParser::dot_analysis(const Cursor& start, Cursor& c, string_view command, Span cmd) {
    Analysis analysis;
    analysis.name = cmd;
    Cursor end = c;
    skip_statement(end);
    analysis.raw = trimmed_span_between(c, end);
    if (read_analysis(c, command, analysis, failure_)) {
        scope_->add(RecordKind::Analysis, scope_->analyses, std::move(analysis));
        return true;
    }
    const bool braces = has_braces(statement_text(start));
    add_diagnostic(*scope_,
                   braces ? messages::value_fault(Value::Fault::Braces, false)
                          : std::move(failure_.diagnostic),
                   start.pos());
    keep_as_written(c, cmd, true);
    return true;
}

// Kept as written, without tokens when the text does not read as words
// (`.meas ... when v(a)=0.5`, `.hdl "x.va"`)
bool FileParser::dot_words(const Cursor& start, Cursor& c, string_view command, Span cmd) {
    // Braces count here also where the words do not read: `.meas ... max v({a})`
    if (has_braces(statement_text(start))) {
        const bool output = command == "print" || command == "probe";
        add_diagnostic(*scope_, messages::value_fault(Value::Fault::Braces, output), start.pos());
    }
    // HSPICE rejects a group in a `.temp` line: `.temp (50)`
    if (command == "temp" && has_group_outside_quotes(statement_text(c))) {
        return failure_.set(messages::syntax());
    }
    const Cursor after_name = c;
    Command& kept = keep_as_written(c, cmd, true);
    if (command == "temp") read_temp_values(after_name, kept.values);
    return true;
}

// With the tokens that can be read; with `all_or_none`, none unless the
// whole text reads as tokens
Command& FileParser::keep_as_written(Cursor& c, Span cmd, bool all_or_none) {
    Cursor end = c;
    skip_statement(end);
    Command kept;
    kept.name = cmd;
    kept.raw = trimmed_span_between(c, end);
    Cursor at = c;
    Token token;
    while (read_after_sep(at, [&](Cursor& word) { return read_token(word, token); })) {
        kept.tokens.push_back(token);
    }
    Cursor next;
    if (all_or_none && !statement_ends(at, next)) kept.tokens.clear();
    scope_->add(RecordKind::Command, scope_->commands, std::move(kept));
    c = end;
    return scope_->commands.back();
}

// The condition of an `.if` or `.elseif` line: the text in its parentheses.
// HSPICE reads nothing else: no braces, no group after it, no `+` line.
bool FileParser::dot_if(const Cursor& start, Cursor& c, CondLine::Kind kind) {
    skip_spaces(c);
    string_view line = c.rest().substr(0, line_len(c.rest()));
    if (!starts_with(line, '(')) return failure_.syntax(c);
    std::size_t close = closing_paren(line);
    if (close == kNotFound) return failure_.set(messages::syntax());
    if (trim_start(line.substr(1, close - 1)).empty()) return failure_.syntax(c);

    CondLine cond;
    cond.kind = kind;
    cond.condition = Span(c.offset + 1, c.offset + close, c.line);
    cond.pos = start.pos();
    c.skip(close + 1);
    if (!end_statement(c)) return false;
    scope_->add(RecordKind::CondLine, scope_->cond_lines, cond);
    return true;
}

// `.else` or `.endif`
bool FileParser::dot_else(const Cursor& start, Cursor& c, CondLine::Kind kind) {
    if (!end_statement(c)) return false;
    CondLine cond;
    cond.kind = kind;
    cond.pos = start.pos();
    scope_->add(RecordKind::CondLine, scope_->cond_lines, cond);
    return true;
}

// `.ic` or `.nodeset`
bool FileParser::dot_node_voltages(Cursor& c, RecordKind kind, std::vector<NodeVoltage>& into) {
    std::vector<NodeVoltage> voltages;
    if (!read_node_voltages(c, voltages)) return failure_.syntax(c);
    if (!end_statement(c)) return false;
    for (const NodeVoltage& voltage : voltages) scope_->add(kind, into, voltage);
    return true;
}

std::uint32_t FileParser::unread_lines(Cursor c) {
    std::uint32_t lines = 0;
    for (skip_blank(c); !c.at_end(); skip_blank(c)) {
        Cursor at = c;
        std::string command;
        LibLine line;
        if (read_command(at, command) && command == "lib" &&
            read_lib_line(at, line, endl_search_) && !line.is_call) {
            skip_statement(at);
            c = at;
        } else {
            c = line_end(c);
            ++lines;
        }
    }
    return lines;
}

// HSPICE ends the deck at an `.end` line also with text after the keyword,
// and reads none of it. In a file that is not a top file, it ignores `.end`
// with a warning.
bool FileParser::dot_end(const Cursor& start, Cursor& c) {
    skip_statement(c);
    if (!options_.top) {
        scope_->add(RecordKind::IgnoredEnd, scope_->ignored_ends, start.line);
        return true;
    }
    file_.has_after_end = true;
    file_.after_end.line = start.line;
    file_.after_end.start = start.offset;
    file_.after_end.lines = unread_lines(c);
    ended_ = true;
    end_offset_ = start.offset;
    return true;
}

} // namespace

void parse_file(SourceFile& file, const FileParseOptions& options, IncludeSink& includes) {
    FileParser(file, options, includes).run();
}

} // namespace spice
