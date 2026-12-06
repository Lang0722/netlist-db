//! The diagnostics of a parse and of the netlist build: [`ParseError`],
//! their one classification ([`Severity`]) and their log lines (target
//! `netlist_db::err`).

mod styles;

use crate::span::{FileId, LocatedSpan, Pos, Span};
use styles::Styles;

use core::fmt;
use indexmap::IndexMap;
use nom::error::ErrorKind;
use std::{borrow::Cow, io, path::PathBuf};

impl From<nom::Err<nom::error::Error<LocatedSpan<'_>>>> for ParseError {
    #[inline]
    fn from(e: nom::Err<nom::error::Error<LocatedSpan<'_>>>) -> Self {
        match e {
            nom::Err::Incomplete(_) => unreachable!(),
            nom::Err::Failure(e) | nom::Err::Error(e) => {
                ParseErrorInner::Nom(e.code).record(e.input)
            }
        }
    }
}
impl From<nom::Err<nom::error::Error<LocatedSpan<'_>>>> for ParseErrorInner {
    #[inline]
    fn from(e: nom::Err<nom::error::Error<LocatedSpan<'_>>>) -> Self {
        match e {
            nom::Err::Incomplete(_) => Self::Nom(ErrorKind::Complete),
            nom::Err::Failure(e) | nom::Err::Error(e) => Self::Nom(e.code),
        }
    }
}
impl From<io::Error> for ParseError {
    fn from(value: io::Error) -> Self {
        Self {
            pos: None,
            at: None,
            err: ParseErrorInner::IO(value),
        }
    }
}

