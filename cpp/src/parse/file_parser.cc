#include "parse/file_parser.h"

#include <string>
#include <utility>
#include <vector>

#include "command_names.h"
#include "element/element.h"
#include "failure.h"
#include "messages.h"
#include "parse/blocks.h"
#include "parse/body.h"
#include "parse/lib_line.h"
#include "parse/prot.h"
#include "parse/records.h"
#include "parse/simulator_lang.h"
#include "parse/title.h"
#include "scan/items.h"
#include "scan/lines.h"
#include "scan/separators.h"
#include "scan/values.h"
#include "scan/words.h"
#include "text/chars.h"
#include "text/decode.h"

namespace spice {

namespace {

using std::string_view;

// ------------------------------------------------------- helpers on text

std::string lower(string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(ascii_lower(c));
    return out;
}

// The text of the statement at `c`: its line and its `+` lines.
string_view statement_text(const Cursor& c) {
    Cursor end = c;
    skip_statement(end);
    return c.rest.substr(0, end.offset - c.offset);
}

// Calls `visit(line)` for each line of `text`, without its line break,
// until one call returns true. Returns whether one did.
template <class Visit>
bool any_line(string_view text, Visit visit) {
    while (!text.empty()) {
        std::size_t len = line_len(text);
        string_view line = text.substr(0, len);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (visit(line)) return true;
        text.remove_prefix(len < text.size() ? len + 1 : len);
    }
    return false;
}

// Whether the text `s` of a statement has a line inside quotes that is not
// a `+` line. Outside quotes, comment lines and blank lines are passed
// over.
bool has_line_in_quotes(string_view s) {
    char quote = 0; // the quote that is open, or 0
    bool first = true;
    return any_line(s, [&](string_view line) {
        line = trim_start(line);
        if (!first && !starts_with(line, '+')) return quote != 0;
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
        return false;
    });
}

// Whether the statement at `c` has a `{` or a `}` outside its `$` comments
// and its `*` comment lines, also inside quotes.
bool has_braces(const Cursor& c) {
    return any_line(statement_text(c), [](string_view line) {
        string_view code = trim_start(line);
        if (starts_with(code, '*')) return false;
        return code.substr(0, code.find('$')).find_first_of("{}") != kNotFound;
    });
}

// Whether the text `s` of a statement has a `(` outside its quotes and its
// `$` comment.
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

// The index of the `)` that closes the `(` at the start of `line`, or
// kNotFound. Parentheses inside quotes do not count.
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

// The statement from `c` (after its keyword `cmd`) to `end`, as written,
// with the tokens that can be read from it. `all_read` tells whether the
// tokens are all of its text.
Command kept_command(const Cursor& c, const Cursor& end, Span cmd, bool& all_read) {
    Command kept;
    kept.name = cmd;
    kept.raw = trimmed_span_between(c, end);
    Cursor at = c;
    Token token;
    while (read_after_sep(at, [&](Cursor& word) { return read_token(word, token); })) {
        kept.tokens.push_back(token);
    }
    Cursor next;
    all_read = statement_ends(at, next);
    return kept;
}

// ------------------------------------------------------------ the parser

class FileParser {
  public:
    FileParser(SourceFile& file, const FileParseOptions& options, IncludeSink& includes)
        : file_(file), options_(options), includes_(includes), scope_(&file.root) {}

    void run();

  private:
    // The statements of the file, from `c`.
    void read_statements(Cursor c);

    // One statement at `c`, into the open level. True: `c` is at the next
    // statement (after an include line: at the end of its line). False:
    // `failure_` says why, nothing was added, and `c` is not to be used.
    bool read_statement(Cursor& c);
    bool read_element(Cursor& c);
    bool read_dot_command(const Cursor& start, Cursor& c);

