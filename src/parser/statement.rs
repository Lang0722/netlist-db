//! The statements of a level: the loop that reads them, and what each dot
//! command and element line does to the parse.
use std::path::Path;

use nom::{
    IResult, Input as _, Parser,
    bytes::complete::tag_no_case,
    character::{char, complete::one_of},
    combinator::opt,
    error::ErrorKind,
    multi::{many0, many1},
    sequence::preceded,
};

use super::blocks::{Block, Blocks};
use super::command_names::{KNOWN_COMMANDS, canonical_cmd};
use super::instance::{instance, unsupported_controlled_form};
use super::lib_line::lib;
use super::lines::{line_end, skip_blank, skip_statement, statement_end};
use super::prot::{encrypted_block, unprot};
use super::record_commands::{connect, data, model, node_volts};
use super::subckt::{Body, Open, subckt_header};
use super::tokens::{
    ParamItem, key_str, list_sep, loss_sep, multiline_sep, name, node_sep, option, param_item,
    path_str, raw_span, raw_text, space, space1, span_text, token, trailing_commas,
};
use crate::{
    ast::{UnknownBuilder, ValueBuilder},
    err::{Failure, ParseError, ParseErrorInner},
    parse_tree::{CondLine, LocalAST},
    span::{LocatedSpan, Pos, Span},
};

/// What a statement does to the parse, besides what it adds to the
/// `LocalAST`.
pub(super) enum Step<'a> {
    /// A `.subckt` (or `.macro`) header: the statements after it are its
    /// body.
    Open(Open<'a>),
    /// `.ends` (or `.eom`): the body ends. `end` is the start of the line
    /// after the `.ends` statement and its `+` lines.
    Close { end: usize },
    /// `.include`, `.inc` or `.lib <file> <section>`: the included
    /// statements come here. The input is at the end of the include line.
    Include {
        file_name: &'a Path,
        section: Option<String>,
    },
    /// An `.alter` line (at `pos`): the statements after it belong to an
    /// `.alter` run. `stmt` keeps the text from this line to the end of the
    /// file.
    Alter {
        pos: Option<Pos>,
        stmt: UnknownBuilder,
    },
    /// An `.end` line (at `pos`). HSPICE does not read the lines after the
    /// `.end` of the top file (golden `after_end`).
    End { pos: Option<Pos> },
    /// An `.if`, `.elseif`, `.else` or `.endif` line (at `pos`)
    Cond { line: CondLine, pos: Option<Pos> },
    /// The end of the input.
    Eof,
}

/// `simulator lang=spice|spectre`: a Spectre directive, not HSPICE syntax,
/// found in model files shared with Spectre. `spice` is ignored with a
/// warning (the rest of its line too); a section in another language is
/// reported and skipped up to the next `simulator lang=spice`, or to the end
/// of the input. Returns the input after it, and the report.
fn simulator_lang(i: LocatedSpan) -> Option<(LocatedSpan, ParseError)> {
    let (rest, (_, _, _, _, _, _, (lang, _))) = (
        tag_no_case("simulator"),
        space1,
        tag_no_case("lang"),
        space,
        char('='),
        space,
        key_str,
    )
        .parse_complete(i)
        .ok()?;
    let rest = line_end(rest);
    if lang.eq_ignore_ascii_case("spice") {
        let msg = "`simulator lang=spice` is a Spectre directive, not HSPICE; it is ignored";
        return Some((rest, ParseErrorInner::NonHspice(msg.to_owned()).record(i)));
    }
    let text: &str = rest.fragment();
    // `rest` is at the line end of this statement (or the end of the
    // input): the lines after it start one byte later
    let (end, until) = match text.strip_prefix('\n').and_then(back_to_spice) {
        // stop at the line end before that line (at `start` of `text`),
        // so that the line is the next statement
        Some(start) => (
            rest.take_from(start),
            "up to the next `simulator lang=spice`",
        ),
        None => (rest.take_from(text.len()), "to the end of the file"),
    };
    let msg =
        format!("`simulator lang={lang}` sections (not HSPICE) are not supported; skipped {until}");
    Some((end, ParseErrorInner::Unsupported(msg).record(i)))
}