#[derive(Debug)]
pub enum ParseErrorInner {
    IO(std::io::Error),
    NoLibSection {
        path: PathBuf,
        section: String,
    },
    /// Nom Error
    Nom(ErrorKind),
    /// `.endif`, `.else` or `.elseif` with no open `.if`
    StrayCond {
        keyword: &'static str,
    },
    /// `.else` or `.elseif` after the `.else` of a block
    AfterElse {
        keyword: &'static str,
    },
    /// An `.if` block with no `.endif` at the end of its level, at `.alter`, or
    /// at `.ends`
    MissingEndif,
    /// Unknown dot-command; it is kept as-is in [`crate::ast::Unknown`]
    Unknown(Span),
    CircularDefinition(IndexMap<FileId, Option<Pos>>, usize),
    /// A continuation line (`+ ...`) without a statement before it
    OrphanContinuation,
    /// A subckt defined twice in the same scope; the later definition wins
    DuplicateSubckt(String),
    /// Valid syntax that this parser does not support yet
    Unsupported(String),
    /// Syntax that is not HSPICE (e.g. a Spectre directive); it is ignored
    NonHspice(String),
    /// A parser task failed
    Internal(String),
    /// A block encrypted for HSPICE (`.prot freelib`), skipped
    Encrypted {
        lines: usize,
    },
    /// The file is not valid UTF-8; it was read anyway
    Encoding(String),
    /// The file (or `.lib` section) has lone CR line ends, which were read
    /// as line ends. `line` is the line that the first one ends.
    LoneCr {
        line: u32,
    },
    /// The first line of a top-level file, read as its title (as in HSPICE),
    /// is also a well-formed element
    TitleIsElement,
    /// A `.ends` (or `.eom`) with no open `.subckt` (or `.macro`)
    StrayEnds {
        /// `ends` or `eom`
        keyword: &'static str,
    },
    /// A `.subckt` (or `.macro`) body that reaches the end of its file
    /// without `.ends` (or `.eom`)
    MissingEnds {
        /// `subckt` or `macro`
        keyword: &'static str,
        subckt: String,
    },
    /// Text after a complete statement, on its line or on a `+` line
    TrailingText,
    /// An `.alter` line in a `.subckt` body
    AlterInSubckt,
    /// An include that goes past a limit (see `parser::IncludeLimits`): the include
    /// is skipped
    IncludeLimit(String),
    /// A `.prot` region that reaches the end of its file without `.unprot`
    MissingUnprot,
    /// A `.subckt` (or `.macro`) nested deeper than `limit` levels, also
    /// through `.include` lines. Its definition is skipped, so the parser
    /// and `Files::build` do not recurse further.
    NestingTooDeep {
        /// `subckt` or `macro`
        keyword: &'static str,
        subckt: String,
        limit: usize,
    },
    /// A `+` line right after the skipped title line (golden `title_plus`)
    PlusAfterTitle,
    /// A line inside quotes that is not a `+` line (golden `quoted_cmtline`,
    /// `quoted_blank_line`, `quoted_spaces_elem`, `quoted_dollarline_param`)
    LineInQuotes,
    /// An element with the wrong number of nodes before its model name
    NodeCount {
        /// `a MOSFET`, `a BJT`, `a diode`
        element: &'static str,
        /// `3 to 7`
        want: &'static str,
        found: usize,
    },
    /// An element line without its model name
    NoModel {
        element: &'static str,
    },
    /// An `X` line without a subcircuit name
    NoSubcktName,
    /// More numbers after the model name of an `M`, `D` or `Q` line, or
    /// after the value of an R, C or L line, than parameter names for them
    TooManyValues {
        /// `a MOSFET`, `a diode`, `a BJT`, `a resistor`
        element: &'static str,
        found: usize,
        /// The names of the numbers, in order: `l w ad as pd ps nrd nrs`
        names: &'static [&'static str],
        /// `its model name` or `its value`
        after: &'static str,
    },
    /// An R or C line with a value and then a model name, which HSPICE
    /// does not read in that order (golden `res_value_model`,
    /// `cap_value_model`; L reads it, golden `ind_value_model`)
    ValueThenModel {
        /// `a resistor`, `a capacitor`
        element: &'static str,
        model: String,
        /// What HSPICE does with the line
        what: &'static str,
    },
    /// A token that is not a number or a quoted expression where the
    /// numbers after the value of an R, C or L line go
    BadPositional {
        /// `a resistor`, `a capacitor`, `an inductor`
        element: &'static str,
        token: String,
        /// The names of the numbers, in order: `tc1 tc2`
        names: &'static [&'static str],
    },
    /// A model name that starts with a digit, on a `.model` line or in the
    /// place of the model name of an element line (golden
    /// `mos_digit_model`, `mos_digit_model_ref`). On an R, C or L line, it
    /// fires only for a word right after the value with no model name
    /// before it (`after_value`): for R and C that is the place of `tc1`,
    /// where HSPICE reads no model name (golden `res_value_model`,
    /// `cap_value_model`, `res_tc_positional`, `cl_tc_positional`), and
    /// for L the place of the model name (golden `ind_value_model`). After
    /// a model name and a value, and in the place of `tc2`, the letters
    /// after a number are ignored, so no word there is this error.
    DigitFirstModel {
        /// `a MOSFET`, `a resistor`, ``a `.model` ``
        element: &'static str,
        name: String,
        /// The place can also hold a number (an element line): a number
        /// with other letters after its scale (`5vnmos`, `10pF`) is read
        /// as a name there.
        or_number: bool,
        /// The place is right after the value of an R, C or L line, with
        /// no model name before it.
        after_value: bool,
    },
    /// The first token after the nodes of an R, C or L line, before its
    /// value or `r=`, where a model name goes, that is not a model name:
    /// it starts with a digit (`10pF`, `5vnmos`; HSPICE rejects such a
    /// model name, golden `mos_digit_model`), or it has a character that
    /// model names do not have (`rmod-1`)
    NotModelName {
        /// `a resistor`, `a capacitor`, `an inductor`
        element: &'static str,
        token: String,
        /// The token starts with a digit (else it has a character that
        /// model names do not have)
        digit_first: bool,
    },
    /// A V or I line whose source parts are not in a form that HSPICE
    /// reads (golden `src_order_fn_first`)
    BadSource {
        /// `a voltage source`, `a current source`
        element: &'static str,
        /// What is wrong, and what to write
        what: &'static str,
    },
    /// An R, C or L line without a value and without parameters
    NoValue {
        /// `a resistor`, `a capacitor`, `an inductor`
        element: &'static str,
        /// `r`, `c`, `l`
        key: &'static str,
    },
    /// An R, C or L line with text after its nodes that is not a value, a
    /// model name or a `key=value` parameter (`R1 a b {x}`)
    BadValue {
        /// `a resistor`, `a capacitor`, `an inductor`
        element: &'static str,
    },
    /// A `.connect` line that is not two node names: none, one, more than
    /// two, or a word that is not a node name (a `key=value`, a quoted
    /// text). The statement is skipped (as a `.global` with no name).
    ConnectNodes {
        /// What the line has instead.
        found: ConnectFound,
    },
    /// A `.param` item with a name and no value: a name alone (`.param a`),
    /// or a name and `=` with no value after it (`.param a=`, `a` of
    /// `.param a= b=1`). The item is skipped, so the parameter is not
    /// defined; the other items of the statement are read. HSPICE rejects
    /// the deck with a syntax error (decks `pn_*` of
    /// `scripts/hspice_kit/param_no_value`): reading on is the owner's
    /// choice, and the text says so.
    ParamNoValue {
        name: String,
    },
}

