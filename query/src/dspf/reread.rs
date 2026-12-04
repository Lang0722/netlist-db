//! The lines of an included DSPF, read again from the file when a query
//! needs them ("What is read again" in the doc of [`crate::dspf`]): the
//! parasitic pins on a set of nodes (the physical view of a net), the
//! block of a node that only parasitic lines name, a parasitic element by
//! its name, and lines of the file for `subckt_text`. Each read streams the
//! blocks of the definition from the file, a block at a time, and keeps
//! only what it looks for; the file must be the one that the load read.

use super::IncludedDspf;
use crate::{
    Netlist,
    api::QueryError,
    dspf::format::{
        Ahead, BLOCK_LIMIT, BlockLimit, LineStart, RcLetter, ReadBlock, ReadError, Scanner, Sink,
        StopAt, rc_words,
    },
    model::{DefId, ElemKind},
    names::{FxMap, FxSet, near},
    netkey::is_ground_name,
};

/// The pin of a parasitic line on a node: element `element` (as
/// written) of type `kind`, pin `pin` (from 0), on `node` (as written), on
/// line `line` of the file.
#[derive(Debug, Clone)]
pub(crate) struct ParasiticPin {
    pub(crate) line: u32,
    pub(crate) pin: u32,
    pub(crate) element: String,
    pub(crate) kind: ElemKind,
    pub(crate) node: String,
}

/// What the parasitic lines of a definition say of a node name.
#[derive(Debug, Default)]
pub(crate) struct NodeFacts {
    /// The first block that holds the node (by its index in the
    /// definition's DSPF, see [`Netlist::included_dspf`]).
    pub(crate) block: Option<u32>,
    /// A parasitic line has a pin on it.
    pub(crate) touched: bool,
    /// Its spelling on the first parasitic line that names it.
    pub(crate) spelled: Option<String>,
    /// The names (in their first spelling) of the nodes of the parasitic
    /// lines that are close to it, for a "not found" answer.
    pub(crate) close: Vec<String>,
}

/// A parasitic line found by its element name: its DSPF, its block (by
/// index in the DSPF), its line, and its statement (with its `+` lines).
#[derive(Debug)]
pub(crate) struct NamedLine<'d> {
    pub(crate) dspf: &'d IncludedDspf,
    pub(crate) line: u32,
    pub(crate) letter: RcLetter,
    pub(crate) statement: String,
}

/// What [`Netlist::parasitic_named`] finds.
pub(crate) enum Named<'d> {
    Found(NamedLine<'d>),
    /// No parasitic line has the name: the close element names (as
    /// written), for a "not found" answer.
    Missing(Vec<String>),
}

/// The sink of a read of the blocks of one DSPF for one definition:
/// `each` gets the index of each block in the DSPF, and the block; it
/// gives `true` to stop.
struct Each<'d, F> {
    dspf: &'d IncludedDspf,
    each: F,
    stop: bool,
}

impl<F: FnMut(u32, &mut ReadBlock<'_, '_>) -> bool> Sink for Each<'_, F> {
    const TEXT: bool = true;

    fn block(&mut self, mut rb: ReadBlock<'_, '_>) {
        if self.stop {
            return;
        }
        let index = rb.buf.index;
        if let Ok(i) = self
            .dspf
            .blocks
            .nets
            .binary_search_by_key(&index, |n| n.index)
        {
            self.stop = (self.each)(i as u32, &mut rb);
        }
    }

    fn done(&self) -> bool {
        self.stop
    }
}

/// The error of a DSPF that cannot be read again.
fn reread_error(d: &IncludedDspf, e: ReadError) -> QueryError {
    match e {
        ReadError::Changed => QueryError::SourceChanged(format!(
            "the DSPF `{}` changed since the load (its size or its modification time): the lines of its blocks cannot be read again. Load the deck again",
            d.blocks.file
        )),
        ReadError::Io(e) => QueryError::SourceUnreadable(format!(
            "the DSPF `{}` cannot be read again ({e}): the lines of its blocks are not given",
            d.blocks.file
        )),
    }
}

