//! The second pass over a file: its blocks one at a time ([`Scanner`]).
//! Each `*|NET` block is held in a buffer until it ends ([`BlockEdges`]
//! says where), classified ([`classify`]), handed to a [`Sink`], and
//! dropped. A block over [`BlockLimit`] is not held: its R and C lines are
//! counted as they come, without the connectivity check, and so are its
//! records from then on. So what a block holds is bounded by the limit
//! plus one line, whatever it holds. For a sink that reads the text
//! ([`Sink::TEXT`]), [`ParserText`] decides which lines the parser reads.

use super::{
    block::{BlockBuf, Held, ReadBlock},
    classify::{Pin, RcNodes, classify, unchecked_pin},
    edges::{BlockEdges, Edge},
    facts::FileFacts,
    lines::{Line, Lines},
    syntax::{Kind, NodeRecord, RcLetter, RcWords, Record, inst_pin, record_node},
};
use std::io;

/// The most bytes of one block that are held to classify it.
pub(crate) const BLOCK_LIMIT: usize = 256 << 20;

/// The most bytes of one block that are held: a block over it is read
/// without the connectivity check. It is at most [`BLOCK_LIMIT`], so the
/// offsets of a block fit a `u32` (see `block::NameAt`).
#[derive(Debug, Clone, Copy)]
pub(crate) struct BlockLimit(usize);

impl BlockLimit {
    /// The limit of the loader and of the reads again: [`BLOCK_LIMIT`].
    pub(crate) const FULL: BlockLimit = BlockLimit(BLOCK_LIMIT);

    /// A limit of `bytes`, at most [`BLOCK_LIMIT`] (a smaller one is for
    /// the tests of a block over the limit).
    #[cfg(test)]
    pub(crate) fn at_most(bytes: usize) -> BlockLimit {
        BlockLimit(bytes.min(BLOCK_LIMIT))
    }
}

/// What a [`Scanner`] gives its sink, in file order: the lines of the file
/// ([`Sink::line`], with [`Sink::TEXT`]), and each block once it ends
/// ([`Sink::block`]), after the lines of the block: a held block gives its
/// lines when it ends (they are read by the parser or left out by its
/// classification), an unchecked one as they come.
pub(crate) trait Sink {
    /// The sink reads the lines (the text that the parser reads).
    const TEXT: bool;

    /// A finished block.
    fn block(&mut self, b: ReadBlock<'_, '_>);

    /// Line `line` of the file (with its line end), read by the parser or
    /// left out. Only with [`Sink::TEXT`].
    fn line(&mut self, _line: u32, _full: &str, _read: ParserReads) {}

    /// The sink needs no more blocks: the scan stops after the block that
    /// it got last.
    fn done(&self) -> bool {
        false
    }
}

/// Whether the parser reads a line (see [`ParserText`]).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum ParserReads {
    Yes,
    No,
}

/// What a line given to the parser text is.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Role {
    /// A comment, a record, a blank or `$` line: read as the statement
    /// before it.
    Trivia,
    /// A `+` line: read as the statement before it.
    Plus,
    /// A statement that the parser reads: an element line outside the
    /// blocks, a `.` line, an R or C line of a block that is a device.
    Statement,
    /// A parasitic R or C line: left out.
    Parasitic,
    /// A line outside the blocks that is no statement and no `+` line (a
    /// comment, a record, a blank or `$` line): read.
    Other,
}

/// The rule of the text that the parser reads of an included DSPF: every
/// line but the parasitic R and C lines with their `+` lines, and the
/// comment and record lines that follow a line it does not read (a comment
/// between a device and its `+` line is read). Line 1 is always read (it
/// can be the title line).
struct ParserText {
    /// The parser reads the last statement.
    last: ParserReads,
}

impl ParserText {
    /// Gives `line` (`full`, with its line end) of role `role` to `sink`.
    fn give<S: Sink>(&mut self, sink: &mut S, line: u32, full: &str, role: Role) {
        let read = match role {
            Role::Trivia | Role::Plus => self.last,
            Role::Statement => {
                self.last = ParserReads::Yes;
                ParserReads::Yes
            }
            Role::Parasitic => {
                self.last = ParserReads::No;
                ParserReads::No
            }
            Role::Other => ParserReads::Yes,
        };
        let read = if line == 1 { ParserReads::Yes } else { read };
        sink.line(line, full, read);
    }

