//! The DSPF scanner: the kind of each line, the facts of a file that its
//! blocks are classified with ([`read_facts`], a first pass that reads the
//! `*|NET` lines, the header characters and the first `.SUBCKT`), and the
//! blocks one at a time ([`Scanner`]): each `*|NET` block is held in a
//! buffer until it ends, classified ([`super::classify`]), handed to a
//! [`Sink`], and dropped. A block over [`BlockLimit`] is not held: its R
//! and C lines are counted without the connectivity check.

use super::{
    classify::{BlockNodes, Pin, RcNodes, classify},
    lines::{DecodeNotes, Line, LineStart, Lines},
};
use crate::{names::FxSet, netkey::GROUND as GROUND_NAMES};
use netlist_db::parser::decode_text;
use std::{hash::BuildHasher, io, io::Read, path::Path};

/// A file is a DSPF when one of its first lines starts with `*|DSPF`.
pub(crate) const DETECT_LINES: usize = 50;

/// The hierarchy divider when the file sets none (`*|DIVIDER`).
pub(crate) const DEFAULT_DIVIDER: char = '/';

/// The delimiter between an instance and a pin name when the file sets
/// none (`*|DELIMITER`).
pub(crate) const DEFAULT_DELIMITER: char = ':';

/// The most bytes of one block that are held to classify it.
pub(crate) const BLOCK_LIMIT: usize = 256 << 20;

/// The characters of a file.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) struct Chars {
    /// `*|DIVIDER`: between the levels of a hierarchical name.
    pub(crate) divider: char,
    /// `*|DELIMITER`: between an instance name and a pin name.
    pub(crate) delimiter: char,
}

/// What every block of a file is classified with: read by [`read_facts`]
/// before the blocks.
#[derive(Debug)]
pub(crate) struct FileFacts {
    /// The last `*|DIVIDER` and `*|DELIMITER` of the file.
    pub(crate) chars: Chars,
    /// The name on the first `.SUBCKT` line.
    pub(crate) subckt: Option<String>,
    /// The names of nets, in lowercase: the blocks, the ports of the first
    /// `.SUBCKT`, ground.
    pub(crate) nets: FxSet<Box<str>>,
}

/// What [`read_facts`] gives.
pub(crate) struct Heads {
    pub(crate) facts: FileFacts,
    /// The name of each block, as written, in order.
    pub(crate) names: Vec<String>,
    /// The hashes of the words of the lines outside the blocks (the devices
    /// of the instance section, the `.` lines), when asked for: a node of a
    /// block whose name is one of them can be a node of the netlist.
    pub(crate) words: Option<Words>,
    /// What the decoding found to report.
    pub(crate) notes: DecodeNotes,
}

/// A set of hashes of lowercase words. A hash can stand for two words, so
/// a hit says that a word can be one of the set.
#[derive(Debug, Default)]
pub(crate) struct Words(FxSet<u64>);

impl Words {
    fn hash(word: &str) -> u64 {
        let mut h = rustc_hash::FxBuildHasher.build_hasher();
        for b in word.bytes() {
            std::hash::Hasher::write_u8(&mut h, b.to_ascii_lowercase());
        }
        std::hash::Hasher::finish(&h)
    }

    /// Adds the words of `line` (split at white space, parentheses, `=`
    /// and quotes).
    pub(crate) fn add_line(&mut self, line: &str) {
        for w in line.split(|c: char| c.is_whitespace() || "()='\",".contains(c)) {
            if !w.is_empty() {
                self.0.insert(Self::hash(w));
            }
        }
    }

    /// `word` (lowercase) can be one of the set.
    pub(crate) fn may_hold(&self, word: &str) -> bool {
        self.0.contains(&Self::hash(word))
    }
}