/// What a `.connect` line that is not two node names has
/// ([`ParseErrorInner::ConnectNodes`]).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ConnectFound {
    /// Node names only, and not two: their number.
    Names(usize),
    /// A word that is not a node name (a `key=value`, a quoted text),
    /// after `after` node names.
    NotAName { after: usize },
}

impl fmt::Display for ParseErrorInner {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::IO(e) => write!(f, "{e}"),
            Self::NoLibSection { path, section } => write!(
                f,
                "Can NOT find section [{section}] in file {}",
                path.display()
            ),
            Self::Nom(_) => write!(f, "Syntax error"),
            Self::StrayCond { keyword } => write!(f, "`.{keyword}` with no open `.if`"),
            Self::AfterElse { keyword } => write!(f, "`.{keyword}` after the `.else` of the block"),
            Self::MissingEndif => write!(f, "`.endif` is missing"),
            Self::Unknown(span) => write!(f, "{span:?}"),
            Self::CircularDefinition(..) => write!(f, "Circular definition"),
            Self::OrphanContinuation => write!(f, "Continuation line without a statement"),
            Self::DuplicateSubckt(name) => write!(f, "Duplicate definition of subckt `{name}`"),
            Self::Unsupported(msg)
            | Self::NonHspice(msg)
            | Self::Internal(msg)
            | Self::Encoding(msg)
            | Self::IncludeLimit(msg) => write!(f, "{msg}"),
            Self::Encrypted { lines } => write!(f, "Encrypted block of {lines} line(s) skipped"),
            Self::LoneCr { line } => write!(
                f,
                "Lone CR line ends were read as line ends (the first one ends line {line}). \
                 HSPICE on Windows reads a lone CR as a space: to it these lines are one line, \
                 and a file with only CR line ends is one title line"
            ),
            Self::TitleIsElement => write!(f, "The title line is also an element"),
            Self::StrayEnds { keyword } => {
                write!(f, "`.{keyword}` without an open `.subckt` or `.macro`")
            }
            Self::MissingEnds { keyword, subckt } => {
                write!(
                    f,
                    "`.{keyword} {subckt}` has no `.{}`",
                    end_keyword(keyword)
                )
            }
            Self::TrailingText => write!(f, "text after the end of the statement"),
            Self::AlterInSubckt => write!(f, "`.alter` inside a `.subckt`"),
            Self::MissingUnprot => write!(f, "`.prot` has no `.unprot`"),
            Self::NestingTooDeep {
                keyword,
                subckt,
                limit,
            } => write!(
                f,
                "`.{keyword} {subckt}` is nested deeper than {limit} levels: its definition is skipped"
            ),
            Self::PlusAfterTitle => write!(
                f,
                "a `+` line right after the title line: HSPICE rejects the deck"
            ),
            Self::LineInQuotes => write!(
                f,
                "a line inside quotes is not a `+` line (a comment line or a blank line): \
                 HSPICE rejects the deck"
            ),
            Self::NodeCount {
                element,
                want,
                found,
            } => write!(
                f,
                "{element} needs {want} nodes before its model name, but this line has {found}"
            ),
            Self::NoModel { element } => write!(f, "{element} line has no model name"),
            Self::NoSubcktName => write!(f, "an `X` line has no subcircuit name"),
            Self::TooManyValues {
                element,
                found,
                names,
                after,
            } => write!(
                f,
                "{element} line has {found} numbers after {after}, but at most {} {} read ({})",
                names.len(),
                if names.len() == 1 { "is" } else { "are" },
                names.join(" ")
            ),
            Self::ValueThenModel {
                element,
                model,
                what,
            } => write!(
                f,
                "{element} line has a value and then a model name (`{model}`): HSPICE {what}. Write the model name first"
            ),
            Self::BadPositional {
                element,
                token,
                names,
            } => write!(
                f,
                "{element} line has `{token}` after its value, where only numbers or quoted expressions ({}) and `key=value` parameters may follow",
                names.join(" ")
            ),
            Self::DigitFirstModel {
                element,
                name,
                or_number,
                after_value,
            } => write!(
                f,
                "{element} line has `{name}` {}{}",
                if !*after_value {
                    "in the place of its model name: HSPICE rejects a model name that starts with a digit"
                } else if reads_value_first(element) {
                    "right after its value, with no model name before it: L takes \"value, then model\" there, and HSPICE rejects a model name that starts with a digit"
                } else {
                    "right after its value, with no model name before it: R and C take \"model, then value\", so it is not a model name. Right after a value with no model name before it, the place of `tc1`, a number has no letters after its scale (`2u`, not `2umos`). After a model name and a value, the letters after a number are ignored"
                },
                if *or_number && (!*after_value || reads_value_first(element)) {
                    " (a number in this place has no letters after its scale: `2u`, not `2umos`)"
                } else {
                    ""
                }
            ),
            Self::NotModelName {
                element,
                token,
                digit_first,
            } => write!(
                f,
                "{element} line has `{token}` before its value: {}, so `{token}` is in the place of a model name, {}",
                if reads_value_first(element) {
                    "L takes \"model, then value\" or \"value, then model\""
                } else {
                    "R and C take \"model, then value\""
                },
                if *digit_first {
                    "and HSPICE rejects a model name that starts with a digit. If it is the value, write it as one number with no letters after its scale (`10p`, not `10pF`)"
                } else {
                    "but a model name has only letters, digits, `_`, `.` and `:`. If it is the value, write it in quotes (`'...'`)"
                }
            ),
            Self::BadSource { element, what } => write!(f, "{element} line: {what}"),
            Self::NoValue { element, key } => write!(
                f,
                "{element} line has no value: write it after the two nodes, or as `{key}=`"
            ),
            Self::BadValue { element } => write!(
                f,
                "{element} line has text after its two nodes that is not a value, a model name or a `key=value` parameter"
            ),
            Self::ConnectNodes { found } => write!(
                f,
                "`.connect` takes two node names (`.connect node1 node2`), but this line has {found}"
            ),
            Self::ParamNoValue { name } => write!(
                f,
                "`.param {name}` has no value: the parameter is not defined. HSPICE rejects the deck (a syntax error)"
            ),
        }
    }
}

