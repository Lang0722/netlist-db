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
    /// defined; the other items of the statement are read.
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
                "`.param {name}` has no value: the parameter is not defined"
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
            err: self,
        }
    }
    pub fn with(self, pos: Option<Pos>) -> ParseError {
        ParseError { pos, err: self }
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
    pub pos: Option<Pos>,
    pub err: ParseErrorInner,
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
mod tests {
    use super::*;

    fn plain_report(err: &ParseError, file_id: &FileId, file: &str) -> String {
        let mut out = String::new();
        Report { err, file_id, file }
            .write(&mut out, Styles::plain())
            .unwrap();
        out
    }

    const EXPECTED_REPORTS: &str = r#"
File "tests/top.sp"
Error: No such file
----

File "tests/top.sp", line 2
.lib 'lib.sp' tt
              <-
Error: Can NOT find section `tt` in file "tests/lib.sp"
----

File "tests/top.sp", line 1
.params flag=1
<-
Warning: Unknown command `params`, kept as-is
----

File "tests/top.sp", line 2
+ junk
  <-
SyntaxError: Can NOT parse this statement (Char); it is skipped
----

File "tests/top.sp", line 1
R1 a b 1k
       <-
SyntaxError: text after the end of the statement
----

File "tests/top.sp", line 1
R1 a b 1k
<-
SyntaxError: `.endif` with no open `.if`; the line is skipped
----

File "tests/top.sp"
InternalError: a task failed
----

File "tests/top.sp"
Warning: Encrypted block (`.prot freelib`) of 3 line(s) skipped: only HSPICE can read it
----

File "tests/top.sp"
Warning: Lone CR line ends were read as line ends (the first one ends line 1). HSPICE on Windows reads a lone CR as a space: to it these lines are one line, and a file with only CR line ends is one title line
----

File "tests/top.sp"
Warning: HSPICE reads the first line of the netlist as its title, so this element is not part of the circuit; start the file with a comment line (`*`) if it should be
----

File "tests/top.sp"
Warning: Duplicate definition of subckt `inv`; it replaces the earlier one
----

File "tests/top.sp"
Error: too deep
----

File "tests/top.sp", line 2
.if (1)
       <-
SyntaxError: An `.if` block has no `.endif` before this point; it ends here
----

File "tests/top.sp", line 2

<-
SyntaxError: An `.if` block has no `.endif` before this point; it ends here
----

File "tests/top.sp", line 7
SyntaxError: `.prot` has no `.unprot`
----

File "tests/inc/inc2.sp", line 2
.lib 'lib.sp' pre_layout
              <-
CircularDefinition: Detect circular definition in File "tests/inc/inc2.sp", line 2
   File "tests/top.sp", line 6
     ↓
 * File "tests/inc/inc2.sp", line 2
     ↓
   File "tests/lib.sp", section pre_layout
     ↓
 * File "tests/inc/inc2.sp", line 2
----

File "tests/top.sp", line 1
.param c=1 d e=2
           <-
Warning: `.param d` has no value: the parameter is not defined
----
"#;

    const EXPECTED_DISPLAY: &str = r#"
No such file
Can NOT find section [tt] in file tests/lib.sp
Syntax error
`.endif` with no open `.if`
`.elseif` after the `.else` of the block
`.endif` is missing
Span { start: 1, len: 6, line_num: 1 }
Circular definition
Continuation line without a statement
Duplicate definition of subckt `inv`
not yet
spectre
a task failed
Encrypted block of 3 line(s) skipped
not UTF-8
Lone CR line ends were read as line ends (the first one ends line 4). HSPICE on Windows reads a lone CR as a space: to it these lines are one line, and a file with only CR line ends is one title line
The title line is also an element
`.eom` without an open `.subckt` or `.macro`
`.subckt inv` has no `.ends`
`.macro inv` has no `.eom`
text after the end of the statement
`.alter` inside a `.subckt`
too deep
`.prot` has no `.unprot`
`.subckt inv` is nested deeper than 256 levels: its definition is skipped
a `+` line right after the title line: HSPICE rejects the deck
a line inside quotes is not a `+` line (a comment line or a blank line): HSPICE rejects the deck
a MOSFET needs 3 to 7 nodes before its model name, but this line has 2
a diode line has no model name
an `X` line has no subcircuit name
a resistor line has 3 numbers after its value, but at most 1 is read (tc1)
a MOSFET line has 9 numbers after its model name, but at most 2 are read (l w)
a resistor line has a value and then a model name (`rmod`): HSPICE rejects the line. Write the model name first
a capacitor line has `x` after its value, where only numbers or quoted expressions (tc1 tc2) and `key=value` parameters may follow
a MOSFET line has `5vnmos` in the place of its model name: HSPICE rejects a model name that starts with a digit (a number in this place has no letters after its scale: `2u`, not `2umos`)
a `.model` line has `5vnmos` in the place of its model name: HSPICE rejects a model name that starts with a digit
an inductor line has `2umos` right after its value, with no model name before it: L takes "value, then model" there, and HSPICE rejects a model name that starts with a digit (a number in this place has no letters after its scale: `2u`, not `2umos`)
a resistor line has `2umos` right after its value, with no model name before it: R and C take "model, then value", so it is not a model name. Right after a value with no model name before it, the place of `tc1`, a number has no letters after its scale (`2u`, not `2umos`). After a model name and a value, the letters after a number are ignored
an inductor line has `10pF` before its value: L takes "model, then value" or "value, then model", so `10pF` is in the place of a model name, and HSPICE rejects a model name that starts with a digit. If it is the value, write it as one number with no letters after its scale (`10p`, not `10pF`)
a resistor line has `rmod-1` before its value: R and C take "model, then value", so `rmod-1` is in the place of a model name, but a model name has only letters, digits, `_`, `.` and `:`. If it is the value, write it in quotes (`'...'`)
a voltage source line: the function comes first
an inductor line has no value: write it after the two nodes, or as `l=`
a capacitor line has text after its two nodes that is not a value, a model name or a `key=value` parameter
`.connect` takes two node names (`.connect node1 node2`), but this line has no node name
`.connect` takes two node names (`.connect node1 node2`), but this line has one node name
`.connect` takes two node names (`.connect node1 node2`), but this line has 3 node names
`.connect` takes two node names (`.connect node1 node2`), but this line has a first word that is not a node name (a `key=value`, a quoted text, …)
`.connect` takes two node names (`.connect node1 node2`), but this line has one node name and then a word that is not a node name (a `key=value`, a quoted text, …)
`.param a` has no value: the parameter is not defined
"#;

    #[test]
    fn macro_keyword_in_messages() {
        // The keyword before a definition name, found from the file text
        // (for an error that `Files::build` reports).
        let file = ".subckt a x\n  .MACRO\tb x\n";
        let at = |name: &str| file.find(&format!("{name} x")).unwrap();
        assert_eq!(def_keyword(file, at("a")), "subckt");
        assert_eq!(def_keyword(file, at("b")), "macro");
        let msg = ParseErrorInner::NestingTooDeep {
            keyword: "macro",
            subckt: "b".to_owned(),
            limit: 256,
        }
        .to_string();
        assert_eq!(
            msg,
            "`.macro b` is nested deeper than 256 levels: its definition is skipped"
        );
    }

    /// The `Display` text of each kind of diagnostic (and of each wording
    /// of the kinds whose text depends on their fields)
    #[test]
    fn display_text() {
        use ParseErrorInner as E;
        let lcr = &["l", "w"][..];
        let errors = [
            E::IO(io::Error::new(io::ErrorKind::NotFound, "No such file")),
            E::NoLibSection {
                path: "tests/lib.sp".into(),
                section: "tt".to_owned(),
            },
            E::Nom(ErrorKind::Char),
            E::StrayCond { keyword: "endif" },
            E::AfterElse { keyword: "elseif" },
            E::MissingEndif,
            E::Unknown(Span::new(1, 7, 1)),
            E::CircularDefinition(IndexMap::new(), 0),
            E::OrphanContinuation,
            E::DuplicateSubckt("inv".to_owned()),
            E::Unsupported("not yet".to_owned()),
            E::NonHspice("spectre".to_owned()),
            E::Internal("a task failed".to_owned()),
            E::Encrypted { lines: 3 },
            E::Encoding("not UTF-8".to_owned()),
            E::LoneCr { line: 4 },
            E::TitleIsElement,
            E::StrayEnds { keyword: "eom" },
            E::MissingEnds {
                keyword: "subckt",
                subckt: "inv".to_owned(),
            },
            E::MissingEnds {
                keyword: "macro",
                subckt: "inv".to_owned(),
            },
            E::TrailingText,
            E::AlterInSubckt,
            E::IncludeLimit("too deep".to_owned()),
            E::MissingUnprot,
            E::NestingTooDeep {
                keyword: "subckt",
                subckt: "inv".to_owned(),
                limit: 256,
            },
            E::PlusAfterTitle,
            E::LineInQuotes,
            E::NodeCount {
                element: "a MOSFET",
                want: "3 to 7",
                found: 2,
            },
            E::NoModel { element: "a diode" },
            E::NoSubcktName,
            E::TooManyValues {
                element: "a resistor",
                found: 3,
                names: &["tc1"],
                after: "its value",
            },
            E::TooManyValues {
                element: "a MOSFET",
                found: 9,
                names: lcr,
                after: "its model name",
            },
            E::ValueThenModel {
                element: "a resistor",
                model: "rmod".to_owned(),
                what: "rejects the line",
            },
            E::BadPositional {
                element: "a capacitor",
                token: "x".to_owned(),
                names: &["tc1", "tc2"],
            },
            E::DigitFirstModel {
                element: "a MOSFET",
                name: "5vnmos".to_owned(),
                or_number: true,
                after_value: false,
            },
            E::DigitFirstModel {
                element: "a `.model`",
                name: "5vnmos".to_owned(),
                or_number: false,
                after_value: false,
            },
            E::DigitFirstModel {
                element: "an inductor",
                name: "2umos".to_owned(),
                or_number: true,
                after_value: true,
            },
            E::DigitFirstModel {
                element: "a resistor",
                name: "2umos".to_owned(),
                or_number: true,
                after_value: true,
            },
            E::NotModelName {
                element: "an inductor",
                token: "10pF".to_owned(),
                digit_first: true,
            },
            E::NotModelName {
                element: "a resistor",
                token: "rmod-1".to_owned(),
                digit_first: false,
            },
            E::BadSource {
                element: "a voltage source",
                what: "the function comes first",
            },
            E::NoValue {
                element: "an inductor",
                key: "l",
            },
            E::BadValue {
                element: "a capacitor",
            },
            E::ConnectNodes {
                found: ConnectFound::Names(0),
            },
            E::ConnectNodes {
                found: ConnectFound::Names(1),
            },
            E::ConnectNodes {
                found: ConnectFound::Names(3),
            },
            E::ConnectNodes {
                found: ConnectFound::NotAName { after: 0 },
            },
            E::ConnectNodes {
                found: ConnectFound::NotAName { after: 1 },
            },
            E::ParamNoValue {
                name: "a".to_owned(),
            },
        ];
        let text: String = errors.iter().map(|e| format!("{e}\n")).collect();
        // (the text starts after the first line end of the raw string)
        assert_eq!(text, EXPECTED_DISPLAY[1..]);
    }

    /// A log line with colors: the codes around the file, the line number,
    /// the marker, the label and the message, and around the files of a
    /// cycle
    #[test]
    fn report_colors() {
        let top = FileId::Include {
            path: "tests/top.sp".into(),
        };
        let file = "R1 a b 1k\n";
        let err = ParseErrorInner::TrailingText.with(Some(Pos {
            start: 7,
            line_num: 1,
        }));
        let mut out = String::new();
        Report {
            err: &err,
            file_id: &top,
            file,
        }
        .write(&mut out, Styles::colored())
        .unwrap();
        let chain: IndexMap<FileId, Option<Pos>> = [(top.clone(), None)].into_iter().collect();
        let err = ParseErrorInner::CircularDefinition(chain, 0).with(None);
        Report {
            err: &err,
            file_id: &top,
            file,
        }
        .write(&mut out, Styles::colored())
        .unwrap();
        assert_eq!(
            out,
            "\nFile \u{1b}[95m\"tests/top.sp\"\u{1b}[0m, line \u{1b}[95m1\u{1b}[0m\nR1 a b 1k\n       \u{1b}[1;91m<-\u{1b}[0m\n\u{1b}[1;95mSyntaxError\u{1b}[0m: \u{1b}[95mtext after the end of the statement\u{1b}[0m\n\nFile \u{1b}[95m\"tests/top.sp\"\u{1b}[0m\n\u{1b}[1;95mCircularDefinition\u{1b}[0m: \u{1b}[95mDetect circular definition in File \"tests/top.sp\"\u{1b}[0m\n\u{1b}[1;91m * File \"tests/top.sp\"\u{1b}[0m\n     ↓\n\u{1b}[1;91m * File \"tests/top.sp\"\u{1b}[0m\n"
        );
    }

    /// The text of the log line of each kind of diagnostic, without colors
    /// (the README shows these lines).
    #[test]
    fn report_text() {
        let top = FileId::Include {
            path: "tests/top.sp".into(),
        };
        let at = |file: &str, needle: &str, line_num: u32| Pos {
            start: file.find(needle).unwrap(),
            line_num,
        };
        let mut out = String::new();
        let mut push = |e: ParseError, file_id: &FileId, file: &str| {
            out.push_str(&plain_report(&e, file_id, file));
            out.push_str("----\n");
        };
        // an error with no position
        push(
            ParseError::from(io::Error::new(io::ErrorKind::NotFound, "No such file")),
            &top,
            "",
        );
        // an error on line 2, with the marker under its column
        let file = "* title\n.lib 'lib.sp' tt\n.end\n";
        push(
            ParseErrorInner::NoLibSection {
                path: "tests/lib.sp".into(),
                section: "tt".to_owned(),
            }
            .with(Some(at(file, "tt\n", 2))),
            &top,
            file,
        );
        // a warning that quotes the text of the file
        let file = ".params flag=1\n";
        let span = Span::new(1, 7, 1);
        push(
            ParseErrorInner::Unknown(span).with(Some(at(file, ".params", 1))),
            &top,
            file,
        );
        // syntax errors
        let file = "R1 a b 1k\n+ junk\n";
        push(
            ParseErrorInner::Nom(ErrorKind::Char).with(Some(at(file, "junk", 2))),
            &top,
            file,
        );
        push(
            ParseErrorInner::TrailingText.with(Some(at(file, "1k", 1))),
            &top,
            file,
        );
        push(
            ParseErrorInner::StrayCond { keyword: "endif" }.with(Some(at(file, "R1", 1))),
            &top,
            file,
        );
        // the other labels
        push(
            ParseErrorInner::Internal("a task failed".to_owned()).with(None),
            &top,
            file,
        );
        push(
            ParseErrorInner::Encrypted { lines: 3 }.with(None),
            &top,
            file,
        );
        push(ParseErrorInner::LoneCr { line: 1 }.with(None), &top, file);
        push(ParseErrorInner::TitleIsElement.with(None), &top, file);
        push(
            ParseErrorInner::DuplicateSubckt("inv".to_owned()).with(None),
            &top,
            file,
        );
        push(
            ParseErrorInner::IncludeLimit("too deep".to_owned()).with(None),
            &top,
            file,
        );
        // errors at the end of the input, with and without a last line end
        for file in ["R1 a b\n.if (1)", "R1 a b\n.if (1)\n"] {
            push(
                ParseErrorInner::MissingEndif.with(Some(Pos {
                    start: file.len(),
                    line_num: 2,
                })),
                &top,
                file,
            );
        }
        // a position past the end of the text: no line is quoted
        push(
            ParseErrorInner::MissingUnprot.with(Some(Pos {
                start: 99,
                line_num: 7,
            })),
            &top,
            "x\n",
        );
        // the include chain of a cycle: the file that comes again is starred
        let file = "* inc2\n.lib 'lib.sp' pre_layout\n";
        let chain: IndexMap<FileId, Option<Pos>> = [
            (
                top.clone(),
                Some(Pos {
                    start: 0,
                    line_num: 6,
                }),
            ),
            (
                FileId::Include {
                    path: "tests/inc/inc2.sp".into(),
                },
                Some(Pos {
                    start: 0,
                    line_num: 2,
                }),
            ),
            (
                FileId::Section {
                    path: "tests/lib.sp".into(),
                    section: "pre_layout".to_owned(),
                },
                None,
            ),
        ]
        .into_iter()
        .collect();
        let inc2 = chain.get_index(1).unwrap().0.clone();
        push(
            ParseErrorInner::CircularDefinition(chain, 1).with(Some(at(file, "pre_layout", 2))),
            &inc2,
            file,
        );
        // a warning at a word inside its statement
        let file = ".param c=1 d e=2\n";
        push(
            ParseErrorInner::ParamNoValue {
                name: "d".to_owned(),
            }
            .with(Some(at(file, "d ", 1))),
            &top,
            file,
        );
        assert_eq!(out, EXPECTED_REPORTS);
    }
}