/// Where the first line of `text` that is `simulator lang=spice` starts: the
/// words in any ASCII letter case, spaces and tabs before them and around
/// `=`, at least one between `simulator` and `lang`, and any text after
/// `spice` once its word ends. As in `match_lib`, a word ends where the
/// characters of `tokens::is_key` (`char::is_alphanumeric` and `_`) end, so
/// `spice²` is not `spice`.
fn back_to_spice(text: &str) -> Option<usize> {
    use super::{lines::strip_prefix_ci, tokens::is_key};
    const SPACES: [char; 2] = [' ', '\t'];
    let is_spice_line = |line: &str| {
        let s = strip_prefix_ci(line.trim_start_matches(SPACES), "simulator")?;
        // at least one space between `simulator` and `lang`
        let s = s.strip_prefix(SPACES)?.trim_start_matches(SPACES);
        let s = strip_prefix_ci(s, "lang")?;
        let s = s.trim_start_matches(SPACES).strip_prefix('=')?;
        let s = strip_prefix_ci(s.trim_start_matches(SPACES), "spice")?;
        // and the word `spice` ends
        (!s.starts_with(is_key)).then_some(())
    };
    let mut start = 0;
    for line in text.split('\n') {
        if is_spice_line(line).is_some() {
            return Some(start);
        }
        start += line.len() + 1;
    }
    None
}

/// Keeps the statement at `i` (after its keyword `cmd`) verbatim, with the
/// tokens that can be read from it. A command that is not in
/// [`KNOWN_COMMANDS`] also gives a warning. Returns the next statement.
fn keep_verbatim<'a>(
    i: LocatedSpan<'a>,
    cmd: Span,
    known: bool,
    ast: &mut LocalAST,
) -> LocatedSpan<'a> {
    let end = skip_statement(i);
    let raw = raw_span(i, end);
    let tokens = many0(multiline_sep(token))
        .parse_complete(i)
        .map(|(_, tokens)| tokens)
        .unwrap_or_default();
    if !known {
        ast.errors.push(ParseErrorInner::Unknown(cmd).record(i));
    }
    ast.unknown.push(UnknownBuilder { cmd, tokens, raw });
    skip_blank(end)
}

/// Parses statements into `ast` up to a statement that opens or closes a
/// body, includes a file, or is `.alter`, or up to the end of input. It
/// returns that step and the input after its statement.
///
/// `body` is the `.subckt` body that `ast` is in, or `None` at file level.
/// Only a body ends at `.ends`: at file level a `.ends` is an error.
///
/// It never fails: a statement that does not parse, or that parses only a
/// part of its logical line, becomes one error in `LocalAST::errors` (at the
/// start of that statement) and parsing resumes at the next logical line.
/// A failed block statement (`.subckt`, `.data`, `.lib <section>`) is
/// skipped up to and including its closing command, when it has one before
/// the `.end` of a top file (see `Blocks::skip`); else only its first
/// logical line is skipped, and its body is read here. A `.subckt` nested
/// too deep is skipped up to its `.ends`, or, when it has none, to the
/// `.end` of a top file or the end of input (see `Blocks::skip_nested`).
/// `blocks` holds the blocks of the file that `i` is in.
#[inline]
pub(super) fn local_ast<'a>(
    mut i: LocatedSpan<'a>,
    body: Option<Body<'a>>,
    blocks: &Blocks<'a>,
    ast: &mut LocalAST,
) -> (LocatedSpan<'a>, Step<'a>) {
    i = skip_blank(i);
    loop {
        if i.is_empty() {
            return (i, Step::Eof);
        }
        match statement(i, body, blocks.skip_prot, ast) {
            Ok((_i, None)) => {
                // `statement_end` already skipped the blank region after it
                debug_assert_eq!(skip_blank(_i).location_offset(), _i.location_offset());
                check_quoted_lines(i, _i, ast);
                i = _i;
            }
            Ok((_i, Some(step))) => {
                check_quoted_lines(i, _i, ast);
                return (_i, step);
            }
            Err(e) => {
                let too_deep = matches!(e.err, ParseErrorInner::NestingTooDeep { .. });
                ast.errors.push(e.record(i));
                i = skip_blank(match Block::at(i) {
                    Some(Block::Subckt) if too_deep => blocks.skip_nested(i),
                    Some(block) => blocks.skip(i, block, body),
                    None => skip_statement(i),
                });
            }
        }
    }
}