/// The message of the log line ([`Report`]), the second rendering of a
/// diagnostic, next to the first (`Display`, above): for the kinds below,
/// the text of the error worded for the log, with what the parse did with
/// the line; for the others, the `Display` text. Both texts are read by
/// users and pinned by tests (`display_text`, `report_text`).
impl ParseErrorInner {
    /// (`file` is the text that the spans point into.) The log line of a
    /// [`Self::CircularDefinition`] shows its include chain instead, see
    /// [`Report::write_cycle`].
    fn report_message(&self, file: &str) -> Cow<'_, str> {
        use crate::builder::Builder as _;
        match self {
            Self::NoLibSection { path, section } => format!(
                "Can NOT find section `{section}` in file \"{}\"",
                path.display()
            )
            .into(),
            Self::Nom(e) => format!("Can NOT parse this statement ({e:?}); it is skipped").into(),
            Self::StrayCond { keyword } => {
                format!("`.{keyword}` with no open `.if`; the line is skipped").into()
            }
            Self::AfterElse { keyword } => {
                format!("`.{keyword}` after the `.else` of the block; the line is skipped").into()
            }
            Self::MissingEndif => {
                "An `.if` block has no `.endif` before this point; it ends here".into()
            }
            Self::Unknown(span) => {
                format!("Unknown command `{}`, kept as-is", span.build(file)).into()
            }
            Self::OrphanContinuation => {
                "Continuation line (`+`) without a statement; it is skipped".into()
            }
            Self::DuplicateSubckt(name) => {
                format!("Duplicate definition of subckt `{name}`; it replaces the earlier one")
                    .into()
            }
            Self::Encrypted { lines } => format!(
                "Encrypted block (`.prot freelib`) of {lines} line(s) skipped: \
                 only HSPICE can read it"
            )
            .into(),
            Self::TitleIsElement => "HSPICE reads the first line of the netlist as its title, \
                 so this element is not part of the circuit; start the file with a comment \
                 line (`*`) if it should be"
                .into(),
            _ => self.to_string().into(),
        }
    }
}

