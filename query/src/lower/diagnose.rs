//! The diagnostics of what the parser could not read: each parser error
//! as a code and a plain-English message (what is wrong, then what the
//! loader did), and the quote forms of a value text that HSPICE rejects.

use super::Lower;
use crate::{
    api::Level,
    model::{LocIdx, TextRef},
    text::{QuoteFault, has_braces, line_at, raw_quote_fault},
};
use netlist_db::{ParseError, ParseErrorInner};

/// What becomes of a parser error.
enum Disposition {
    /// No diagnostic: another check reports it.
    Drop,
    /// A lone CR, at the line that it ends: one warning for each file.
    LoneCr(u32),
    /// A diagnostic with this level, code and text (before the line).
    Report {
        level: Level,
        code: &'static str,
        what: String,
    },
}

/// The `{...}` message: HSPICE rejects braces (golden `param_braces`,
/// `param_braces_param`, and in quotes `brace_quoted_param`,
/// `brace_quoted_elem`, `brace_quoted_fn`).
const BRACES: &str = "`{...}` is not an expression in HSPICE P-2019.06: it reads `{` and `}` as `[` and `]`, also inside quotes, and rejects this deck. Write the expression in quotes without braces, `'...'`. The statement was skipped, so it gives no value";

/// The `.step` message: HSPICE P-2019.06 has no `.step` command, it warns
/// and runs the deck (golden `step_param`, `step_plain`, `step_lin`).
const STEP: &str = "unknown command `.step`: HSPICE P-2019.06 ignores it with a warning (`unknown command \".step\" is ignored`) and sweeps nothing. It was ignored";

/// What becomes of the error `e` of a file with the text `text`.
fn classify(e: &ParseError, text: &str) -> Disposition {
    use ParseErrorInner as E;
    match &e.err {
        // a file that is not UTF-8 has its own warning (`non_utf8`), and a
        // line inside quotes its own error (`Lower::quote_check`)
        E::Encoding(_) | E::LineInQuotes => return Disposition::Drop,
        E::LoneCr { line } => return Disposition::LoneCr(*line),
        _ => {}
    }
    let braces = matches!(
        e.err,
        E::Nom(_)
            | E::TrailingText
            | E::NoValue { .. }
            | E::BadValue { .. }
            // `V1 a 0 DC {x}`: "`DC` has no value after it"
            | E::BadSource { .. }
            // `D1 a b dmod area={x}`: the failed `area=` reads as a
            // node, so "a diode needs 2 nodes before its model name"
            | E::NodeCount { .. }
            | E::NoModel { .. }
            | E::NoSubcktName
            | E::TooManyValues { .. }
            | E::ValueThenModel { .. }
            | E::BadPositional { .. }
            | E::DigitFirstModel { .. }
            | E::NotModelName { .. }
    ) && e.pos.is_some_and(|p| has_braces(text, p.start));
    let step = matches!(&e.err, E::Unknown(cmd)
        if text[cmd.start..cmd.end()].eq_ignore_ascii_case("step"));
    let line = e.pos.map(|p| line_at(text, p.start));
    let (level, code, what) = if braces {
        (Level::Error, "braces", BRACES.to_owned())
    } else if step {
        (Level::Warning, "unknown_command", STEP.to_owned())
    } else {
        let (code, what) = describe(&e.err, text, line.as_deref());
        // (an item that the parser skipped with a warning)
        let level = if let E::ParamNoValue { .. } = e.err {
            Level::Warning
        } else {
            Level::Error
        };
        (level, code, what)
    };
    let what = match &line {
        Some(line) => format!("{what}. Line: `{line}`"),
        None => what,
    };
    Disposition::Report { level, code, what }
}