/// The kind of a line, as the scanner reads it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Kind<'l> {
    Blank,
    /// A `*|` record: the text after `*|`.
    Record(&'l str),
    /// Another `*` line: it ends a block when it holds `Instance Section`.
    Comment {
        section: bool,
    },
    /// A `+` line.
    Plus,
    /// A `$` line.
    Dollar,
    /// A `.` line: its first word, and the line.
    Dot(&'l str, &'l str),
    /// An element line: its letter in lowercase, and the line.
    Element(char, &'l str),
}

impl<'l> Kind<'l> {
    /// The kind of `body`.
    pub(crate) fn of(body: &'l str) -> Self {
        let l = body.trim_start();
        let Some(first) = l.chars().next() else {
            return Kind::Blank;
        };
        if let Some(rec) = l.strip_prefix("*|") {
            Kind::Record(rec)
        } else if first == '*' {
            // StarRC and Calibre write `* Instance Section` before the
            // device lines, which can start with R or C
            Kind::Comment {
                section: has(l, "instance section"),
            }
        } else if first == '+' {
            Kind::Plus
        } else if first == '$' {
            Kind::Dollar
        } else if first == '.' {
            Kind::Dot(l.split_whitespace().next().unwrap_or(""), l)
        } else {
            Kind::Element(first.to_ascii_lowercase(), l)
        }
    }

    /// A statement for the parser (not a comment, a blank line or a `+`
    /// line).
    fn is_statement(self) -> bool {
        matches!(self, Kind::Dot(..) | Kind::Element(..))
    }
}

/// `text` has `word` in it, in any letter case.
fn has(text: &str, word: &str) -> bool {
    text.as_bytes()
        .windows(word.len())
        .any(|w| w.eq_ignore_ascii_case(word.as_bytes()))
}

/// A `*|` record: its keyword and the text after it.
fn record_parts(rec: &str) -> (&str, &str) {
    let end = rec
        .find(|c: char| c.is_whitespace() || c == '(')
        .unwrap_or(rec.len());
    rec.split_at(end)
}

/// The first name of a `*|P`, `*|I` or `*|S` record (`rest` is after the
/// keyword).
pub(crate) fn record_node(rest: &str) -> Option<&str> {
    rest.trim_start()
        .trim_start_matches('(')
        .split(|c: char| c.is_whitespace() || c == ')')
        .find(|s| !s.is_empty())
}

/// A `*|NET` line: the name and the total capacitance (`rest` is after
/// the keyword).
fn net_record(rest: &str) -> Option<(&str, Option<f64>)> {
    let mut t = rest.split_whitespace();
    let name = t.next()?;
    Some((name, t.next().and_then(number)))
}

/// The ports of a `.SUBCKT` line (in lowercase) after its name.
fn subckt_line(l: &str) -> (Option<&str>, impl Iterator<Item = String> + '_) {
    let mut tokens = l.split_whitespace().skip(1);
    let name = tokens.next();
    (
        name,
        tokens
            .take_while(|t| !t.contains('='))
            .map(str::to_ascii_lowercase),
    )
}

/// A `.` word that ends a definition.
fn is_ends(word: &str) -> bool {
    word.eq_ignore_ascii_case(".ends") || word.eq_ignore_ascii_case(".eom")
}

/// A `.` word that starts a definition.
fn is_subckt(word: &str) -> bool {
    word.eq_ignore_ascii_case(".subckt") || word.eq_ignore_ascii_case(".macro")
}

fn starts_dspf(l: &str) -> bool {
    l.trim_start()
        .get(..6)
        .is_some_and(|h| h.eq_ignore_ascii_case("*|dspf"))
}

/// The file at `path` has a `*|DSPF` line in its first [`DETECT_LINES`]
/// lines (as the parser reads them).
pub(crate) fn is_dspf_file(path: &Path) -> io::Result<bool> {
    // the head of the file: its first lines, or 1 MiB (a netlist with
    // longer lines is no DSPF), read in steps so that a netlist costs a
    // small read
    let mut file = std::fs::File::open(path)?;
    let mut head = Vec::new();
    let mut step = 64 << 10;
    loop {
        let got = std::io::Read::by_ref(&mut file)
            .take(step as u64)
            .read_to_end(&mut head)?;
        let lines = head.iter().filter(|&&b| b == b'\n').count();
        if got == 0 || lines > DETECT_LINES || head.len() >= 1 << 20 {
            break;
        }
        step *= 2;
    }
    // whole lines only, so that the decoding reads them as the parser does
    if let Some(lf) = head.iter().rposition(|&b| b == b'\n') {
        head.truncate(lf + 1);
    }
    let text = decode_text(head).text;
    Ok(text.lines().take(DETECT_LINES).any(starts_dspf))
}

/// The text before an inline `$` comment (a `$` at the start or after a
/// space).
fn before_comment(l: &str) -> &str {
    let b = l.as_bytes();
    match (0..b.len()).find(|&i| b[i] == b'$' && (i == 0 || b[i - 1].is_ascii_whitespace())) {
        Some(i) => &l[..i],
        None => l,
    }
}

/// The value of an R or C line whose words are `tokens` (`R1 a b 10`,
/// `R1 a b r=10`, `C1 a b '1f'`).
fn element_value<'t>(tokens: impl Iterator<Item = &'t str>, letter: char) -> Option<f64> {
    let mut bare = None;
    for t in tokens {
        match t.split_once('=') {
            Some((k, v))
                if k.len() == 1 && k.starts_with(|c: char| c.eq_ignore_ascii_case(&letter)) =>
            {
                return number(v);
            }
            Some(_) => {}
            None if bare.is_none() => bare = Some(t),
            None => {}
        }
    }
    bare.and_then(number)
}