impl std::error::Error for ParseErrorInner {
    fn source(&self) -> Option<&(dyn std::error::Error + 'static)> {
        match self {
            Self::IO(e) => Some(e),
            _ => None,
        }
    }
}

impl From<io::Error> for ParseErrorInner {
    #[inline]
    fn from(e: io::Error) -> Self {
        Self::IO(e)
    }
}

/// What the line has, as the message of
/// [`ParseErrorInner::ConnectNodes`] says it.
impl fmt::Display for ConnectFound {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        const OTHER: &str = "word that is not a node name (a `key=value`, a quoted text, …)";
        let names = |f: &mut fmt::Formatter<'_>, n: usize| match n {
            0 => f.write_str("no node name"),
            1 => f.write_str("one node name"),
            n => write!(f, "{n} node names"),
        };
        match *self {
            Self::Names(n) => names(f, n),
            Self::NotAName { after: 0 } => write!(f, "a first {OTHER}"),
            Self::NotAName { after } => {
                names(f, after)?;
                write!(f, " and then a {OTHER}")
            }
        }
    }
}

/// The keyword that usually closes a definition that `keyword` (`subckt`
/// or `macro`) opens. The two pairs mix: `.ends` also closes a `.macro`.
fn end_keyword(keyword: &str) -> &'static str {
    if keyword == "macro" { "eom" } else { "ends" }
}

/// `macro` when the definition whose name starts at byte `name_start` of
/// `file` is a `.macro` (the keyword is before the name on its line), else
/// `subckt`.
pub(crate) fn def_keyword(file: &str, name_start: usize) -> &'static str {
    let line = &file[file[..name_start].rfind('\n').map_or(0, |n| n + 1)..name_start];
    let is_macro = line
        .trim()
        .strip_prefix('.')
        .is_some_and(|k| k.eq_ignore_ascii_case("macro"));
    if is_macro { "macro" } else { "subckt" }
}

/// The `element` of an inductor line (`rcl::inductor`)
pub(crate) const AN_INDUCTOR: &str = "an inductor";

/// Whether the R, C or L line of `element` reads its value before its model
/// name: L reads "model, then value" and "value, then model" (golden
/// `ind_value_model`), R and C only "model, then value" (golden
/// `res_value_model`, `cap_value_model`). The texts of
/// [`ParseErrorInner::DigitFirstModel`] and
/// [`ParseErrorInner::NotModelName`] say which. (The `element` of a
/// diagnostic is its text, the article and the noun that it prints, so the
/// element is known by that text.)
fn reads_value_first(element: &str) -> bool {
    element == AN_INDUCTOR
}

/// How a diagnostic counts, and the label of its log line
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Severity {
    /// A file or a part of the netlist could not be read
    Error,
    /// A statement that is not valid: it is skipped
    SyntaxError,
    /// Reported, but not counted as an error: nothing was dropped from the
    /// netlist
    Warning,
    /// A parser task failed
    Internal,
}

impl Severity {
    fn label(self) -> &'static str {
        match self {
            Severity::Error => "Error",
            Severity::SyntaxError => "SyntaxError",
            Severity::Warning => "Warning",
            Severity::Internal => "InternalError",
        }
    }
}