/// Records an error for the statement at `start`, which the parser read up to
/// `next`, if it has a line inside quotes that is not a `+` line. The statement
/// stays in `ast`: the query layer gives its own error for it (`quote_check`).
fn check_quoted_lines(start: LocatedSpan<'_>, next: LocatedSpan<'_>, ast: &mut LocalAST) {
    // (most statements are one line, so this costs them nothing)
    if next.location_line() <= start.location_line() + 1 {
        return;
    }
    let len = skip_statement(start).location_offset() - start.location_offset();
    if line_in_quotes(&start.fragment()[..len]) {
        ast.errors.push(ParseErrorInner::LineInQuotes.record(start));
    }
}

/// True when the text `s` of a statement has a line inside quotes that is not
/// a `+` line. Outside quotes, comment lines and blank lines are passed over
/// (golden `plus_after_cmtline`, `plus_after_blank`).
fn line_in_quotes(s: &str) -> bool {
    let mut quote = None;
    for (k, line) in s.lines().enumerate() {
        let line = line.trim_start();
        if k > 0 && !line.starts_with('+') {
            if quote.is_some() {
                return true;
            }
            continue;
        }
        for c in line.bytes() {
            match c {
                b'\'' | b'"' if quote.is_none() => quote = Some(c),
                b'$' if quote.is_none() => break,
                c if quote == Some(c) => quote = None,
                _ => {}
            }
        }
    }
    false
}

/// What a statement gives: the input at the next statement, and the step
/// when the statement ends the `LocalAST`.
type StatementResult<'a> = Result<(LocatedSpan<'a>, Option<Step<'a>>), Failure>;

/// Parses one statement into `ast`.
/// Returns `Some(step)` when the statement ends this `LocalAST`.
/// `body` is the `.subckt` body that `ast` is part of.
/// `skip_prot` is `ParseOptions::skip_prot`.
///
/// A statement must use its whole logical line (continuation lines
/// included), apart from spaces and comments. A statement that stops before
/// that fails, so a partial record never goes into `ast`.
/// On error, `ast` is unchanged.
///
/// On success the input is at the start of the next statement, after the
/// spaces, comments and empty lines (an include statement leaves the input
/// at the end of its line, which is the position of the include).
#[inline]
pub(super) fn statement<'a>(
    i: LocatedSpan<'a>,
    body: Option<Body<'a>>,
    skip_prot: bool,
    ast: &mut LocalAST,
) -> StatementResult<'a> {
    if i.fragment().starts_with('+') {
        // a continuation line without a statement before it
        return Err(ParseErrorInner::OrphanContinuation.into());
    }
    match char::<_, nom::error::Error<_>>('.').parse_complete(i) {
        Ok((after_dot, _)) => dot_command(i, after_dot, body, skip_prot, ast),
        Err(_) => element_line(i, ast),
    }
}

/// A line that is not a dot command: an element, or a form that is reported
/// and skipped (`simulator lang=`, a controlled source form that is not
/// supported).
#[inline]
fn element_line<'a>(mut i: LocatedSpan<'a>, ast: &mut LocalAST) -> StatementResult<'a> {
    if let Some((rest, e)) = simulator_lang(i) {
        ast.errors.push(e);
        return Ok((skip_blank(rest), None));
    }
    if let Some((keyword, pos)) = unsupported_controlled_form(i) {
        ast.errors.push(
            ParseErrorInner::Unsupported(format!(
                "Controlled source form `{keyword}` is not supported yet; the statement \
                 is skipped"
            ))
            .record(pos),
        );
        return Ok((skip_blank(skip_statement(i)), None));
    }
    let inst;
    (i, inst) = instance(i)?;
    i = statement_end(i)?;
    ast.instance.push(inst);
    Ok((i, None))
}