pub(crate) fn number(s: &str) -> Option<f64> {
    let s = s.trim_matches(|c| c == '\'' || c == '"');
    netlist_expr::scan_number(s).map(|(v, _)| v)
}

/// The words of an R or C line before its `$` comment.
pub(crate) fn rc_words(l: &str) -> Vec<&str> {
    before_comment(l).split_whitespace().collect()
}

/// The name and the two nodes of an R or C line (before its `$` comment),
/// and the words after them.
struct RcWords<'l> {
    name: &'l str,
    nodes: [&'l str; 2],
    rest: std::str::SplitWhitespace<'l>,
}

impl<'l> RcWords<'l> {
    /// The words of `l`, when it has a name and two nodes.
    fn of(l: &'l str) -> Option<Self> {
        let mut words = before_comment(l).split_whitespace();
        let (name, a, z) = (words.next()?, words.next()?, words.next()?);
        Some(RcWords {
            name,
            nodes: [a, z],
            rest: words,
        })
    }

    /// The value of the line, as an element of type `letter`.
    fn value(self, letter: char) -> Option<f64> {
        element_value(self.rest, letter)
    }
}

/// Reads the facts of the file at `path` (see [`FileFacts`]); with
/// `words`, also the words of its lines outside the blocks.
pub(crate) fn read_facts(path: &Path, words: bool) -> io::Result<Heads> {
    let mut lines = Lines::open(path, LineStart::FILE)?;
    let mut chars = Chars {
        divider: DEFAULT_DIVIDER,
        delimiter: DEFAULT_DELIMITER,
    };
    let mut subckt = None;
    let mut ports = Vec::new();
    let mut names = Vec::new();
    let mut found = words.then(Words::default);
    let mut in_block = false;
    // the words of a `+` line go with the statement before it
    let mut keep_plus = true;
    while let Some(line) = lines.next_line()? {
        let kind = Kind::of(line.body);
        match kind {
            Kind::Record(rec) => {
                let (kw, rest) = record_parts(rec);
                if kw.eq_ignore_ascii_case("net") {
                    if let Some((name, _)) = net_record(rest) {
                        names.push(name.to_owned());
                        in_block = true;
                    }
                } else if kw.eq_ignore_ascii_case("delimiter") {
                    chars.delimiter = rest.trim().chars().next().unwrap_or(DEFAULT_DELIMITER);
                } else if kw.eq_ignore_ascii_case("divider") {
                    chars.divider = rest.trim().chars().next().unwrap_or(DEFAULT_DIVIDER);
                }
            }
            Kind::Comment { section: true } => in_block = false,
            Kind::Dot(word, l) => {
                if word.eq_ignore_ascii_case(".subckt") && subckt.is_none() {
                    let (name, p) = subckt_line(l);
                    subckt = name.map(str::to_owned);
                    ports = p.collect();
                } else if is_ends(word) {
                    in_block = false;
                }
                keep_plus = true;
                if let Some(w) = &mut found {
                    w.add_line(l);
                }
            }
            Kind::Element(letter, l) => {
                let parasitic =
                    in_block && (letter == 'r' || letter == 'c') && RcWords::of(l).is_some();
                if !(in_block && (letter == 'r' || letter == 'c')) {
                    in_block = false;
                }
                keep_plus = !parasitic;
                if !parasitic && let Some(w) = &mut found {
                    w.add_line(l);
                }
            }
            Kind::Plus => {
                if keep_plus && let Some(w) = &mut found {
                    w.add_line(line.body);
                }
            }
            Kind::Blank | Kind::Comment { .. } | Kind::Dollar => {}
        }
    }
    let mut nets: FxSet<Box<str>> = names
        .iter()
        .map(|n| n.to_ascii_lowercase().into_boxed_str())
        .collect();
    nets.extend(ports.into_iter().map(String::into_boxed_str));
    nets.extend(GROUND_NAMES.iter().map(|&g| Box::from(g)));
    Ok(Heads {
        facts: FileFacts {
            chars,
            subckt,
            nets,
        },
        names,
        words: found,
        notes: lines.notes(),
    })
}