    // The dot commands. `start` is the `.` of the statement, `c` is after
    // its keyword, and `cmd` is the keyword as written.
    bool dot_lib(Cursor& c);
    bool dot_include(Cursor& c);
    bool dot_model(const Cursor& start, Cursor& c);
    bool dot_subckt(const Cursor& start, Cursor& c, string_view keyword);
    bool dot_ends(const Cursor& start, Cursor& c, string_view keyword);
    bool dot_data(Cursor& c);
    bool dot_option(Cursor& c);
    bool dot_param(Cursor& c);
    bool dot_global(Cursor& c);
    bool dot_connect(Cursor& c);
    bool dot_protect_read(Cursor& c, Span cmd);
    bool dot_protect_skipped(const Cursor& start, Cursor& c);
    bool dot_alter(const Cursor& start, Cursor& c, Span cmd);
    bool dot_analysis(const Cursor& start, Cursor& c, string_view command, Span cmd);
    bool dot_if(const Cursor& start, Cursor& c, CondLine::Kind kind);
    bool dot_else(const Cursor& start, Cursor& c, CondLine::Kind kind);
    bool dot_node_voltages(Cursor& c, RecordKind kind, std::vector<NodeVoltage>& into);
    bool dot_end(const Cursor& start, Cursor& c);
    void keep_as_written(Cursor& c, Span cmd, bool known);

    // Checks that the statement ends at `c`, and moves `c` to the next
    // statement. Else it fails with TrailingText.
    bool end_statement(Cursor& c);

    // After a statement at `start` failed: the place to go on, after its
    // lines, or after its whole block when it opens one.
    Cursor recover(const Cursor& start, bool nested_too_deep);

    void add_diagnostic(Scope& scope, Diagnostic d, Pos pos);
    void add_include(string_view file_name, bool has_section, std::string section, Pos pos);
    const OpenBody* body() const { return bodies_.empty() ? nullptr : &bodies_.back(); }
    // Ends the innermost open body: the text of its definition ends at
    // byte `end` of the file.
    void close_body(std::size_t end);

    SourceFile& file_;
    const FileParseOptions& options_;
    IncludeSink& includes_;
    Blocks* blocks_ = nullptr;