    /// Gives the held lines of `b` to `sink`: an R or C line is a
    /// parasitic when `pins` (by `b.rc`) gives it a pin.
    fn flush<S: Sink>(&mut self, sink: &mut S, b: &BlockBuf, pins: &[Option<Pin>]) {
        for h in &b.lines {
            let role = match h.held {
                Held::Trivia => Role::Trivia,
                Held::Plus => Role::Plus,
                Held::Statement => Role::Statement,
                Held::Rc(k) if pins[k as usize].is_some() => Role::Parasitic,
                Held::Rc(_) => Role::Statement,
            };
            self.give(sink, h.line, b.held_text(h), role);
        }
    }
}

/// Where a scan stops.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum StopAt {
    /// At the end of the file.
    End,
    /// After block `last` (by its index in the file), or at the end.
    Block(u32),
}

/// The state of a pass over the blocks of a file.
pub(crate) struct Scanner<'f, S: Sink> {
    facts: &'f FileFacts,
    sink: S,
    limit: BlockLimit,
    edges: BlockEdges,
    text: ParserText,
    /// The block being read (`edges` has one open).
    cur: Option<BlockBuf>,
    /// An empty buffer to use again.
    spare: BlockBuf,
    /// The index of the next block.
    next: u32,
    stop: StopAt,
    /// The pins of the R and C lines of the last block.
    pins: Vec<Option<Pin>>,
}

impl<'f, S: Sink> Scanner<'f, S> {
    pub(crate) fn new(facts: &'f FileFacts, sink: S, limit: BlockLimit) -> Self {
        Scanner {
            facts,
            sink,
            limit,
            edges: BlockEdges::default(),
            text: ParserText {
                last: ParserReads::Yes,
            },
            cur: None,
            spare: BlockBuf::default(),
            next: 0,
            stop: StopAt::End,
            pins: Vec::new(),
        }
    }

    /// Reads `lines` to the end, and gives the sink back.
    pub(crate) fn run(self, lines: &mut Lines) -> io::Result<S> {
        self.run_to(lines, 0, StopAt::End)
    }

    /// Reads `lines`, opened at the start of block `first` (by its index
    /// in the file), to `stop`, and gives the sink back.
    pub(crate) fn run_to(mut self, lines: &mut Lines, first: u32, stop: StopAt) -> io::Result<S> {
        self.next = first;
        self.stop = stop;
        while let Some(line) = lines.next_line()? {
            if self.line(&line).is_break() {
                return Ok(self.sink);
            }
        }
        // (the end of the file: the scan stops after the last block)
        _ = self.end_block();
        Ok(self.sink)
    }

    /// Reads one line; `Break` when the scan stops.
    fn line(&mut self, line: &Line<'_>) -> std::ops::ControlFlow<()> {
        use std::ops::ControlFlow::{Break, Continue};
        let kind = Kind::of(line.body);
        match self.edges.line(line.number, kind) {
            Edge::Start { name, total_cap } => {
                if self.end_block().is_break() {
                    return Break(());
                }
                let mut b = std::mem::take(&mut self.spare);
                b.start(self.next, name, total_cap, line.start);
                self.next += 1;
                self.cur = Some(b);
                self.inside(line, Held::Trivia);
            }
            Edge::Inside => match kind {
                Kind::Record(rec) => self.record(line, rec),
                Kind::Element(_, l) => match kind.rc_letter() {
                    Some(letter) => self.rc_line(line, letter, l),
                    // (another element ends the block)
                    None => self.inside(line, Held::Statement),
                },
                Kind::Plus => self.inside(line, Held::Plus),
                Kind::Dot(..) => self.inside(line, Held::Statement),
                Kind::Blank | Kind::Comment { .. } | Kind::Dollar => {
                    self.inside(line, Held::Trivia);
                }
            },
            Edge::End => {
                if self.end_block().is_break() {
                    return Break(());
                }
                self.outside(line, kind);
            }
            Edge::Outside => self.outside(line, kind),
        }
        Continue(())
    }

    /// A `*|` record in a block (`rec` is after the `*|`): the `*|P`, `*|I`
    /// and `*|S` records name its nodes. Past the limit, a record is
    /// counted and not held.
    fn record(&mut self, line: &Line<'_>, rec: &str) {
        let delimiter = self.facts.chars.delimiter;
        let b = self.cur.as_mut().expect("in a block");
        if let Record::Node(kind, rest) = Record::of(rec) {
            if kind != NodeRecord::S {
                b.pins = b.pins.saturating_add(1);
            }
            if b.unchecked {
                b.count_record_past_limit();
            } else {
                if let Some(node) = record_node(rest) {
                    b.add_record(kind, node);
                }
                if kind == NodeRecord::I
                    && let Some((instance, pin)) = inst_pin(rest, delimiter)
                {
                    b.add_inst_pin(instance, pin);
                }
            }
        }
        self.inside(line, Held::Trivia);
    }