/// A record of a block: `*|P`, `*|I` or `*|S`.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum RecordKind {
    P,
    I,
    S,
}

/// A range of [`BlockBuf::names`].
#[derive(Debug, Clone, Copy, Default)]
pub(crate) struct NameAt {
    start: u32,
    end: u32,
}

/// A `*|P`, `*|I` or `*|S` record of a block: its first name (lowercase).
#[derive(Debug, Clone, Copy)]
pub(crate) struct Record {
    pub(crate) kind: RecordKind,
    name: NameAt,
}

/// A `*|I` record: the instance path and the pin, as written.
#[derive(Debug, Clone, Copy)]
pub(crate) struct InstPinAt {
    instance: NameAt,
    pin: NameAt,
}

/// An R or C line of a block with two nodes.
#[derive(Debug, Clone, Copy)]
pub(crate) struct RcLine {
    pub(crate) line: u32,
    /// `r` or `c`.
    pub(crate) letter: char,
    /// The element name and the two nodes (lowercase).
    name: NameAt,
    nodes: [NameAt; 2],
    pub(crate) value: Option<f64>,
    /// The `.SUBCKT` line that holds it (0: none).
    pub(crate) def_line: u32,
}

/// What a line of a block is, for the text that the parser reads.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Held {
    /// A comment, a record, a blank or `$` line.
    Trivia,
    /// A `+` line.
    Plus,
    /// A `.` line, or an R or C line with fewer than two nodes: always
    /// read by the parser.
    Statement,
    /// R or C line `k` of the block.
    Rc(u32),
}

/// One line of a block held for the text that the parser reads.
#[derive(Debug, Clone, Copy)]
struct HeldLine {
    line: u32,
    held: Held,
    /// The line with its line end in [`BlockBuf::text`].
    text: NameAt,
}

/// One `*|NET` block while it is read.
#[derive(Debug, Default)]
pub(crate) struct BlockBuf {
    /// Its index in the file.
    pub(crate) index: u32,
    /// The net, as written.
    pub(crate) name: String,
    pub(crate) total_cap: Option<f64>,
    /// Where its `*|NET` line starts.
    pub(crate) start: Option<LineStart>,
    /// The `*|P` and `*|I` records.
    pub(crate) pins: u32,
    pub(crate) records: Vec<Record>,
    pub(crate) inst_pins: Vec<InstPinAt>,
    pub(crate) rc: Vec<RcLine>,
    /// The block was over the limit: its R and C lines were counted with
    /// no connectivity check (see [`BlockLimit`]), in `tally`.
    pub(crate) unchecked: bool,
    pub(crate) tally: Tally,
    /// The names of the records and lines (lowercase), and the names of
    /// the `*|I` records as written.
    names: String,
    lines: Vec<HeldLine>,
    text: String,
}

impl BlockBuf {
    fn name(&self, at: NameAt) -> &str {
        &self.names[at.start as usize..at.end as usize]
    }

    fn push_name(&mut self, s: &str, lower: bool) -> NameAt {
        let start = self.names.len();
        self.names.push_str(s);
        if lower {
            self.names[start..].make_ascii_lowercase();
        }
        let start = start as u32;
        NameAt {
            start,
            end: self.names.len() as u32,
        }
    }

    /// The record name of `r` (lowercase).
    pub(crate) fn record_name(&self, r: &Record) -> &str {
        self.name(r.name)
    }

    /// The instance path and the pin of `p`, as written.
    pub(crate) fn inst_pin(&self, p: &InstPinAt) -> (&str, &str) {
        (self.name(p.instance), self.name(p.pin))
    }

    /// The element name of `l` (lowercase).
    pub(crate) fn rc_name(&self, l: &RcLine) -> &str {
        self.name(l.name)
    }

