//! One `*|NET` block while the scanner reads it ([`BlockBuf`]): its
//! records, its R and C lines with their names in one string, and, for a
//! sink that reads the text, its lines; and the sums of its parasitic
//! lines ([`Sum`]).

use super::{
    classify::Pin,
    edges::DefLine,
    lines::LineStart,
    syntax::{NodeRecord, RcLetter},
};

/// A range of [`BlockBuf::names`] or [`BlockBuf::text`]. Each is under
/// the block limit (at most [`super::BLOCK_LIMIT`], 256 MiB: see
/// [`super::BlockLimit`]) plus one line (at most
/// [`super::lines::MAX_CHUNK`] plus 4 MiB): the scanner checks the bytes
/// held after each line that it holds, and holds nothing of a block once
/// it is over the limit ([`BlockBuf::unchecked`]). So the offsets fit a
/// `u32`.
#[derive(Debug, Clone, Copy, Default)]
pub(crate) struct NameAt {
    start: u32,
    end: u32,
}

impl NameAt {
    fn of(start: usize, end: usize) -> Self {
        let at = |n: usize| u32::try_from(n).expect("a block holds less than 4 GiB");
        NameAt {
            start: at(start),
            end: at(end),
        }
    }

    fn range(self) -> std::ops::Range<usize> {
        self.start as usize..self.end as usize
    }
}

/// A `*|P`, `*|I` or `*|S` record of a block: its first name (lowercase).
#[derive(Debug, Clone, Copy)]
pub(crate) struct Record {
    pub(crate) kind: NodeRecord,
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
    pub(crate) letter: RcLetter,
    /// The element name and the two nodes (lowercase).
    name: NameAt,
    nodes: [NameAt; 2],
    pub(crate) value: Option<f64>,
    /// The definition that holds it: valid in a scan from the start of
    /// the file (the load). A read again starts at a block, after the
    /// `.SUBCKT` lines before it, and gives `DefLine::TopLevel` there: no
    /// read again reads it.
    pub(crate) def_line: DefLine,
    /// Its line in [`BlockBuf::lines`], when the lines are held (a sink
    /// with [`super::Sink::TEXT`]): the lookup of
    /// [`BlockBuf::statement`].
    held_at: Option<u32>,
}

/// What a line of a block is, for the text that the parser reads.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Held {
    /// A comment, a record, a blank or `$` line.
    Trivia,
    /// A `+` line.
    Plus,
    /// A `.` line, or an R or C line with fewer than two nodes: always
    /// read by the parser.
    Statement,
    /// R or C line `k` of the block (`BlockBuf::rc`).
    Rc(u32),
}

/// One line of a block held for the text that the parser reads.
#[derive(Debug, Clone, Copy)]
pub(crate) struct HeldLine {
    pub(crate) line: u32,
    pub(crate) held: Held,
    /// The line with its line end in [`BlockBuf::text`].
    text: NameAt,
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

/// The sums of the parasitic R and C lines of a block.
#[derive(Debug, Clone, Copy, Default, PartialEq)]
pub(crate) struct RcSums {
    pub(crate) r: Sum,
    pub(crate) c: Sum,
}

impl RcSums {
    /// Adds a parasitic line of letter `letter` with value `value`.
    pub(crate) fn add(&mut self, letter: RcLetter, value: Option<f64>) {
        match letter {
            RcLetter::R => self.r.add(value),
            RcLetter::C => self.c.add(value),
        }
    }
}

/// The parasitic lines of a block that were counted as they came (past
/// the block limit), not held.
#[derive(Debug, Clone, Copy, Default, PartialEq)]
pub(crate) struct Tally {
    pub(crate) sums: RcSums,
    /// The definition of the first one, when there is one.
    pub(crate) def_line: Option<DefLine>,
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
    pub(crate) start: LineStart,
    /// The `*|P` and `*|I` records (all of them, held or not).
    pub(crate) pins: u32,
    /// The record of the net (its name), then those of the block that
    /// came before it was over the limit.
    pub(crate) records: Vec<Record>,
    pub(crate) inst_pins: Vec<InstPinAt>,
    pub(crate) rc: Vec<RcLine>,
    /// The block was over the limit: its R and C lines were counted with
    /// no connectivity check, in `tally`, and not held, and its records
    /// from then on were counted, in `records_past_limit`, and not held.
    pub(crate) unchecked: bool,
    pub(crate) tally: Tally,
    /// The `*|P`, `*|I` and `*|S` records that came once the block was
    /// over the limit: counted, not held.
    pub(crate) records_past_limit: u32,
    /// The names of the records and lines (lowercase), and the names of
    /// the `*|I` records as written.
    names: String,
    pub(crate) lines: Vec<HeldLine>,
    text: String,
}

impl BlockBuf {
    /// Starts block `index`, the net `name` at `start`, in this buffer.
    pub(crate) fn start(
        &mut self,
        index: u32,
        name: &str,
        total_cap: Option<f64>,
        start: LineStart,
    ) {
        self.clear();
        self.index = index;
        self.name.push_str(name);
        self.total_cap = total_cap;
        self.start = start;
        let own = self.push_name(name, Case::Lower);
        self.records.push(Record {
            kind: NodeRecord::P,
            name: own,
        });
    }