/// The code and the plain-English text of a parser error of file `text`
/// that [`classify`] reports with its own text: what is wrong, then what
/// the loader did. `line` is the text of its line.
fn describe(err: &ParseErrorInner, text: &str, line: Option<&str>) -> (&'static str, String) {
    use ParseErrorInner as E;
    const SKIPPED: &str = "The statement was skipped";
    match err {
        E::IO(e) => (
            "file_unreadable",
            format!("cannot read the included file: {e}. Its statements are missing"),
        ),
        E::NoLibSection { path, section } => (
            "lib_section_missing",
            format!(
                "section `{section}` is not in \"{}\". This `.lib` call loads nothing",
                path.display()
            ),
        ),
        E::Nom(_) | E::OrphanContinuation => ("syntax_error", format!("syntax error. {SKIPPED}")),
        E::DuplicateSubckt(_) => ("duplicate_subckt", err.to_string()),
        E::Unsupported(what) => ("unsupported_form", what.clone()),
        E::NonHspice(what) => ("not_hspice", what.clone()),
        E::Internal(what) => ("parser_failed", what.clone()),
        E::IncludeLimit(what) => ("include_limit", what.clone()),
        E::Encrypted { .. } => ("encrypted_block", err.to_string()),
        // `classify` handles these; the parser does not construct
        // `CircularDefinition` (the walk finds include cycles:
        // `Lower::include_cycle`)
        E::Encoding(_) | E::LoneCr { .. } | E::LineInQuotes | E::CircularDefinition(..) => {
            unreachable!("not described: {err:?}")
        }
        E::StrayCond { .. } | E::AfterElse { .. } => {
            ("if_block_form", format!("{err}. The line was skipped"))
        }
        E::MissingEndif => ("if_block_form", format!("{err}. The block ends here")),
        E::TitleIsElement => ("title_is_element", err.to_string()),
        E::Unknown(cmd) => (
            "unknown_command",
            format!(
                "unknown command `.{}`. It was ignored",
                &text[cmd.start..cmd.end()]
            ),
        ),
        E::StrayEnds { .. } => ("stray_ends", format!("{err}. It was ignored")),
        E::MissingEnds { .. } => (
            "missing_ends",
            format!("{err}. The definition takes the rest of the file"),
        ),
        E::TrailingText => {
            let ends = line.is_some_and(|l| {
                let l = l.to_ascii_lowercase();
                l.starts_with(".ends") || l.starts_with(".eom")
            });
            let then = if ends {
                "The text was ignored, and the line still ends its definition"
            } else {
                SKIPPED
            };
            ("trailing_text", format!("{err}. {then}"))
        }
        E::AlterInSubckt => ("alter_in_subckt", format!("{err}. {SKIPPED}")),
        E::MissingUnprot => (
            "missing_unprot",
            format!("{err}. The rest of the file is protected and was not parsed"),
        ),
        E::NestingTooDeep { .. } => ("nesting_too_deep", err.to_string()),
        E::PlusAfterTitle => ("plus_after_title", format!("{err}. Its lines were skipped")),
        E::NodeCount { .. } => ("node_count", format!("{err}. {SKIPPED}")),
        E::NoModel { .. } => ("no_model", format!("{err}. {SKIPPED}")),
        E::NoSubcktName => ("no_subckt_name", format!("{err}. {SKIPPED}")),
        E::TooManyValues { .. } => ("too_many_values", format!("{err}. {SKIPPED}")),
        E::ValueThenModel { .. } => ("value_then_model", format!("{err}. {SKIPPED}")),
        E::BadPositional { .. } => ("bad_positional", format!("{err}. {SKIPPED}")),
        E::DigitFirstModel { .. }
        | E::NotModelName {
            digit_first: true, ..
        } => ("digit_first_model", format!("{err}. {SKIPPED}")),
        E::NotModelName { .. } => ("bad_model_name", format!("{err}. {SKIPPED}")),
        E::BadSource { .. } => ("bad_source", format!("{err}. {SKIPPED}")),
        E::NoValue { .. } => ("no_value", format!("{err}. {SKIPPED}")),
        E::BadValue { .. } => ("bad_value", format!("{err}. {SKIPPED}")),
        E::ConnectNodes { .. } => ("connect_form", format!("{err}. {SKIPPED}")),
        E::ParamNoValue { .. } => (
            "param_no_value",
            format!("{err}. Only this item was skipped"),
        ),
    }
}