    /// The nodes of `l` (lowercase).
    pub(crate) fn rc_nodes(&self, l: &RcLine) -> [&str; 2] {
        [self.name(l.nodes[0]), self.name(l.nodes[1])]
    }

    /// The statement of R or C line `k` as the file writes it: its line,
    /// and its `+` lines with the comment lines between them (with their
    /// line ends). `None` when the lines were not held (a sink with no
    /// [`Sink::TEXT`], or an unchecked block).
    pub(crate) fn statement(&self, k: usize) -> Option<&str> {
        let j = self
            .lines
            .iter()
            .position(|h| h.held == Held::Rc(k as u32))?;
        let mut end = j;
        for (i, h) in self.lines.iter().enumerate().skip(j + 1) {
            match h.held {
                Held::Plus => end = i,
                Held::Trivia => {}
                Held::Statement | Held::Rc(_) => break,
            }
        }
        let (a, z) = (self.lines[j].text.start, self.lines[end].text.end);
        Some(&self.text[a as usize..z as usize])
    }

    /// The bytes held.
    fn held(&self) -> usize {
        self.names.len() + self.text.len() + 48 * self.rc.len()
    }

    fn clear(&mut self) {
        self.name.clear();
        self.total_cap = None;
        self.start = None;
        self.pins = 0;
        self.records.clear();
        self.inst_pins.clear();
        self.rc.clear();
        self.unchecked = false;
        self.tally = Tally::default();
        self.names.clear();
        self.lines.clear();
        self.text.clear();
    }
}

/// The count and the sum of the values of the parasitic R (or C) lines of
/// a block.
#[derive(Debug, Clone, Copy, Default, PartialEq)]
pub(crate) struct Sum {
    pub(crate) count: u64,
    /// The sum of the values read as numbers; `unread` values were not (a
    /// parameter name, a value on a `+` line).
    pub(crate) sum: f64,
    pub(crate) unread: u64,
}

impl Sum {
    pub(crate) fn add(&mut self, value: Option<f64>) {
        self.count += 1;
        match value {
            Some(v) => self.sum += v,
            None => self.unread += 1,
        }
    }
}

/// The parasitic lines of a block that were counted as they came (past
/// [`BlockLimit`]), not held.
#[derive(Debug, Clone, Copy, Default, PartialEq)]
pub(crate) struct Tally {
    pub(crate) r: Sum,
    pub(crate) c: Sum,
    /// The longest element name.
    pub(crate) longest: usize,
    /// The `.SUBCKT` line of the first one (0: none).
    pub(crate) def_line: Option<u32>,
}

/// A finished block, as a [`Sink`] gets it.
pub(crate) struct ReadBlock<'b, 'n> {
    pub(crate) buf: &'b BlockBuf,
    /// The pin of each R and C line held (`None`: a device), by `buf.rc`.
    pub(crate) pins: &'b [Option<Pin>],
    /// The nodes of the block (`None` for an unchecked block).
    pub(crate) nodes: Option<&'b mut BlockNodes<'n>>,
}

/// What a [`Scanner`] gives its sink.
pub(crate) trait Sink {
    /// The sink reads the lines (the text that the parser reads).
    const TEXT: bool;

    /// A finished block.
    fn block(&mut self, b: ReadBlock<'_, '_>);

    /// Line `line` of the file (with its line end), read by the parser
    /// (`keep`) or left out. Lines come in order. Only with [`Sink::TEXT`].
    fn line(&mut self, _line: u32, _full: &str, _keep: bool) {}

    /// The sink needs no more blocks.
    fn done(&self) -> bool {
        false
    }
}

/// The most bytes of one block that are held: a block over it is read
/// without the connectivity check.
#[derive(Debug, Clone, Copy)]
pub(crate) struct BlockLimit(pub(crate) usize);

/// The state of a pass over the blocks of a file.
pub(crate) struct Scanner<'f, S: Sink> {
    facts: &'f FileFacts,
    sink: S,
    limit: BlockLimit,
    /// The delimiter so far (a `*|I` record with its first field only is
    /// split at it).
    delimiter: char,
    /// The block being read.
    cur: Option<BlockBuf>,
    /// An empty buffer to use again.
    spare: BlockBuf,
    /// The index of the next block.
    blocks: u32,
    /// No block after this one is read ([`Scanner::run_blocks`]).
    last: Option<u32>,
    done: bool,
    /// The `.SUBCKT` lines open at this line.
    open: Vec<u32>,
    /// The last statement was read by the parser.
    kept: bool,
    pins: Vec<Option<Pin>>,
}