/// A dot command: `start` is at its `.`, `i` after the `.`.
#[inline]
fn dot_command<'a>(
    start: LocatedSpan<'a>,
    i: LocatedSpan<'a>,
    body: Option<Body<'a>>,
    skip_prot: bool,
    ast: &mut LocalAST,
) -> StatementResult<'a> {
    let (i, (cmd_str, cmd)) = key_str(i)?;
    let cmd_lower = cmd_str.to_lowercase();
    match canonical_cmd(&cmd_lower) {
        "lib" => dot_lib(i),
        "include" => dot_include(i),
        "model" => dot_model(start, i, ast),
        // `.macro`/`.eom` are `.subckt`/`.ends` (golden `macro_eom`)
        kw @ ("subckt" | "macro") => dot_subckt(start, i, kw, body),
        "data" => dot_data(i, ast),
        "option" => dot_option(i, ast),
        "param" => dot_param(i, ast),
        "global" => dot_global(i, ast),
        "connect" => dot_connect(i, ast),
        "protect" if !skip_prot => dot_protect_read(i, cmd, ast),
        "protect" => dot_protect_skipped(start, i, ast),
        "alter" => dot_alter(start, i, cmd, body),
        kw @ ("tran" | "op" | "dc" | "ac" | "temp" | "print" | "probe" | "meas" | "measure"
        | "hdl" | "save" | "tf" | "noise" | "sens" | "four") => {
            dot_analysis(start, i, kw, cmd, ast)
        }
        kw @ ("if" | "elseif") => dot_if(start, i, kw),
        kw @ ("else" | "endif") => dot_else(start, i, kw),
        "ic" => dot_node_volts(i, &mut ast.init_condition),
        "nodeset" => dot_node_volts(i, &mut ast.nodeset),
        kw @ ("ends" | "eom") => dot_ends(start, i, kw, body, ast),
        "end" => dot_end(start, i),
        // keep the statement verbatim; tokens are best-effort
        cmd_name => Ok((
            keep_verbatim(i, cmd, KNOWN_COMMANDS.contains(&cmd_name), ast),
            None,
        )),
    }
}

/// `.lib '<file>' <section>` includes a section; `.lib <section>` defines one,
/// which is skipped to its `.endl`.
fn dot_lib(mut i: LocatedSpan<'_>) -> StatementResult<'_> {
    let lib_info;
    (i, (_, lib_info)) = (loss_sep, lib).parse_complete(i)?;
    let next = statement_end(i)?;
    if let Some((file_name_str, section_str)) = lib_info {
        return Ok((
            i,
            Some(Step::Include {
                file_name: Path::new(file_name_str),
                section: Some(section_str),
            }),
        ));
    }
    Ok((next, None))
}

/// `.include '<file>'`
fn dot_include(mut i: LocatedSpan<'_>) -> StatementResult<'_> {
    let file_name;
    (i, (_, file_name)) = (loss_sep, path_str).parse_complete(i)?;
    statement_end(i)?;
    Ok((
        i,
        Some(Step::Include {
            file_name: Path::new(file_name),
            section: None,
        }),
    ))
}

/// `.model`: see [`model`]
fn dot_model<'a>(
    start: LocatedSpan<'a>,
    mut i: LocatedSpan<'a>,
    ast: &mut LocalAST,
) -> StatementResult<'a> {
    let _model;
    (i, _model) = model(i)?;
    i = statement_end(i)?;
    let name = span_text(start, _model.name);
    if name.starts_with(|c: char| c.is_ascii_digit()) {
        // golden `mos_digit_model`
        let err = ParseErrorInner::DigitFirstModel {
            element: "a `.model`",
            name: name.to_owned(),
            or_number: false,
            after_value: false,
        };
        return Err(Failure::at_word(err, _model.name));
    }
    ast.model.push(_model);
    Ok((i, None))
}

/// `.subckt` or `.macro` (`kw`): its header opens a body.
fn dot_subckt<'a>(
    start: LocatedSpan<'a>,
    i: LocatedSpan<'a>,
    kw: &str,
    body: Option<Body<'a>>,
) -> StatementResult<'a> {
    let keyword = if kw == "macro" { "macro" } else { "subckt" };
    // `subckt_header` checks the end of the header line, and `dot_ends`
    // checks the end of the `.ends` line.
    let (i, open) = subckt_header(i, start, keyword, body)?;
    Ok((i, Some(Step::Open(open))))
}

/// `.data`: see [`data`]
fn dot_data<'a>(mut i: LocatedSpan<'a>, ast: &mut LocalAST) -> StatementResult<'a> {
    let _data;
    (i, _data) = data(i)?;
    i = statement_end(i)?;
    ast.data.push(_data);
    Ok((i, None))
}