    fn name(&self, at: NameAt) -> &str {
        &self.names[at.range()]
    }

    fn push_name(&mut self, s: &str, case: Case) -> NameAt {
        let start = self.names.len();
        self.names.push_str(s);
        if case == Case::Lower {
            self.names[start..].make_ascii_lowercase();
        }
        NameAt::of(start, self.names.len())
    }

    /// Adds a `*|P`, `*|I` or `*|S` record of kind `kind` whose first name
    /// is `node`.
    pub(crate) fn add_record(&mut self, kind: NodeRecord, node: &str) {
        let name = self.push_name(node, Case::Lower);
        self.records.push(Record { kind, name });
    }

    /// Adds the instance path and the pin of a `*|I` record, as written.
    pub(crate) fn add_inst_pin(&mut self, instance: &str, pin: &str) {
        let instance = self.push_name(instance, Case::AsWritten);
        let pin = self.push_name(pin, Case::AsWritten);
        self.inst_pins.push(InstPinAt { instance, pin });
    }

    /// Adds an R or C line: its index in `rc`.
    pub(crate) fn add_rc(
        &mut self,
        line: u32,
        letter: RcLetter,
        name: &str,
        nodes: [&str; 2],
        value: Option<f64>,
        def_line: DefLine,
    ) -> u32 {
        let name = self.push_name(name, Case::Lower);
        let a = self.push_name(nodes[0], Case::Lower);
        let z = self.push_name(nodes[1], Case::Lower);
        self.rc.push(RcLine {
            line,
            letter,
            name,
            nodes: [a, z],
            value,
            def_line,
            held_at: None,
        });
        u32::try_from(self.rc.len() - 1).expect("a block holds less than 4 GiB")
    }

    /// Holds line `line` (`full`, with its line end) as `held`; an R or C
    /// line notes where it is held.
    pub(crate) fn hold(&mut self, line: u32, full: &str, held: Held) {
        let start = self.text.len();
        self.text.push_str(full);
        let text = NameAt::of(start, self.text.len());
        let at = u32::try_from(self.lines.len()).expect("a block holds less than 4 GiB");
        if let Held::Rc(k) = held {
            self.rc[k as usize].held_at = Some(at);
        }
        self.lines.push(HeldLine { line, held, text });
    }

    /// The text of a held line, with its line end.
    pub(crate) fn held_text(&self, h: &HeldLine) -> &str {
        &self.text[h.text.range()]
    }

    /// The record name of `r` (lowercase).
    pub(crate) fn record_name(&self, r: &Record) -> &str {
        self.name(r.name)
    }