impl<'f, S: Sink> Scanner<'f, S> {
    pub(crate) fn new(facts: &'f FileFacts, sink: S, limit: BlockLimit) -> Self {
        Scanner {
            facts,
            sink,
            limit,
            delimiter: DEFAULT_DELIMITER,
            cur: None,
            spare: BlockBuf::default(),
            blocks: 0,
            last: None,
            done: false,
            open: Vec::new(),
            kept: true,
            pins: Vec::new(),
        }
    }

    /// Reads `lines` to the end, and gives the sink back.
    pub(crate) fn run(mut self, lines: &mut Lines) -> io::Result<S> {
        while let Some(line) = lines.next_line()? {
            self.line(&line);
        }
        self.end_block();
        Ok(self.sink)
    }

    /// Reads `lines` (opened at the start of block `first`, by its index in
    /// the file) to the end of block `last`, and gives the sink back.
    pub(crate) fn run_blocks(mut self, lines: &mut Lines, first: u32, last: u32) -> io::Result<S> {
        self.blocks = first;
        self.last = Some(last);
        while !self.done
            && !self.sink.done()
            && let Some(line) = lines.next_line()?
        {
            self.line(&line);
            if self.cur.is_none() && self.blocks > last {
                break;
            }
        }
        self.end_block();
        Ok(self.sink)
    }

    fn line(&mut self, line: &Line<'_>) {
        let kind = Kind::of(line.body);
        match kind {
            Kind::Record(rec) => self.record(line, rec),
            Kind::Comment { section: true } => {
                self.end_block();
                self.outside(line, kind);
            }
            Kind::Dot(word, _) => {
                if is_subckt(word) {
                    self.open.push(line.number);
                } else if is_ends(word) {
                    self.open.pop();
                    self.end_block();
                }
                self.in_block_or_outside(line, Held::Statement, kind);
            }
            Kind::Element(letter, l) if self.cur.is_some() && (letter == 'r' || letter == 'c') => {
                self.rc_line(line, letter, l);
            }
            Kind::Element(..) => {
                self.end_block();
                self.outside(line, kind);
            }
            Kind::Plus => self.in_block_or_outside(line, Held::Plus, kind),
            Kind::Blank | Kind::Comment { .. } | Kind::Dollar => {
                self.in_block_or_outside(line, Held::Trivia, kind);
            }
        }
    }

    /// A `*|` record (`rec` is after the `*|`): `*|NET` starts a block,
    /// `*|DELIMITER` sets the delimiter, and the `*|P`, `*|I` and `*|S`
    /// records of a block name its nodes.
    fn record(&mut self, line: &Line<'_>, rec: &str) {
        let (kw, rest) = record_parts(rec);
        if kw.eq_ignore_ascii_case("net")
            && let Some((name, total_cap)) = net_record(rest)
        {
            self.end_block();
            if self.last.is_some_and(|last| self.blocks > last) {
                self.done = true;
                return;
            }
            let mut b = std::mem::take(&mut self.spare);
            b.clear();
            b.index = self.blocks;
            self.blocks += 1;
            b.name.push_str(name);
            b.total_cap = total_cap;
            b.start = Some(line.start);
            let own = b.push_name(name, true);
            b.records.push(Record {
                kind: RecordKind::P,
                name: own,
            });
            self.cur = Some(b);
        } else if kw.eq_ignore_ascii_case("delimiter") {
            self.delimiter = rest.trim().chars().next().unwrap_or(DEFAULT_DELIMITER);
        } else if let Some(b) = &mut self.cur
            && let Some(kind) = record_kind(kw)
        {
            if kind != RecordKind::S {
                b.pins += 1;
            }
            if let Some(node) = record_node(rest) {
                let name = b.push_name(node, true);
                b.records.push(Record { kind, name });
            }
            if kind == RecordKind::I
                && let Some((instance, pin)) = inst_pin(rest, self.delimiter)
            {
                let instance = b.push_name(instance, false);
                let pin = b.push_name(pin, false);
                b.inst_pins.push(InstPinAt { instance, pin });
            }
        }
        self.in_block_or_outside(line, Held::Trivia, Kind::Record(rec));
    }