impl IncludedDspf {
    /// Reads the blocks `blocks` (indices in `nets`, in order) from the
    /// file: `each` gets each one (its index here and the block), and
    /// stops the read with `true`.
    fn read_blocks(
        &self,
        blocks: std::ops::RangeInclusive<u32>,
        each: impl FnMut(u32, &mut ReadBlock<'_, '_>) -> bool,
    ) -> Result<(), QueryError> {
        let (Some(first), Some(last)) = (
            self.blocks.nets.get(*blocks.start() as usize),
            self.blocks.nets.get(*blocks.end() as usize),
        ) else {
            return Ok(());
        };
        // one block: read on this thread; more: the next chunk on a thread
        let ahead = if first.index == last.index {
            Ahead::No
        } else {
            Ahead::Thread
        };
        let mut lines = self
            .blocks
            .source
            .lines_at(first.at, ahead)
            .map_err(|e| reread_error(self, e))?;
        let sink = Each {
            dspf: self,
            each,
            stop: false,
        };
        Scanner::new(&self.blocks.source.facts, sink, BlockLimit::FULL)
            .run_to(&mut lines, first.index, StopAt::Block(last.index))
            .map_err(|e| reread_error(self, ReadError::Io(e)))?;
        Ok(())
    }

    /// Reads every block from the file (see [`IncludedDspf::read_blocks`]).
    fn read_all(
        &self,
        each: impl FnMut(u32, &mut ReadBlock<'_, '_>) -> bool,
    ) -> Result<(), QueryError> {
        match self.blocks.nets.len() {
            0 => Ok(()),
            n => self.read_blocks(0..=(n as u32 - 1), each),
        }
    }

    /// The nodes of block `i` (lowercase): its records and the nodes that
    /// its parasitic lines join to them, without ground unless the block is
    /// ground's.
    pub(crate) fn block_nodes(&self, i: u32) -> Result<FxSet<Box<str>>, QueryError> {
        let mut out: FxSet<Box<str>> = FxSet::default();
        let mut unchecked = false;
        self.read_blocks(i..=i, |_, rb| {
            unchecked = rb.buf.unchecked;
            let b = rb.buf;
            for r in &b.records {
                out.insert(b.record_name(r).into());
            }
            for (l, pin) in b.rc.iter().zip(rb.pins) {
                let Some(pin) = pin else { continue };
                for (k, n) in b.rc_nodes(l).into_iter().enumerate() {
                    if pin.holds(k) {
                        out.insert(n.into());
                    }
                }
            }
            true
        })?;
        if unchecked {
            return Err(QueryError::OverLimit(format!(
                "the `*|NET {}` block of `{}` is larger than the {} MiB that the loader holds for one block (diagnostic `dspf_block_too_large`): its lines are not listed",
                self.blocks.nets[i as usize].name,
                self.blocks.file,
                BLOCK_LIMIT >> 20
            )));
        }
        let own = self.blocks.nets[i as usize].name.to_ascii_lowercase();
        if !is_ground_name(&own) {
            out.retain(|n| !is_ground_name(n));
        }
        Ok(out)
    }
}