    /// The net of the block, lowercase.
    pub(crate) fn own(&self) -> &str {
        self.record_name(&self.records[0])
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
    /// [`super::Sink::TEXT`], or an unchecked block).
    ///
    /// The cost: the line is found where [`BlockBuf::hold`] noted it, and
    /// the scan looks at the lines of the statement and at the comment
    /// lines after it up to the next statement, so a read of every
    /// statement of a block looks at each held line at most twice.
    pub(crate) fn statement(&self, k: usize) -> Option<&str> {
        let j = self.rc.get(k)?.held_at? as usize;
        looked_at(1);
        let mut end = j;
        for (i, h) in self.lines.iter().enumerate().skip(j + 1) {
            looked_at(1);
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
    pub(crate) fn held_bytes(&self) -> usize {
        self.names.len()
            + self.text.len()
            + size_of::<RcLine>() * self.rc.len()
            + size_of::<HeldLine>() * self.lines.len()
            + size_of::<Record>() * self.records.len()
            + size_of::<InstPinAt>() * self.inst_pins.len()
    }

    /// Drops the R and C lines and the held lines (the block goes on
    /// unchecked: only the records held so far stay, with their names).
    pub(crate) fn drop_lines(&mut self) {
        self.rc.clear();
        self.lines.clear();
        self.text.clear();
        // the names of the R and C lines come after those of the records
        // that came before them: the names of the records held stay
        let records_end = self
            .records
            .iter()
            .map(|r| r.name.end)
            .chain(self.inst_pins.iter().map(|p| p.pin.end))
            .max()
            .unwrap_or(0);
        self.names.truncate(records_end as usize);
    }

    /// Counts a record that came once the block was over the limit.
    pub(crate) fn count_record_past_limit(&mut self) {
        self.records_past_limit = self.records_past_limit.saturating_add(1);
    }

    fn clear(&mut self) {
        self.name.clear();
        self.total_cap = None;
        self.start = LineStart::FILE;
        self.pins = 0;
        self.records.clear();
        self.inst_pins.clear();
        self.rc.clear();
        self.unchecked = false;
        self.tally = Tally::default();
        self.records_past_limit = 0;
        self.names.clear();
        self.lines.clear();
        self.text.clear();
    }
}

#[cfg(test)]
thread_local! {
    /// The held lines that [`BlockBuf::statement`] looked at on this
    /// thread: the work that the cost test of the physical view counts.
    pub(crate) static LOOKED_AT: std::cell::Cell<u64> = const { std::cell::Cell::new(0) };
}

/// Counts `n` held lines looked at (in tests: [`LOOKED_AT`]).
#[inline]
fn looked_at(n: u64) {
    #[cfg(test)]
    LOOKED_AT.with(|c| c.set(c.get() + n));
    #[cfg(not(test))]
    let _ = n;
}

/// How a name is held.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Case {
    Lower,
    AsWritten,
}

/// A finished block, as a [`super::Sink`] gets it.
pub(crate) struct ReadBlock<'b, 'n> {
    pub(crate) buf: &'b BlockBuf,
    /// The pin of each R and C line held (`None`: a device), by `buf.rc`.
    pub(crate) pins: &'b [Option<Pin>],
    /// The nodes of the block (`None` for an unchecked block).
    pub(crate) nodes: Option<&'b mut super::classify::BlockNodes<'n>>,
}

impl ReadBlock<'_, '_> {
    /// The parasitic lines of the block, with their pins: the held lines
    /// that the classification kept.
    pub(crate) fn parasitics(&self) -> impl Iterator<Item = (usize, &RcLine, Pin)> {
        self.buf
            .rc
            .iter()
            .zip(self.pins)
            .enumerate()
            .filter_map(|(k, (l, pin))| Some((k, l, (*pin)?)))
    }

    /// The sums of the block: of its parasitic lines held, and of those
    /// counted past the limit.
    pub(crate) fn sums(&self) -> RcSums {
        let mut sums = self.buf.tally.sums;
        for (_, l, _) in self.parasitics() {
            sums.add(l.letter, l.value);
        }
        sums
    }
}