    // The open `.subckt` bodies, the innermost one last. They are a list
    // here, not calls on the stack, so deep nesting uses no stack space.
    std::vector<OpenBody> bodies_;
    // The level that statements are added to: the body of the innermost
    // open `.subckt`, or the root of the file.
    Scope* scope_;
    std::size_t alters_ = 0; // the number of `.alter` lines so far
    // The parse of a top file stopped at its `.end`, at this byte.
    bool ended_ = false;
    std::size_t end_offset_ = 0;
    Failure failure_;
};

void FileParser::run() {
    Cursor c;
    c.rest = file_.text;
    c.line = options_.first_line;
    read_title(c, options_.title_line, file_);
    Blocks blocks(c, options_.top, options_.skip_prot);
    blocks_ = &blocks;
    read_statements(c);

    // A body that reaches the end of the text (or `.end`) without `.ends`
    // keeps the rest of the text, with an error at its `.subckt`.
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
        if (read_statement(c)) {
            // A statement of several lines: a line inside quotes must be
            // a `+` line. (Most statements are one line, so this costs
            // them nothing.) The statement stays.
            if (c.line > start.line + 1 && has_line_in_quotes(statement_text(start))) {
                add_diagnostic(scope, messages::line_in_quotes(), start.pos());
            }
        } else {
            bool too_deep = failure_.diagnostic.kind == DiagnosticKind::NestingTooDeep;
            add_diagnostic(scope, std::move(failure_.diagnostic), start.pos());
            c = recover(start, too_deep);
        }
        skip_blank(c);
    }
    if (!ended_) end_offset_ = c.offset;
}

Cursor FileParser::recover(const Cursor& start, bool nested_too_deep) {
    BlockKind kind;
    if (!block_at(start, kind)) {
        Cursor next = start;
        skip_statement(next);
        return next;
    }
    if (kind == BlockKind::Subckt && nested_too_deep) return blocks_->skip_nested(start);
    return blocks_->skip(start, kind, body());
}

void FileParser::add_diagnostic(Scope& scope, Diagnostic d, Pos pos) {
    d.pos = pos;
    scope.diagnostics.push_back(std::move(d));
}

void FileParser::add_include(string_view file_name, bool has_section, std::string section,
                             Pos pos) {
    Include include;
    include.pos = pos;
    include.request = includes_.request_include(file_name, has_section, std::move(section), pos);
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

// ------------------------------------------------------------ statements

bool FileParser::read_statement(Cursor& c) {
    // a `+` line without a statement before it
    if (c.starts_with('+')) return failure_.set(messages::orphan_continuation());
    if (!c.starts_with('.')) return read_element(c);
    const Cursor start = c;
    return read_dot_command(start, c);
}

// A line that is not a dot command: an element, or a form that is reported
// and skipped.
bool FileParser::read_element(Cursor& c) {
    Diagnostic report;
    if (read_simulator_lang(c, report)) {
        scope_->diagnostics.push_back(std::move(report));
        return true;
    }
    string_view keyword;
    Pos pos;
    if (is_unsupported_controlled_form(c, keyword, pos)) {
        std::string message = "Controlled source form `";
        message.append(keyword);
        message.append("` is not supported yet; the statement is skipped");
        add_diagnostic(*scope_, messages::unsupported(std::move(message)), pos);
        skip_statement(c);
        return true;
    }
    return read_element_line(c, *scope_, failure_);
}

bool FileParser::read_dot_command(const Cursor& start, Cursor& c) {
    Cursor at = start;
    at.skip(1);
    Span cmd;
    if (!read_key(at, cmd)) return failure_.syntax(at);
    std::string written = lower(text_at(start, cmd));
    string_view command = canonical_command(written);
    c = at;

    if (command == "lib") return dot_lib(c);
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
        return options_.skip_prot ? dot_protect_skipped(start, c) : dot_protect_read(c, cmd);
    }
    if (command == "alter") return dot_alter(start, c, cmd);
    if (command == "if") return dot_if(start, c, CondLine::Kind::If);
    if (command == "elseif") return dot_if(start, c, CondLine::Kind::ElseIf);
    if (command == "else") return dot_else(start, c, CondLine::Kind::Else);
    if (command == "endif") return dot_else(start, c, CondLine::Kind::EndIf);
    if (command == "ic") {
        return dot_node_voltages(c, RecordKind::InitialCondition, scope_->initial_conditions);
    }
    if (command == "nodeset") return dot_node_voltages(c, RecordKind::Nodeset, scope_->nodesets);
    if (command == "end") return dot_end(start, c);
    for (string_view analysis : {"tran", "op", "dc", "ac", "temp", "print", "probe", "meas",
                                 "measure", "hdl", "save", "tf", "noise", "sens", "four"}) {
        if (command == analysis) return dot_analysis(start, c, command, cmd);
    }
    // Any other command is kept as written.
    keep_as_written(c, cmd, is_known_command(command));
    return true;
}

// `.lib 'file' section` includes a section; `.lib section` defines one,
// which is skipped to its `.endl`.
bool FileParser::dot_lib(Cursor& c) {
    skip_optional_sep(c);
    const Cursor name_start = c;
    LibLine line;
    if (!read_lib_line(c, line)) return failure_.syntax(name_start);
    Cursor next = c;
    if (!end_statement(next)) return false;
    if (line.is_call) {
        // (`c` stays at the end of the line: the place of the include)
        add_include(line.file, true, std::move(line.section), c.pos());
    } else {
        c = next;
    }
    return true;
}

// `.include 'file'`
bool FileParser::dot_include(Cursor& c) {
    skip_optional_sep(c);
    const Cursor name_start = c;
    Span path;
    if (!read_path(c, path)) return failure_.syntax(c);
    Cursor next = c;
    if (!end_statement(next)) return false;
    add_include(text_at(name_start, path), false, "", c.pos());
    return true;
}

bool FileParser::dot_model(const Cursor& start, Cursor& c) {
    Model model;
    if (!read_model(c, model)) return failure_.syntax(c);
    if (!end_statement(c)) return false;
    string_view name = text_at(start, model.name);
    if (is_ascii_digit(name.front())) {
        return failure_.at_word(messages::digit_first_model("a `.model`", name, false, false),
                                model.name);
    }
    scope_->add(RecordKind::Model, scope_->models, std::move(model));
    return true;
}

// `.subckt name ports... [key=value...]` (or `.macro`): its header opens a
// body, and the statements after it go to that body.
bool FileParser::dot_subckt(const Cursor& start, Cursor& c, string_view keyword) {
    Subckt subckt;
    if (!read_node_sep(c) || !read_name(c, subckt.name)) return failure_.syntax(c);
    read_ports_params(c, subckt.ports, subckt.params); // optional
    // The header must use all of its lines: text that is left over would
    // change the ports, or become a part of the body.
    if (!end_statement(c)) return false;
    string_view name = text_at(start, subckt.name);
    std::size_t depth = bodies_.size() + 1;
    if (depth > kMaxNesting) {
        return failure_.set(messages::nesting_too_deep(keyword, name, kMaxNesting));
    }

    scope_->add(RecordKind::Subckt, scope_->subckts, std::move(subckt));
    OpenBody open;
    open.header = start;
    open.name = name;
    open.keyword = keyword == "macro" ? "macro" : "subckt";
    open.depth = depth;
    // (the pointer stays good: this level gets no other `.subckt` while
    // the body is open)
    open.subckt = &scope_->subckts.back();
    bodies_.push_back(open);
    scope_ = &open.subckt->body;
    return true;
}

// `.ends` or `.eom`: the body ends.
bool FileParser::dot_ends(const Cursor& start, Cursor& c, string_view keyword) {
    // A `.ends` with no open `.subckt` (HSPICE rejects it) fails, so it
    // does not end the file.
    if (bodies_.empty()) return failure_.set(messages::stray_ends(keyword));
    // The name can be in parentheses, as in `.subckt (via) a b`, and a
    // comma is a delimiter there too: `.ends,c1`.
    Cursor name_end = c;
    Span name;
    if (read_node_sep(name_end) && read_name(name_end, name)) c = name_end;
    while (c.starts_with(')') || c.starts_with(',')) c.skip(1);

    // the end of the statement, with its `+` lines
    Cursor end = c;
    skip_statement(end);
    Cursor next;
    if (statement_ends(c, next)) {
        c = next;
    } else {
        // Keep the `.ends` and record the error here: if the `.ends`
        // failed, the body would take the rest of its parent.
        Diagnostic error = messages::trailing_text();
        error.at = span_at(next, 0);
        add_diagnostic(*scope_, std::move(error), start.pos());
        c = end;
    }
    close_body(end.offset);
    return true;
}

bool FileParser::dot_data(Cursor& c) {
    Data data;
    if (!read_data(c, data)) return failure_.syntax(c);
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

// `.param`: values and function definitions. An item with no value is
// skipped with a warning at its name, and the other items are read.
bool FileParser::dot_param(Cursor& c) {
    const Cursor start = c;
    std::vector<ParamItem> items;
    for (;;) {
        Cursor at_item = c;
        ParamItem item;
        if (!read_list_sep(at_item)) break;
        Cursor next = at_item;
        if (!read_param_item(next, item)) break;
        // A name with no value is not an item right after a `+` in the
        // middle of a line: `.param x = a + b` is arithmetic with spaces,
        // which is not read, not `x=a` and a name `b` with no value. The
        // items end there, and the statement fails on the text that is left.
        string_view separator = c.rest.substr(0, at_item.offset - c.offset);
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
    // (HSPICE also takes commas: `.global vdd,vss`)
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

// `.prot` when its region is read (ParseOptions::skip_prot is off): only
// a `.prot freelib` block is skipped.
bool FileParser::dot_protect_read(Cursor& c, Span cmd) {
    Diagnostic report;
    if (skip_encrypted_block(c, report)) {
        scope_->diagnostics.push_back(std::move(report));
    } else {
        keep_as_written(c, cmd, true);
    }
    return true;
}

// `.prot` when its region is skipped (ParseOptions::skip_prot): the region
// ends at the `.unprot` line. Its text, with the rest of the `.prot` line,
// is not parsed.
bool FileParser::dot_protect_skipped(const Cursor& start, Cursor& c) {
    ProtectedRegion region;
    region.first_line = start.line;
    Cursor next;
    if (find_unprot(c, next, region.last_line)) {
        c = next;
    } else {
        // The region takes the rest of the text.
        bool ends_with_line_break = !c.rest.empty() && c.rest.back() == '\n';
        c.skip_lines(c.rest.size());
        region.last_line = c.line;
        if (ends_with_line_break && region.last_line > region.first_line) --region.last_line;
        add_diagnostic(*scope_, messages::missing_unprot(), start.pos());
    }
    scope_->add(RecordKind::ProtectedRegion, scope_->protected_regions, region);
    return true;
}

// `.alter`: the statements after it belong to an `.alter` run.
bool FileParser::dot_alter(const Cursor& start, Cursor& c, Span cmd) {
    if (!bodies_.empty()) return failure_.set(messages::alter_in_subckt());
    Alter alter;
    alter.index = ++alters_;
    alter.pos = start.pos();
    alter.name = cmd;
    // (the text from this line to the end of the file)
    Cursor end_of_text = c;
    end_of_text.skip(c.rest.size());
    alter.raw = trimmed_span_between(c, end_of_text);
    // The rest of the line is the title of the run.
    skip_statement(c);
    scope_->add(RecordKind::Alter, scope_->alters, alter);
    return true;
}

// The analysis and output commands: kept as written. When their text does
// not read as words (`.meas ... when v(a)=0.5`, `.hdl "x.va"`), the
// command is kept without tokens.
bool FileParser::dot_analysis(const Cursor& start, Cursor& c, string_view command, Span cmd) {
    // A `{` or `}`, also inside quotes, fails the statement: HSPICE
    // rejects it, and it must not lose its value with no error. HSPICE
    // only ignores a `.print` or `.probe` output with braces, with a
    // warning: that line is kept.
    bool keeps_braces = command == "print" || command == "probe";
    if (!keeps_braces && has_braces(start)) return failure_.set(messages::syntax());
    // HSPICE rejects a group in a `.temp` line: `.temp (50)`.
    if (command == "temp" && has_group_outside_quotes(statement_text(c))) {
        return failure_.set(messages::syntax());
    }
    Cursor end = c;
    skip_statement(end);

    bool all_read = false;
    Command kept = kept_command(c, end, cmd, all_read);
    if (!all_read) kept.tokens.clear();
    scope_->add(RecordKind::Command, scope_->commands, std::move(kept));
    c = end;
    return true;
}

// Keeps the statement at `c` (after its keyword `cmd`) as written, with
// the tokens that can be read from it. A command that HSPICE does not
// know (`known` is false) also gives a warning.
void FileParser::keep_as_written(Cursor& c, Span cmd, bool known) {
    Cursor end = c;
    skip_statement(end);
    bool all_read = false; // (the tokens are kept also when text is left)
    Command kept = kept_command(c, end, cmd, all_read);
    if (!known) {
        add_diagnostic(*scope_, messages::unknown_command(text_of(file_.text, cmd)), c.pos());
    }
    scope_->add(RecordKind::Command, scope_->commands, std::move(kept));
    c = end;
}

// The condition of an `.if` or `.elseif` line: the text in its
// parentheses, on the one line. HSPICE reads nothing else here: no
// braces, no group after the group, no `+` line.
bool FileParser::dot_if(const Cursor& start, Cursor& c, CondLine::Kind kind) {
    skip_spaces(c);
    string_view line = c.rest.substr(0, line_len(c.rest));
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

// `.end`. HSPICE ends the deck at an `.end` line also when other text
// follows the keyword, and it reads none of that text. In a file that is
// not a top file, HSPICE ignores `.end` with a warning, and reads on.
bool FileParser::dot_end(const Cursor& start, Cursor& c) {
    skip_statement(c);
    if (!options_.top) {
        scope_->add(RecordKind::IgnoredEnd, scope_->ignored_ends, start.line);
        return true;
    }
    skip_blank(c);
    file_.has_after_end = true;
    file_.after_end.line = start.line;
    file_.after_end.start = start.offset;
    file_.after_end.lines = count_statement_lines(c.rest);
    ended_ = true;
    end_offset_ = start.offset;
    return true;
}

} // namespace

void parse_file(SourceFile& file, const FileParseOptions& options, IncludeSink& includes) {
    FileParser(file, options, includes).run();
}

} // namespace spice