impl ParseErrorInner {
    pub(crate) fn record(self, i: LocatedSpan) -> ParseError {
        ParseError {
            pos: Pos::new(i),
            at: None,
            err: self,
        }
    }
    pub fn with(self, pos: Option<Pos>) -> ParseError {
        ParseError {
            pos,
            at: None,
            err: self,
        }
    }
    /// The one classification of the diagnostics: whether one counts as an
    /// error, and the label of its log line.
    pub(crate) fn severity(&self) -> Severity {
        match self {
            Self::IO(_)
            | Self::NoLibSection { .. }
            | Self::Unsupported(_)
            | Self::IncludeLimit(_)
            | Self::CircularDefinition(..) => Severity::Error,
            Self::Unknown(_)
            | Self::DuplicateSubckt(_)
            | Self::NonHspice(_)
            | Self::Encrypted { .. }
            | Self::Encoding(_)
            | Self::LoneCr { .. }
            | Self::TitleIsElement
            | Self::ParamNoValue { .. } => Severity::Warning,
            Self::Internal(_) => Severity::Internal,
            Self::Nom(_)
            | Self::StrayCond { .. }
            | Self::AfterElse { .. }
            | Self::MissingEndif
            | Self::OrphanContinuation
            | Self::StrayEnds { .. }
            | Self::MissingEnds { .. }
            | Self::TrailingText
            | Self::AlterInSubckt
            | Self::MissingUnprot
            | Self::NestingTooDeep { .. }
            | Self::PlusAfterTitle
            | Self::LineInQuotes
            | Self::NodeCount { .. }
            | Self::NoModel { .. }
            | Self::NoSubcktName
            | Self::TooManyValues { .. }
            | Self::ValueThenModel { .. }
            | Self::BadPositional { .. }
            | Self::DigitFirstModel { .. }
            | Self::NotModelName { .. }
            | Self::BadSource { .. }
            | Self::NoValue { .. }
            | Self::BadValue { .. }
            | Self::ConnectNodes { .. } => Severity::SyntaxError,
        }
    }
    /// Warnings are reported, but do not count as errors:
    /// nothing was dropped from the netlist.
    pub fn is_warning(&self) -> bool {
        self.severity() == Severity::Warning
    }
}

#[derive(Debug)]
pub struct ParseError {
    /// Where the statement of the error starts (an include line: where it
    /// ends)
    pub pos: Option<Pos>,
    /// The text of the statement that the error is about: the word that
    /// is wrong, or, with no length, the place where the reading stopped.
    /// `None` when the error is about the whole statement (something is
    /// missing), or the place was not kept. The messages and the log do
    /// not use it: it is for a reader that marks the text (an editor).
    pub at: Option<Span>,
    pub err: ParseErrorInner,
}

/// Why a statement was not read, and the text in it that the error is
/// about (see [`ParseError::at`]): what the readers of a statement give,
/// before the error is recorded at the start of the statement.
#[derive(Debug)]
pub(crate) struct Failure {
    pub(crate) err: ParseErrorInner,
    pub(crate) at: Option<Span>,
}

impl Failure {
    /// The error `err`, whose reading stopped at `i`
    pub(crate) fn at(err: ParseErrorInner, i: LocatedSpan) -> Self {
        let start = i.location_offset();
        Self {
            err,
            at: Some(Span::new(start, start, i.location_line())),
        }
    }

    /// The error `err` about the word `word`
    pub(crate) fn at_word(err: ParseErrorInner, word: Span) -> Self {
        Self {
            err,
            at: Some(word),
        }
    }

    /// This error as the error of the statement that starts at `start`
    pub(crate) fn record(self, start: LocatedSpan) -> ParseError {
        ParseError {
            pos: Pos::new(start),
            at: self.at,
            err: self.err,
        }
    }
}

impl From<ParseErrorInner> for Failure {
    #[inline]
    fn from(err: ParseErrorInner) -> Self {
        Self { err, at: None }
    }
}

/// A parser that failed: the error is about the text where it failed.
impl From<nom::Err<nom::error::Error<LocatedSpan<'_>>>> for Failure {
    #[inline]
    fn from(e: nom::Err<nom::error::Error<LocatedSpan<'_>>>) -> Self {
        match e {
            nom::Err::Incomplete(_) => ParseErrorInner::Nom(ErrorKind::Complete).into(),
            nom::Err::Failure(e) | nom::Err::Error(e) => {
                Self::at(ParseErrorInner::Nom(e.code), e.input)
            }
        }
    }
}

impl ParseError {
    #[inline]
    pub fn is_warning(&self) -> bool {
        self.err.is_warning()
    }
    /// Log this diagnostic: a warning at level `warn`, any other at level
    /// `error`, with the target `netlist_db::err`.
    pub(crate) fn report(&self, file_id: &FileId, file: &str) {
        // (not inlined in the format string: `tracing`'s macros shadow some names)
        let report = Report {
            err: self,
            file_id,
            file,
        };
        if self.is_warning() {
            crate::warn!("{}", report)
        } else {
            crate::error!("{}", report)
        }
    }
}