/// `.option`
fn dot_option<'a>(mut i: LocatedSpan<'a>, ast: &mut LocalAST) -> StatementResult<'a> {
    let options;
    (i, options) = many0(preceded(list_sep, option)).parse_complete(i)?;
    i = opt(trailing_commas).parse_complete(i)?.0;
    i = statement_end(i)?;
    ast.option.extend(options);
    Ok((i, None))
}

/// The next item of a `.param` statement, after its separator. A name with
/// no value is not an item right after a `+` in the middle of a line:
/// `.param x = a + b` is arithmetic with spaces, which the value grammar
/// does not read (the module doc of `tokens::values`), not `x=a` and a name
/// `b` with no value. The items end there, and the statement fails on the
/// text that is left, as it does for `a + 2`.
fn next_param_item(i: LocatedSpan) -> IResult<LocatedSpan, ParamItem> {
    let (at_item, ()) = list_sep(i)?;
    let (rest, item) = param_item(at_item)?;
    if matches!(item, ParamItem::NoValue(_)) && plus_on_the_line(i, at_item) {
        return Err(nom::Err::Error(nom::error::Error::new(
            at_item,
            ErrorKind::Verify,
        )));
    }
    Ok((rest, item))
}

/// Whether the separator from `from` to `to` starts with a `+` on the line
/// of `from`: after spaces only, with no line break or comment before it.
/// (A `+` that starts a line is a continuation line.)
fn plus_on_the_line(from: LocatedSpan, to: LocatedSpan) -> bool {
    let separator = &from.fragment()[..to.location_offset() - from.location_offset()];
    separator.trim_start_matches([' ', '\t']).starts_with('+')
}

/// `.param`: values and function definitions. An item with no value is
/// skipped with a warning at its name, and the other items are read.
fn dot_param<'a>(i: LocatedSpan<'a>, ast: &mut LocalAST) -> StatementResult<'a> {
    let (mut next, items) = many0(next_param_item).parse_complete(i)?;
    next = opt(trailing_commas).parse_complete(next)?.0;
    next = statement_end(next)?;
    for item in items {
        match item {
            ParamItem::Func(f) => ast.param_func.push(f),
            ParamItem::Value(kv) => ast.param.push(kv),
            ParamItem::NoValue(k) => {
                let name = span_text(i, k).to_owned();
                let pos = Pos {
                    start: k.start,
                    line_num: k.line_num.get(),
                };
                ast.errors
                    .push(ParseErrorInner::ParamNoValue { name }.with(Some(pos)));
            }
        }
    }
    Ok((next, None))
}

/// `.global`
fn dot_global<'a>(mut i: LocatedSpan<'a>, ast: &mut LocalAST) -> StatementResult<'a> {
    let names;
    // (HSPICE also takes commas: `.global vdd,vss`, probes)
    (i, names) = many1(preceded(node_sep, name)).parse_complete(i)?;
    i = statement_end(i)?;
    ast.global.extend(names);
    Ok((i, None))
}

/// `.connect`: see [`connect`]
fn dot_connect<'a>(i: LocatedSpan<'a>, ast: &mut LocalAST) -> StatementResult<'a> {
    let (next, c) = connect(i)?;
    ast.connect.push(c);
    Ok((next, None))
}

/// `.prot` when its region is read (`ParseOptions::skip_prot` is off): only a
/// `.prot freelib` block is skipped (see [`encrypted_block`]).
fn dot_protect_read<'a>(i: LocatedSpan<'a>, cmd: Span, ast: &mut LocalAST) -> StatementResult<'a> {
    let i = match encrypted_block(i) {
        Some((rest, e)) => {
            ast.errors.push(e);
            skip_blank(rest)
        }
        None => keep_verbatim(i, cmd, true, ast),
    };
    Ok((i, None))
}

/// `.prot` when its region is skipped (`ParseOptions::skip_prot`): the region
/// ends at the `.unprot` line. Its text, including the rest of the `.prot`
/// line, is not parsed.
fn dot_protect_skipped<'a>(
    start: LocatedSpan<'a>,
    i: LocatedSpan<'a>,
    ast: &mut LocalAST,
) -> StatementResult<'a> {
    let first = start.location_line();
    let i = match unprot(i) {
        Some((next, last)) => {
            ast.protected.push((first, last));
            next
        }
        None => {
            // The region takes the rest of the input.
            let end = i.take_from(i.len());
            let mut last = end.location_line();
            if i.fragment().ends_with('\n') && last > first {
                last -= 1;
            }
            ast.protected.push((first, last));
            ast.errors
                .push(ParseErrorInner::MissingUnprot.record(start));
            end
        }
    };
    Ok((i, None))
}

