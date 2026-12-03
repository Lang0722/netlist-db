//! The parse of a file: its statements in segments, split at the lines
//! that `Files::build` follows (includes, `.if` lines, `.alter`), with the
//! `.subckt` bodies, and what the parse found about its title and `.end`
//! lines. This is what the parser gives to the netlist build and to the
//! query layer.

use std::sync::{Arc, OnceLock};

use crate::{
    ast::{
        ConnectBuilder, DataBuilder, KeyValueBuilder, ModelBuilder, ParamFuncBuilder,
        UnknownBuilder, ValueBuilder,
    },
    err::ParseError,
    instance::InstanceBuilder,
    span::{ParsedId, Pos, Span},
};

/// ``` spice
/// .subckt pulvt11ll_ckt d g s b w=1e-6 l=1e-6 sa='sar'
/// ...
/// .ends pulvt11ll_ckt
/// ```
#[derive(Debug)]
pub struct SubcktBuilder {
    pub name: Span,
    /// subckt/model name is the last arg
    pub ports: Vec<Span>,
    pub params: Vec<KeyValueBuilder>,
    pub ast: ASTBuilder,
    /// The text of the definition in its file: from the `.` of `.subckt`
    /// (or `.macro`) to the end of the `.ends` (or `.eom`) statement. With
    /// no `.ends`, to the `.end` line or to the end of the input.
    /// `line_num` is the line of the `.subckt`.
    pub text: Span,
}

/// The `.include` and `.lib file tt` will be directly evaluated
#[derive(Debug, Default)]
pub struct LocalAST {
    /// the title: the first line of a top-level file, unless it is blank, a
    /// comment or a dot-command
    pub title: Option<Span>,
    pub subckt: Vec<SubcktBuilder>,
    pub instance: Vec<InstanceBuilder>,
    pub model: Vec<ModelBuilder>,
    pub param: Vec<KeyValueBuilder>,
    /// `.param` function definitions
    pub param_func: Vec<ParamFuncBuilder>,
    /// `.global` node names
    pub global: Vec<Span>,
    /// `.connect` statements, in line order
    pub connect: Vec<ConnectBuilder>,
    /// The first and the last line of each `.prot`/`.protect` …
    /// `.unprot`/`.unprotect` region. The text in it is not parsed.
    pub protected: Vec<(u32, u32)>,
    pub option: Vec<(Span, Option<ValueBuilder>)>,
    pub data: Vec<DataBuilder>,
    pub init_condition: Vec<(Span, ValueBuilder, Option<Span>)>,
    pub nodeset: Vec<(Span, ValueBuilder, Option<Span>)>,
    pub unknown: Vec<UnknownBuilder>,
    pub errors: Vec<ParseError>,
    /// The lines of the `.end` statements of a file that is not a top
    /// file (an `.include` file or a `.lib` section). HSPICE ignores them,
    /// with a warning, and reads the lines after them (golden
    /// `end_in_include`); so does the parse.
    pub ignored_end: Vec<u32>,
}

impl LocalAST {
    pub fn is_empty(&self) -> bool {
        self.title.is_none()
            && self.subckt.is_empty()
            && self.instance.is_empty()
            && self.model.is_empty()
            && self.param.is_empty()
            && self.param_func.is_empty()
            && self.global.is_empty()
            && self.connect.is_empty()
            && self.protected.is_empty()
            && self.option.is_empty()
            && self.data.is_empty()
            && self.init_condition.is_empty()
            && self.nodeset.is_empty()
            && self.unknown.is_empty()
            && self.errors.is_empty()
            && self.ignored_end.is_empty()
    }
}

/// A line of an `.if` block
#[derive(Debug, Clone, Copy)]
pub enum CondLine {
    /// `.if (cond)`: the text in the parentheses
    If(Span),
    /// `.elseif (cond)`
    ElseIf(Span),
    Else,
    EndIf,
}

#[derive(Debug)]
pub enum Segment {
    Local(Box<LocalAST>),
    /// An `.if`, `.elseif`, `.else` or `.endif` line, at `pos`. A block can open
    /// in one file and close in another, so it is matched when the netlist is
    /// built.
    Cond {
        line: CondLine,
        pos: Option<Pos>,
    },
    /// An `.include` or `.lib <file> <section>` line: the parse of that
    /// file or section, and the position of the line (at its end).
    Include {
        res: Arc<OnceLock<Result<ParsedId, ParseError>>>,
        pos: Option<Pos>,
    },
    /// An `.alter` line. The segments after it, up to the next `Alter`,
    /// belong to that `.alter` run. `index` counts the `.alter` lines of
    /// the file from 1 (`.alter` #1 describes the second run). `stmt` keeps
    /// the text from this line to the end of the file: `Files::build` adds it
    /// to the netlist in place of the statements of the run.
    Alter {
        index: usize,
        pos: Option<Pos>,
        stmt: UnknownBuilder,
    },
}

/// What the parse did with line 1 of a top file (see
/// `ParseOptions::title_line`).
#[derive(Debug, Clone)]
pub struct TitleLineInfo {
    /// Line 1, without its line end.
    pub line: Span,
    /// `true` when line 1 is the title line and was not parsed.
    pub skipped: bool,
    /// One sentence: what was done with line 1, and why.
    pub message: String,
}

/// The `.end` line of a top file. HSPICE does not read the lines after it
/// (golden `after_end`), so the parse stops there.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct AfterEnd {
    /// The line of `.end`.
    pub line: u32,
    /// The offset of `.end` in the text of the file.
    pub start: usize,
    /// The lines after `.end` that are not empty, not comments and not in
    /// a `.lib <section>` block (which a `.lib` call reads).
    pub lines: u32,
}

#[derive(Debug, Default)]
pub struct ASTBuilder {
    pub segments: Vec<Segment>,
    /// Set for a top file whose line 1 has text, when the parse looked for
    /// a title line (`TitleLine::Auto` or `TitleLine::Yes`).
    pub title: Option<TitleLineInfo>,
    /// Set for a top file with an `.end` line.
    pub after_end: Option<AfterEnd>,
    /// The first line with bytes that are not UTF-8, when the file (or
    /// the `.lib` section) has such bytes. Each one is read as a private
    /// character, and the statements are kept.
    pub non_utf8: Option<u32>,
}

impl ASTBuilder {
    pub fn new() -> Self {
        Self::default()
    }
}