/// The log line of a diagnostic: where it is (the file, the line and a
/// marker under its column), then its label and message.
struct Report<'a> {
    err: &'a ParseError,
    file_id: &'a FileId,
    /// The text of the file, which the position points into
    file: &'a str,
}

impl fmt::Display for Report<'_> {
    #[inline]
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        self.write(f, Styles::current())
    }
}

impl Report<'_> {
    fn write(&self, f: &mut impl fmt::Write, styles: Styles) -> fmt::Result {
        self.write_location(f, styles)?;
        if let ParseErrorInner::CircularDefinition(chain, idx) = &self.err.err {
            return Self::write_cycle(f, styles, chain, *idx);
        }
        let label = self.err.err.severity().label();
        let msg = self.err.err.report_message(self.file);
        writeln!(
            f,
            "{}{label}{}: {}{msg}{}",
            styles.typ.prefix(),
            styles.typ.suffix(),
            styles.msg.prefix(),
            styles.msg.suffix()
        )
    }

    /// The file, and with a position, its line number, the text of that
    /// line and a `<-` under the column
    fn write_location(&self, f: &mut impl fmt::Write, styles: Styles) -> fmt::Result {
        write!(
            f,
            "\nFile {}\"{}\"{}",
            styles.msg.prefix(),
            self.file_id.path().display(),
            styles.msg.suffix()
        )?;
        if let Some(pos) = self.err.pos {
            write!(
                f,
                ", line {}{}{}",
                styles.msg.prefix(),
                pos.line_num,
                styles.msg.suffix()
            )?;
            if pos.start <= self.file.len() {
                let span = unsafe {
                    LocatedSpan::new_from_raw_offset(
                        pos.start,
                        pos.line_num,
                        &self.file[pos.start..],
                        (),
                    )
                };
                if let Ok(s) = core::str::from_utf8(span.get_line_beginning()) {
                    write!(f, "\n{s}\n")?;
                    for _ in 0..span.get_column() - 1 {
                        write!(f, " ")?;
                    }
                    write!(f, "{}<-{}", styles.err.prefix(), styles.err.suffix())?;
                }
            }
        }
        writeln!(f)
    }

    /// The include chain of a cycle, one file a line with an arrow between
    /// them: the file at `idx`, which comes again, is starred, and is
    /// repeated at the end.
    fn write_cycle(
        f: &mut impl fmt::Write,
        styles: Styles,
        chain: &IndexMap<FileId, Option<Pos>>,
        idx: usize,
    ) -> fmt::Result {
        let circular_file = chain.get_index(idx).unwrap();
        writeln!(
            f,
            "{}CircularDefinition{}: {}Detect circular definition in {}{}",
            styles.typ.prefix(),
            styles.typ.suffix(),
            styles.msg.prefix(),
            ChainLink::new(circular_file),
            styles.msg.suffix()
        )?;
        for (i, file) in chain.iter().enumerate() {
            if idx == i {
                writeln!(
                    f,
                    "{} * {}{}\n     ↓",
                    styles.err.prefix(),
                    ChainLink::new(file),
                    styles.err.suffix()
                )?;
            } else {
                writeln!(f, "   {}\n     ↓", ChainLink::new(file))?;
            }
        }
        writeln!(
            f,
            "{} * {}{}",
            styles.err.prefix(),
            ChainLink::new(circular_file),
            styles.err.suffix()
        )
    }
}

/// A file of an include chain, with the line of its include (as the
/// `Display` of [`FileId`], with the line before the section)
struct ChainLink<'a>(&'a FileId, &'a Option<Pos>);

impl<'a> ChainLink<'a> {
    fn new((file_id, pos): (&'a FileId, &'a Option<Pos>)) -> Self {
        Self(file_id, pos)
    }
}

impl fmt::Display for ChainLink<'_> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "File \"{}\"", self.0.path().display())?;
        if let Some(pos) = self.1 {
            write!(f, ", line {}", pos.line_num)?;
        }
        match self.0 {
            FileId::Include { .. } => Ok(()),
            FileId::Section { section, .. } => write!(f, ", section {section}"),
        }
    }
}

#[cfg(test)]
mod tests;