    /// An R or C line in a block.
    fn rc_line(&mut self, line: &Line<'_>, letter: char, l: &str) {
        let def_line = self.open.last().copied().unwrap_or(0);
        let facts = self.facts;
        let b = self.cur.as_mut().expect("in a block");
        let Some(words) = RcWords::of(l) else {
            self.hold(line, Held::Statement);
            return;
        };
        let (name, [a, z]) = (words.name, words.nodes);
        if b.unchecked {
            // past the limit: counted now, not held
            let own = b.record_name(&b.records[0]);
            let pin = unchecked_pin(
                letter,
                &a.to_ascii_lowercase(),
                &z.to_ascii_lowercase(),
                own,
                facts,
            );
            if pin.is_some() {
                let value = words.value(letter);
                let sum = if letter == 'r' {
                    &mut b.tally.r
                } else {
                    &mut b.tally.c
                };
                sum.add(value);
                b.tally.longest = b.tally.longest.max(name.len());
                b.tally.def_line.get_or_insert(def_line);
            }
            self.emit(line.number, line.full, Held::Rc(0), pin.is_none());
            return;
        }
        let name = b.push_name(name, true);
        let a = b.push_name(a, true);
        let z = b.push_name(z, true);
        b.rc.push(RcLine {
            line: line.number,
            letter,
            name,
            nodes: [a, z],
            value: words.value(letter),
            def_line,
        });
        let k = b.rc.len() as u32 - 1;
        self.hold(line, Held::Rc(k));
        if self.cur.as_ref().is_some_and(|b| b.held() > self.limit.0) {
            self.overflow();
        }
    }

    /// A line in the block being read (held), or outside the blocks.
    fn in_block_or_outside(&mut self, line: &Line<'_>, held: Held, kind: Kind<'_>) {
        if self.cur.is_some() {
            self.hold(line, held);
        } else {
            self.outside(line, kind);
        }
    }

    /// A line outside the blocks: the parser reads it, but for a `+` line
    /// of a statement that it does not read.
    fn outside(&mut self, line: &Line<'_>, kind: Kind<'_>) {
        if kind.is_statement() {
            self.kept = true;
        }
        if S::TEXT {
            let keep = self.kept || !matches!(kind, Kind::Plus);
            self.sink
                .line(line.number, line.full, keep || line.number == 1);
        }
    }

    /// Holds `line` of the block being read (or, past the limit, gives it
    /// to the sink now).
    fn hold(&mut self, line: &Line<'_>, held: Held) {
        let b = self.cur.as_mut().expect("in a block");
        if b.unchecked {
            self.emit(line.number, line.full, held, true);
            return;
        }
        if S::TEXT {
            let start = b.text.len() as u32;
            b.text.push_str(line.full);
            b.lines.push(HeldLine {
                line: line.number,
                held,
                text: NameAt {
                    start,
                    end: b.text.len() as u32,
                },
            });
        }
    }

    /// Gives the sink a line of a block. An R or C line is read by the
    /// parser when it is a device (`device`); a statement always; a
    /// comment, record or `+` line as the statement before it.
    fn emit(&mut self, number: u32, full: &str, held: Held, device: bool) {
        let keep = match held {
            Held::Trivia | Held::Plus => self.kept,
            Held::Statement => {
                self.kept = true;
                true
            }
            Held::Rc(_) => {
                self.kept = device;
                device
            }
        };
        if S::TEXT {
            self.sink.line(number, full, keep || number == 1);
        }
    }

    /// The block being read is over the limit: it is not held any more.
    /// Its R and C lines so far, and the next ones, are counted with no
    /// connectivity check.
    fn overflow(&mut self) {
        let Some(mut b) = self.cur.take() else {
            return;
        };
        b.unchecked = true;
        let own = b.record_name(&b.records[0]).to_owned();
        let mut pins = Vec::with_capacity(b.rc.len());
        for l in &b.rc {
            let [a, z] = b.rc_nodes(l);
            let pin = unchecked_pin(l.letter, a, z, &own, self.facts);
            if pin.is_some() {
                let sum = if l.letter == 'r' {
                    &mut b.tally.r
                } else {
                    &mut b.tally.c
                };
                sum.add(l.value);
                b.tally.longest = b.tally.longest.max(b.rc_name(l).len());
                b.tally.def_line.get_or_insert(l.def_line);
            }
            pins.push(pin);
        }
        let lines = std::mem::take(&mut b.lines);
        let text = std::mem::take(&mut b.text);
        for h in &lines {
            let full = &text[h.text.start as usize..h.text.end as usize];
            let device = match h.held {
                Held::Rc(k) => pins[k as usize].is_none(),
                _ => true,
            };
            self.emit(h.line, full, h.held, device);
        }
        // the lines are counted: only the records stay
        b.rc.clear();
        b.lines = lines;
        b.lines.clear();
        b.text = text;
        b.text.clear();
        self.cur = Some(b);
    }