/// `.alter`: the statements after it belong to an `.alter` run.
fn dot_alter<'a>(
    start: LocatedSpan<'a>,
    i: LocatedSpan<'a>,
    cmd: Span,
    body: Option<Body<'a>>,
) -> StatementResult<'a> {
    if body.is_some() {
        return Err(ParseErrorInner::AlterInSubckt.into());
    }
    // The rest of the line is the title of the run.
    let next = skip_blank(skip_statement(i));
    let stmt = UnknownBuilder {
        cmd,
        tokens: Vec::new(),
        raw: raw_text(i, i.len()),
    };
    Ok((
        next,
        Some(Step::Alter {
            pos: Pos::new(start),
            stmt,
        }),
    ))
}

/// Analysis and output commands (`kw`): kept as raw tokens, not reported as
/// errors. When their text does not read as tokens (`.meas … when v(a)=0.5`,
/// `.hdl "x.va"`), the command is kept without tokens.
fn dot_analysis<'a>(
    start: LocatedSpan<'a>,
    i: LocatedSpan<'a>,
    kw: &str,
    cmd: Span,
    ast: &mut LocalAST,
) -> StatementResult<'a> {
    // A `{` or `}`, also inside quotes, fails the statement: HSPICE rejects
    // it (golden `brace_temp`, `brace_quoted_temp`, `brace_meas`), and it
    // must not lose its value with no error. HSPICE only ignores a `.print`
    // or `.probe` output with braces, with a warning (golden `brace_print`,
    // `brace_probe`, `brace_probe_quoted`): that line is kept, and the
    // lowering gives the warning.
    if !matches!(kw, "print" | "probe") && has_braces(start) {
        return Err(ParseErrorInner::Nom(ErrorKind::Char).into());
    }
    let end = skip_statement(i);
    // HSPICE rejects a group in a `.temp` line (probes `.temp (50)`,
    // `.temp (25+25)`, `.temp 25 (50)`: "syntax error at or before "("").
    let len = end.location_offset() - i.location_offset();
    if kw == "temp" && group_outside_quotes(&i.fragment()[..len]) {
        return Err(ParseErrorInner::Nom(ErrorKind::Char).into());
    }
    let raw = raw_span(i, end);
    let tokens = match many0(multiline_sep(token)).parse_complete(i) {
        Ok((rest, tokens)) if statement_end(rest).is_ok() => tokens,
        _ => Vec::new(),
    };
    ast.unknown.push(UnknownBuilder { cmd, tokens, raw });
    Ok((skip_blank(end), None))
}

/// `.if` or `.elseif` (`kw`) with its condition
fn dot_if<'a>(start: LocatedSpan<'a>, mut i: LocatedSpan<'a>, kw: &str) -> StatementResult<'a> {
    let cond;
    (i, cond) = condition(i)?;
    let next = statement_end(i)?;
    let line = if kw == "if" {
        CondLine::If(cond)
    } else {
        CondLine::ElseIf(cond)
    };
    let pos = Pos::new(start);
    Ok((next, Some(Step::Cond { line, pos })))
}

/// `.else` or `.endif` (`kw`)
fn dot_else<'a>(start: LocatedSpan<'a>, i: LocatedSpan<'a>, kw: &str) -> StatementResult<'a> {
    let next = statement_end(i)?;
    let line = if kw == "else" {
        CondLine::Else
    } else {
        CondLine::EndIf
    };
    let pos = Pos::new(start);
    Ok((next, Some(Step::Cond { line, pos })))
}

/// `.ic` or `.nodeset`: the node voltages go to `into`
fn dot_node_volts<'a>(
    mut i: LocatedSpan<'a>,
    into: &mut Vec<(Span, ValueBuilder, Option<Span>)>,
) -> StatementResult<'a> {
    let volts;
    (i, volts) = node_volts(i)?;
    i = statement_end(i)?;
    into.extend(volts);
    Ok((i, None))
}