impl Netlist {
    /// The parasitic pins of definition `def` on the nodes `nodes`
    /// (lowercase), in line order, from every DSPF of the definition (a
    /// coupling capacitor of another block, or of another file, can be on
    /// a node of the net).
    ///
    /// The bound: the list holds every pin, because the answer's `total`
    /// counts them and a page of the pins merged with the device pins can
    /// start anywhere (a cursor is an offset). That is at most two pins for
    /// each parasitic line of the definition's DSPF files on the nodes: for
    /// the net's own block, at most the lines that fit the block limit
    /// (`BLOCK_LIMIT`; a block over it is not read again, see
    /// [`IncludedDspf::block_nodes`]), and for the other blocks their lines
    /// on those nodes (coupling capacitors). A pin holds the element and
    /// the node names: about 100 bytes, so 40 MB for the 200,000 parasitic
    /// lines of the net of `perf_physical_view_gate`.
    pub(crate) fn parasitic_pins(
        &self,
        def: DefId,
        nodes: &FxSet<Box<str>>,
    ) -> Result<Vec<ParasiticPin>, QueryError> {
        let mut out = Vec::new();
        for d in self.included_in(def) {
            d.read_all(|_, rb| {
                let b = rb.buf;
                for (k, (l, pin)) in b.rc.iter().zip(rb.pins).enumerate() {
                    if pin.is_none() {
                        continue;
                    }
                    let n = b.rc_nodes(l);
                    if !nodes.contains(n[0]) && !nodes.contains(n[1]) {
                        continue;
                    }
                    let Some(text) = b.statement(k) else { continue };
                    let words = rc_words(text.lines().next().unwrap_or(""));
                    let [name, a, z, ..] = words.as_slice() else {
                        continue;
                    };
                    for (p, (lower, written)) in n.iter().zip([a, z]).enumerate() {
                        if nodes.contains(*lower) {
                            out.push(ParasiticPin {
                                line: l.line,
                                pin: p as u32,
                                element: self.spelled(name),
                                kind: kind_of(l.letter),
                                node: self.spelled(written),
                            });
                        }
                    }
                }
                false
            })?;
        }
        Ok(out)
    }

    /// What the parasitic lines of definition `def` say of the node
    /// `asked` (any letter case): the first block of its DSPF that holds
    /// it, whether a parasitic line has a pin on it, its spelling there,
    /// and the close names of the nodes of the parasitic lines. The read
    /// stops once the block and a pin are found (the close names are then
    /// not needed).
    pub(crate) fn node_facts(&self, def: DefId, asked: &str) -> Result<NodeFacts, QueryError> {
        let lower = asked.to_ascii_lowercase();
        let mut facts = NodeFacts::default();
        let mut close: FxMap<Box<str>, String> = FxMap::default();
        for (n, d) in self.included_in(def).enumerate() {
            // (the block of a node is that of the first DSPF: see
            // `Netlist::included_dspf`)
            let is_first = n == 0;
            d.read_all(|i, rb| {
                if is_first && facts.block.is_none() && block_holds(rb, &lower) {
                    facts.block = Some(i);
                }
                self.note_node(rb, asked, &lower, &mut facts, &mut close);
                facts.block.is_some() && facts.touched
            })?;
        }
        facts.close = close.into_values().collect();
        Ok(facts)
    }

    /// Notes in `facts` whether a parasitic line of block `rb` has a pin on
    /// the node `asked` (`lower`: lowercase) and its first spelling there,
    /// and adds to `close` (by lowercase name) the nodes of its parasitic
    /// lines whose names are close to it and that the deck does not have,
    /// in their first spelling.
    fn note_node(
        &self,
        rb: &ReadBlock<'_, '_>,
        asked: &str,
        lower: &str,
        facts: &mut NodeFacts,
        close: &mut FxMap<Box<str>, String>,
    ) {
        let b = rb.buf;
        let is_close = |x: &str| near(asked, x) && self.syms.get(x).is_none();
        for (k, (l, pin)) in b.rc.iter().zip(rb.pins).enumerate() {
            if pin.is_none() {
                continue;
            }
            let n = b.rc_nodes(l);
            if !n.contains(&lower) && !n.iter().any(|x| is_close(x)) {
                continue;
            }
            let Some(text) = b.statement(k) else { continue };
            let words = rc_words(text.lines().next().unwrap_or(""));
            let [_, a, z, ..] = words.as_slice() else {
                continue;
            };
            for (x, w) in n.iter().zip([a, z]) {
                if *x == lower {
                    facts.touched = true;
                    facts.spelled.get_or_insert_with(|| (*w).to_owned());
                }
                if is_close(x) {
                    close.entry((*x).into()).or_insert_with(|| (*w).to_owned());
                }
            }
        }
    }