    /// An R or C line in a block.
    fn rc_line(&mut self, line: &Line<'_>, letter: RcLetter, l: &str) {
        let def_line = self.edges.def_line();
        let facts = self.facts;
        let b = self.cur.as_mut().expect("in a block");
        let Some(words) = RcWords::of(l) else {
            self.inside(line, Held::Statement);
            return;
        };
        let (name, nodes) = (words.name, words.nodes);
        if b.unchecked {
            // past the limit: counted now, not held
            let [a, z] = nodes.map(str::to_ascii_lowercase);
            let pin = unchecked_pin(letter, [&a, &z], b.own(), &facts.nets);
            if pin.is_some() {
                b.tally.sums.add(letter, words.value(letter));
                b.tally.def_line.get_or_insert(def_line);
            }
            let role = if pin.is_some() {
                Role::Parasitic
            } else {
                Role::Statement
            };
            if S::TEXT {
                self.text.give(&mut self.sink, line.number, line.full, role);
            }
            return;
        }
        let value = words.value(letter);
        let k = b.add_rc(line.number, letter, name, nodes, value, def_line);
        self.inside(line, Held::Rc(k));
    }

    /// A line of the block being read: held (or, for an unchecked block,
    /// given to the sink now). The block goes on unchecked once it holds
    /// more than the limit.
    fn inside(&mut self, line: &Line<'_>, held: Held) {
        let b = self.cur.as_mut().expect("in a block");
        if b.unchecked {
            if S::TEXT {
                let role = match held {
                    Held::Trivia => Role::Trivia,
                    Held::Plus => Role::Plus,
                    Held::Statement | Held::Rc(_) => Role::Statement,
                };
                self.text.give(&mut self.sink, line.number, line.full, role);
            }
            return;
        }
        if S::TEXT {
            b.hold(line.number, line.full, held);
        }
        if b.held_bytes() > self.limit.0 {
            self.overflow();
        }
    }

    /// A line outside the blocks: the parser reads it, but for a `+` line
    /// of a statement that it does not read.
    fn outside(&mut self, line: &Line<'_>, kind: Kind<'_>) {
        if S::TEXT {
            let role = match kind {
                Kind::Plus => Role::Plus,
                k if k.is_statement() => Role::Statement,
                _ => Role::Other,
            };
            self.text.give(&mut self.sink, line.number, line.full, role);
        }
    }

    /// The block being read is over the limit: it is not held any more.
    /// Its R and C lines so far, and the next ones, are counted with no
    /// connectivity check; its lines so far go to the sink now; its records
    /// so far stay (they are under the limit), and the next ones are
    /// counted.
    fn overflow(&mut self) {
        let Some(mut b) = self.cur.take() else {
            return;
        };
        b.unchecked = true;
        let mut pins = std::mem::take(&mut self.pins);
        pins.clear();
        for l in &b.rc {
            let pin = unchecked_pin(l.letter, b.rc_nodes(l), b.own(), &self.facts.nets);
            if pin.is_some() {
                b.tally.sums.add(l.letter, l.value);
                b.tally.def_line.get_or_insert(l.def_line);
            }
            pins.push(pin);
        }
        if S::TEXT {
            self.text.flush(&mut self.sink, &b, &pins);
        }
        // the lines are counted: only the records stay
        b.drop_lines();
        self.pins = pins;
        self.cur = Some(b);
    }

    /// Ends the block being read: classifies it, gives its lines and then
    /// itself to the sink. `Break` when the scan stops after it.
    fn end_block(&mut self) -> std::ops::ControlFlow<()> {
        use std::ops::ControlFlow::{Break, Continue};
        let Some(b) = self.cur.take() else {
            return Continue(());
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
            if S::TEXT {
                self.text.flush(&mut self.sink, &b, &pins);
            }
            self.sink.block(ReadBlock {
                buf: &b,
                pins: &pins,
                nodes: Some(&mut nodes),
            });
        }
        let index = b.index;
        self.pins = pins;
        self.spare = b;
        let last = matches!(self.stop, StopAt::Block(last) if index >= last);
        if last || self.sink.done() {
            Break(())
        } else {
            Continue(())
        }
    }
}

#[cfg(test)]
mod tests;