/// `.ends` or `.eom` (`kw`): the body ends.
fn dot_ends<'a>(
    start: LocatedSpan<'a>,
    mut i: LocatedSpan<'a>,
    kw: &str,
    body: Option<Body<'a>>,
    ast: &mut LocalAST,
) -> StatementResult<'a> {
    if body.is_none() {
        // A `.ends` with no open `.subckt` (HSPICE rejects it) fails, so it
        // does not end the file.
        let keyword = if kw == "eom" { "eom" } else { "ends" };
        return Err(ParseErrorInner::StrayEnds { keyword }.into());
    }
    // (the name may be in parentheses, as in `.subckt (via) a b`, and a comma
    // is a delimiter there too: `.ends,c1`, probes)
    (i, _) = opt((node_sep, name)).parse_complete(i)?;
    (i, _) = opt(many1(one_of("),"))).parse_complete(i)?;
    // the end of the statement, with its `+` lines
    let end = skip_statement(i).location_offset();
    i = match statement_end(i) {
        Ok(next) => next,
        Err(e) => {
            // Keep the `.ends` and record the error here: if the `.ends`
            // failed, the body would take the rest of the parent.
            ast.errors.push(e.record(start));
            skip_blank(skip_statement(i))
        }
    };
    Ok((i, Some(Step::Close { end })))
}

/// `.end`
fn dot_end<'a>(start: LocatedSpan<'a>, i: LocatedSpan<'a>) -> StatementResult<'a> {
    // HSPICE ends the deck at a `.end` line also when other text follows the
    // keyword, and it reads none of that text (golden `end_quoted_arg`,
    // `end_kv_arg`). `BlockLines::scan` stops at every `.end` line too.
    let next = skip_blank(skip_statement(i));
    Ok((
        next,
        Some(Step::End {
            pos: Pos::new(start),
        }),
    ))
}

/// True when the statement at `i` has a `{` or a `}` outside its `$`
/// comments and its `*` comment lines, also inside quotes (as the
/// lowering's check of a failed statement).
fn has_braces(i: LocatedSpan<'_>) -> bool {
    let len = skip_statement(i).location_offset() - i.location_offset();
    i.fragment()[..len].lines().any(|line| {
        let code = line.trim_start();
        !code.starts_with('*') && code[..code.find('$').unwrap_or(code.len())].contains(['{', '}'])
    })
}

/// True when the text `s` of a statement has a `(` outside its quotes and its
/// `$` comment.
fn group_outside_quotes(s: &str) -> bool {
    s[..s.find('$').unwrap_or(s.len())]
        .split(['\'', '"'])
        .step_by(2)
        .any(|outside| outside.contains('('))
}

/// The condition of an `.if` or `.elseif` line: the text in its parentheses,
/// on the one line. HSPICE reads nothing else here: no braces, no group after
/// the group, no `+` line (decks `if2_brace`, `if2_paren_then_more`,
/// `if2_plus_*`).
fn condition(i: LocatedSpan<'_>) -> Result<(LocatedSpan<'_>, Span), Failure> {
    let (i, _) = space(i)?;
    let text: &str = i.fragment();
    let line = &text[..text.find('\n').unwrap_or(text.len())];
    let bad = || ParseErrorInner::Nom(ErrorKind::Char);
    if !line.starts_with('(') {
        return Err(Failure::at(bad(), i));
    }
    let mut depth = 0_usize;
    let mut quote = None;
    let end = line
        .char_indices()
        .find_map(|(k, c)| {
            match (quote, c) {
                (Some(q), c) if c == q => quote = None,
                (Some(_), _) => {}
                (None, '\'' | '"') => quote = Some(c),
                (None, '(') => depth += 1,
                (None, ')') => {
                    depth -= 1;
                    if depth == 0 {
                        return Some(k);
                    }
                }
                _ => {}
            }
            None
        })
        .ok_or_else(bad)?;
    if line[1..end].trim().is_empty() {
        return Err(Failure::at(bad(), i));
    }
    let inner = i.take_from(1);
    let start = inner.location_offset();
    let cond = Span::new(start, start + end - 1, i.location_line());
    Ok((i.take_from(end + 1), cond))
}

#[cfg(test)]
mod tests;