    /// The first parasitic line of definition `def` whose element is named
    /// `name` (any letter case), and the close element names of its
    /// parasitic lines (as written) for a "not found" answer.
    pub(crate) fn parasitic_named(&self, def: DefId, name: &str) -> Result<Named<'_>, QueryError> {
        let lower = name.to_ascii_lowercase();
        let mut found = None;
        let mut close: FxMap<Box<str>, String> = FxMap::default();
        for d in self.included_in(def) {
            d.read_all(|_, rb| {
                let b = rb.buf;
                for (k, (l, pin)) in b.rc.iter().zip(rb.pins).enumerate() {
                    if pin.is_none() {
                        continue;
                    }
                    let n = b.rc_name(l);
                    if found.is_none() && n == lower {
                        found = b.statement(k).map(|s| (l.line, l.letter, s.to_owned()));
                    }
                    if near(name, n) && !close.contains_key(n) {
                        let written = b.statement(k).and_then(|s| {
                            rc_words(s.lines().next()?).first().map(|w| (*w).to_owned())
                        });
                        close.insert(n.into(), written.unwrap_or_else(|| n.to_owned()));
                    }
                }
                found.is_some()
            })?;
            if let Some((line, letter, statement)) = found.take() {
                return Ok(Named::Found(NamedLine {
                    dspf: d,
                    line,
                    letter,
                    statement,
                }));
            }
        }
        Ok(Named::Missing(close.into_values().collect()))
    }

    /// Lines `first + k` for each `k` of `offsets` (consecutive, in order)
    /// of the included DSPF `file` (an index in `Netlist::files`), read
    /// again from the file from the nearest block start before them.
    pub(crate) fn file_lines(
        &self,
        file: u32,
        first: u32,
        offsets: &[usize],
    ) -> Result<Vec<String>, QueryError> {
        let (Some(&a), Some(&z)) = (offsets.first(), offsets.last()) else {
            return Ok(Vec::new());
        };
        let (from, to) = (first + a as u32, first + z as u32);
        let mut dspfs = self.included().filter(|d| d.file_idx == file);
        let Some(d) = dspfs.next() else {
            return Ok(Vec::new());
        };
        let start = std::iter::once(d)
            .chain(dspfs)
            .flat_map(|d| d.blocks.nets.iter().map(|n| n.at))
            .filter(|at| at.line <= from)
            .max_by_key(|at| at.line)
            .unwrap_or(LineStart::FILE);
        let mut lines = d
            .blocks
            .source
            .lines_at(start, Ahead::No)
            .map_err(|e| reread_error(d, e))?;
        let mut out = Vec::with_capacity(offsets.len());
        while let Some(l) = lines
            .next_line()
            .map_err(|e| reread_error(d, ReadError::Io(e)))?
        {
            if l.number > to {
                break;
            }
            if l.number >= from {
                out.push(l.body.to_owned());
            }
        }
        Ok(out)
    }

    /// The spelling of a name of a parasitic line written `written`: that
    /// of the deck when it has the name.
    fn spelled(&self, written: &str) -> String {
        self.syms
            .get(written)
            .map_or(written, |s| self.syms.name(s))
            .to_owned()
    }
}

/// Block `rb` holds the node `lower` (lowercase): its resistors join it to
/// the block, or it is the block node of one of its capacitors.
fn block_holds(rb: &mut ReadBlock<'_, '_>, lower: &str) -> bool {
    let b = rb.buf;
    let pins = rb.pins;
    let Some(nodes) = rb.nodes.as_deref_mut() else {
        return false;
    };
    nodes.holds(lower)
        || b.rc.iter().zip(pins).any(|(l, pin)| {
            pin.is_some_and(|p| {
                b.rc_nodes(l)
                    .iter()
                    .enumerate()
                    .any(|(k, n)| p.holds(k) && *n == lower)
            })
        })
}

/// The type of an element of letter `letter`.
fn kind_of(letter: RcLetter) -> ElemKind {
    match letter {
        RcLetter::R => ElemKind::Resistor,
        RcLetter::C => ElemKind::Capacitor,
    }
}

#[cfg(test)]
mod tests;