impl<'p> Lower<'p> {
    /// Adds the error `e` of file `pid` as a diagnostic.
    pub(super) fn parse_error(&mut self, e: &ParseError, pid: usize) {
        let text: &str = &self.texts[pid];
        match classify(e, text) {
            Disposition::Drop => {}
            Disposition::LoneCr(line) => {
                // one warning for each file, also when it is read for two
                // `.lib` sections, at the line that the first lone CR ends
                let paths = self.paths;
                if self.warned.lone_cr.insert(&paths[pid]) {
                    // the line of the file, when the text left lines out
                    let message = match self.maps.get(pid) {
                        Some(Some(m)) => {
                            let err = ParseErrorInner::LoneCr {
                                line: m.file_line(line),
                            };
                            format!("\"{}\": {err}", paths[pid])
                        }
                        _ => format!("\"{}\": {}", paths[pid], e.err),
                    };
                    let loc = LocIdx {
                        file: pid as u32,
                        line,
                    };
                    self.diag(Level::Warning, "lone_cr", message, Some(loc));
                }
            }
            Disposition::Report { level, code, what } => {
                let loc = e.pos.map(|p| LocIdx {
                    file: pid as u32,
                    line: p.line_num,
                });
                if let ParseErrorInner::MissingEnds { .. } = e.err
                    && let Some(loc) = loc
                {
                    self.net.missing_ends.push(loc);
                }
                self.diag(level, code, what, loc);
            }
        }
    }

    /// The Error for the value text `t` of a parameter on line `loc` when
    /// HSPICE rejects the deck for it: a line inside quotes that is not a
    /// `+` line, a `*` comment line inside open parentheses, or a `$` inside
    /// quotes (see [`crate::text::one_line`], [`crate::text::quote_fault`]).
    /// Parameter resolution gives no value for such a text.
    pub(super) fn quote_check(&mut self, t: TextRef, loc: LocIdx) {
        let text: &'p str = &self.texts[t.file as usize];
        let (start, end) = (t.start as usize, t.end as usize);
        let raw = &text[start..end];
        if !raw.contains(['\n', '$']) {
            return;
        }
        let quoted = start > 0 && text.as_bytes()[start - 1] == b'\'';
        let (code, what) = match raw_quote_fault(raw, quoted) {
            None => return,
            Some(QuoteFault::CommentLine) => (
                "quoted_comment_line",
                "a line inside quotes that is not a `+` line (a `*` or `$` comment line, a blank line, or a line with only spaces): HSPICE P-2019.06 does not go on with the quoted text on the `+` line after it, and it rejects this deck (golden `quoted_cmtline`, `quoted_dollarline_elem`, `quoted_blank_line`, `quoted_spaces_elem`: \"string misses dexter quotation mark\"). A `+` line with no text inside quotes is passed over (golden `quoted_plus_empty_elem`), and outside quotes a `+` line after a comment line or a blank line goes on with the statement (golden `plus_after_cmtline`, `plus_after_blank`)",
            ),
            Some(QuoteFault::ParenCommentLine) => (
                "paren_comment_line",
                "a `*` comment line inside open parentheses with no quotes: HSPICE P-2019.06 reads the comment line as a part of the expression, and it rejects this deck (golden `paren_cmtline_call`: \"Illegal character in statement\"). A blank line there is passed over (golden `paren_blank_call`)",
            ),
            Some(QuoteFault::Dollar) => (
                "quoted_dollar",
                "a `$` inside quotes: HSPICE P-2019.06 does not read it as the start of a comment there, and it rejects this deck (golden `rcl_quoted_dollar`: \"Undefined parameter or function definition\"; `rcl_quoted_dollar_line`: \"Illegal character in statement\")",
            ),
        };
        let message = format!(
            "{what}. Answers give no value for this text. Line: `{}`",
            line_at(text, start)
        );
        self.diag(Level::Error, code, message, Some(loc));
    }
}