    /// Ends the block being read: classifies it, gives it to the sink, and
    /// then its lines.
    fn end_block(&mut self) {
        let Some(mut b) = self.cur.take() else {
            return;
        };
        let mut pins = std::mem::take(&mut self.pins);
        pins.clear();
        if b.unchecked {
            self.sink.block(ReadBlock {
                buf: &b,
                pins: &pins,
                nodes: None,
            });
        } else {
            let records: Vec<&str> = b.records.iter().map(|r| b.record_name(r)).collect();
            let rc: Vec<RcNodes<'_>> =
                b.rc.iter()
                    .map(|l| RcNodes {
                        letter: l.letter,
                        nodes: b.rc_nodes(l),
                    })
                    .collect();
            let mut nodes = classify(
                &records,
                &rc,
                &self.facts.nets,
                self.facts.chars.delimiter,
                &mut pins,
            );
            self.sink.block(ReadBlock {
                buf: &b,
                pins: &pins,
                nodes: Some(&mut nodes),
            });
        }
        let lines = std::mem::take(&mut b.lines);
        let text = std::mem::take(&mut b.text);
        for h in &lines {
            let full = &text[h.text.start as usize..h.text.end as usize];
            let device = match h.held {
                Held::Rc(k) => pins[k as usize].is_none(),
                _ => true,
            };
            self.emit(h.line, full, h.held, device);
        }
        self.pins = pins;
        b.lines = lines;
        b.text = text;
        self.spare = b;
    }
}

/// The kind of a `*|P`, `*|I` or `*|S` record by its keyword.
fn record_kind(kw: &str) -> Option<RecordKind> {
    if kw.eq_ignore_ascii_case("p") {
        Some(RecordKind::P)
    } else if kw.eq_ignore_ascii_case("i") {
        Some(RecordKind::I)
    } else if kw.eq_ignore_ascii_case("s") {
        Some(RecordKind::S)
    } else {
        None
    }
}

/// The pin of an R or C line (`letter`, nodes `a` and `z` in lowercase) of
/// an unchecked block of net `own`: a resistor that touches no other net,
/// and every capacitor, are parasitics.
fn unchecked_pin(letter: char, a: &str, z: &str, own: &str, facts: &FileFacts) -> Option<Pin> {
    let other = |n: &str| n != own && facts.nets.contains(n);
    if letter == 'c' {
        Some(Pin::First)
    } else {
        (!other(a) && !other(z)).then_some(Pin::Both)
    }
}

/// The `*|I` record whose text after `*|I` is `rest`:
/// `(<instance><delimiter><pin> <instance> <pin> <type> …)`. The second and
/// third fields give the instance and the pin; a record with fewer fields
/// splits the first at its last `delimiter`.
pub(crate) fn inst_pin(rest: &str, delimiter: char) -> Option<(&str, &str)> {
    let mut fields = rest
        .trim_start()
        .trim_start_matches('(')
        .split(|c: char| c.is_whitespace() || c == ')')
        .filter(|s| !s.is_empty());
    let first = fields.next()?;
    let (instance, pin) = match (fields.next(), fields.next()) {
        (Some(i), Some(p)) => (i, p),
        _ => first.rsplit_once(delimiter)?,
    };
    (!instance.is_empty() && !pin.is_empty()).then_some((instance, pin))
}

/// The prefixes of `name` (lowercase) that end at `divider`, also of the
/// name without its first letter, added to `out`.
pub(crate) fn add_prefixes(name: &str, divider: char, out: &mut FxSet<Box<str>>) {
    let mut add = |n: &str| {
        for (p, _) in n.match_indices(divider) {
            let prefix = &n[..p + divider.len_utf8()];
            if !out.contains(prefix) {
                out.insert(prefix.into());
            }
        }
    };
    add(name);
    if let Some(c) = name.chars().next() {
        add(&name[c.len_utf8()..]);
    }
}
