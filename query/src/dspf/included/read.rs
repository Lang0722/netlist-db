//! The read of a DSPF that the deck includes ([`read_included`]): the text
//! that the parser reads (the file without its parasitic lines, each line
//! mapped to its line in the file; the rule is the scanner's), and what is
//! held of each block. The first line with a byte that is not UTF-8 and
//! the first line that a lone CR ends are in the text, blank when they are
//! left out, so that the warnings name them.

use crate::{
    dspf::format::{
        Ahead, BLOCK_LIMIT, BlockLimit, DefLine, DspfNet, LineStart, Lines, NodeRecord,
        ParserReads, ReadBlock, Scanner, Sink, Source, Stamp, WantWords, Words, read_facts,
    },
    model::LineMap,
    names::{FxMap, FxSet},
    paths::add_prefixes,
};
use netlist_db::parser::DecodedText;
use std::{io, path::Path};

/// One block of an included DSPF.
#[derive(Debug)]
pub(crate) struct IncludedBlock {
    pub(crate) net: DspfNet,
    /// The names (lowercase) of its nodes that can be nodes of the netlist:
    /// its `*|P` and `*|I` names, and the nodes that a line outside the
    /// blocks also names. The load keeps those that the deck has.
    pub(crate) node_names: Vec<Box<str>>,
    /// The definition that holds its first parasitic line, when it has
    /// one.
    pub(crate) def: Option<DefLine>,
}

/// What [`read_included`] holds of a file.
#[derive(Debug)]
pub(crate) struct IncludedRead {
    pub(crate) source: Source,
    pub(crate) blocks: Vec<IncludedBlock>,
    /// The R and C lines in blocks that are devices.
    pub(crate) stray: Stray,
    /// By definition: what its parasitic lines name.
    pub(crate) defs: FxMap<DefLine, ParasiticNames>,
    /// The line of the file of each line of the text.
    pub(crate) lines: LineMap,
}

/// The R and C lines in the blocks of a file that are devices: how many,
/// and the first one.
#[derive(Debug, Clone, Copy, Default)]
pub(crate) struct Stray {
    pub(crate) count: usize,
    pub(crate) first_line: Option<u32>,
}

/// What the parasitic lines of one definition of a file name.
#[derive(Debug, Default)]
pub(crate) struct ParasiticNames {
    /// The prefixes of the names of its parasitic lines that end at the
    /// divider (see [`crate::paths::Flattened`]).
    pub(crate) prefixes: FxSet<Box<str>>,
    /// The length of its longest parasitic element name.
    pub(crate) longest: usize,
}

/// Reads the DSPF at `path` for the parser: the text it reads, and what
/// the load holds.
pub(crate) fn read_included(path: &Path) -> io::Result<(DecodedText, IncludedRead)> {
    read_included_with(path, BlockLimit(BLOCK_LIMIT))
}

/// [`read_included`] with the block limit `limit`.
pub(crate) fn read_included_with(
    path: &Path,
    limit: BlockLimit,
) -> io::Result<(DecodedText, IncludedRead)> {
    let stamp = Stamp::of(path)?;
    let heads = read_facts(path, WantWords::Yes)?;
    let sink = IncludedSink {
        words: heads.words.unwrap_or_default(),
        divider: heads.facts.chars.divider,
        notes: [heads.notes.first_non_utf8, heads.notes.first_lone_cr],
        note_lines: [None, None],
        text: String::new(),
        lines: LineMap::default(),
        blocks: Vec::with_capacity(heads.names.len()),
        stray: Stray::default(),
        defs: FxMap::default(),
        seen: FxSet::default(),
        last_prefix: LastPrefix::default(),
    };
    let mut lines = Lines::open(path, LineStart::FILE, Ahead::Thread)?;
    let mut k = Scanner::new(&heads.facts, sink, limit).run(&mut lines)?;
    // the two passes read one file: the blocks of the second are those
    // that the first named
    stamp.check(path).map_err(|e| {
        io::Error::new(
            io::ErrorKind::InvalidData,
            format!("{e}: load the deck again"),
        )
    })?;
    k.lines.shrink();
    k.text.shrink_to_fit();
    let decoded = DecodedText {
        text: std::mem::take(&mut k.text),
        first_non_utf8: k.note_lines[0],
        lone_cr: k.note_lines[1].into_iter().collect(),
    };
    let read = IncludedRead {
        source: Source {
            path: path.to_path_buf(),
            stamp,
            facts: heads.facts,
        },
        blocks: k.blocks,
        stray: k.stray,
        defs: k.defs,
        lines: k.lines,
    };
    Ok((decoded, read))
}

/// The definition and the part before its last divider of the last name
/// whose prefixes were added.
#[derive(Debug, Default)]
struct LastPrefix {
    def: Option<DefLine>,
    above: String,
}

/// The sink of [`read_included`].
struct IncludedSink {
    /// The words of the lines that the parser reads (see [`Words`]).
    words: Words,
    divider: char,
    /// The first line with a byte that is not UTF-8 and the first line
    /// that a lone CR ends, and their lines in the text.
    notes: [Option<u32>; 2],
    note_lines: [Option<u32>; 2],
    text: String,
    lines: LineMap,
    blocks: Vec<IncludedBlock>,
    stray: Stray,
    defs: FxMap<DefLine, ParasiticNames>,
    /// The node names of the block being read, each once.
    seen: FxSet<Box<str>>,
    last_prefix: LastPrefix,
}

impl IncludedSink {
    /// Adds the prefixes of `name` (lowercase) for definition `def`.
    fn prefixes_of(&mut self, def: DefLine, name: &str) {
        let Some(p) = name.rfind(self.divider) else {
            return;
        };
        // the nodes of one net share their prefixes: once for each run
        if self.last_prefix.def == Some(def) && self.last_prefix.above == name[..p] {
            return;
        }
        self.last_prefix.def = Some(def);
        self.last_prefix.above.clear();
        self.last_prefix.above.push_str(&name[..p]);
        add_prefixes(
            name,
            self.divider,
            &mut self.defs.entry(def).or_default().prefixes,
        );
    }

    /// Notes `name` as a node of the block when the netlist can have it
    /// (`Always`: a record name).
    fn node(&mut self, name: &str, may: MayBeNode) {
        if (may == MayBeNode::Always || self.words.may_hold(name)) && !self.seen.contains(name) {
            self.seen.insert(name.into());
        }
    }

    /// Notes the longest parasitic element name of `def`.
    fn longest(&mut self, def: DefLine, len: usize) {
        let longest = &mut self.defs.entry(def).or_default().longest;
        *longest = (*longest).max(len);
    }
}

/// Whether a node name of a block can be a node of the netlist.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum MayBeNode {
    /// A name of a `*|P` or `*|I` record: a node of the netlist.
    Always,
    /// Another name: when a line outside the blocks names it.
    IfNamed,
}

impl Sink for IncludedSink {
    const TEXT: bool = true;

    fn block(&mut self, rb: ReadBlock<'_, '_>) {
        let b = rb.buf;
        let net = DspfNet::of(&rb);
        let mut first_def = b.tally.def_line;
        self.seen.clear();
        // the nodes of its devices are nodes of the netlist
        for (l, pin) in b.rc.iter().zip(rb.pins) {
            if pin.is_none() {
                let [n0, n1] = b.rc_nodes(l);
                self.words.add_line(n0);
                self.words.add_line(n1);
                self.stray.count += 1;
                self.stray.first_line.get_or_insert(l.line);
            }
        }
        for r in &b.records {
            let may = if r.kind == NodeRecord::S {
                MayBeNode::IfNamed
            } else {
                MayBeNode::Always
            };
            self.node(b.record_name(r), may);
        }
        for (_, l, pin) in rb.parasitics() {
            first_def.get_or_insert(l.def_line);
            let name = b.rc_name(l);
            self.longest(l.def_line, name.len());
            self.prefixes_of(l.def_line, name);
            for (k, n) in b.rc_nodes(l).into_iter().enumerate() {
                self.prefixes_of(l.def_line, n);
                if pin.holds(k) {
                    self.node(n, MayBeNode::IfNamed);
                }
            }
        }
        if b.unchecked {
            self.longest(first_def.unwrap_or(DefLine::TopLevel), b.tally.longest);
        }
        let node_names: Vec<Box<str>> = self.seen.drain().collect();
        self.blocks.push(IncludedBlock {
            net,
            node_names,
            def: first_def,
        });
    }

    fn line(&mut self, line: u32, full: &str, read: ParserReads) {
        let note = self.notes.iter().position(|&n| n == Some(line));
        if read == ParserReads::Yes {
            self.text.push_str(full);
        } else if note.is_some() {
            self.text.push('\n');
        } else {
            return;
        }
        self.lines.push(line);
        if let Some(k) = note {
            self.note_lines[k] = Some(self.lines.lines());
        }
    }
}

#[cfg(test)]
mod tests {
    use super::{BlockLimit, read_included_with};

    /// The text that the parser reads, and a block over the limit.
    #[test]
    fn kept_text_and_a_block_too_large() {
        let dir = std::env::temp_dir().join(format!("dspf-included-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let path = dir.join("t.dspf");
        let text = "*|DSPF 1.0\n.SUBCKT t A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\nR1 A A:1 10\n+ $ comment\nC1 A:1 0 1f\n*|NET B 2e-15\n*|P (B I 0 0 0)\nR2 B B:1 1\nR3 B:1 B:2 2\nRX B:2 A 5\nC2 B:2 0 1f\n* Instance Section\nM1 A B 0 0 n\n.ENDS\n";
        std::fs::write(&path, text).unwrap();
        let (kept, read) = read_included_with(&path, BlockLimit(1 << 20)).unwrap();
        // the records of the first block follow a line that the parser
        // reads; `RX` touches the net `A`: a device
        assert_eq!(
            kept.text,
            "*|DSPF 1.0\n.SUBCKT t A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\nRX B:2 A 5\n* Instance Section\nM1 A B 0 0 n\n.ENDS\n"
        );
        let lines: Vec<u32> = (1..=8).map(|t| read.lines.file_line(t)).collect();
        assert_eq!(lines, [1, 2, 3, 4, 12, 14, 15, 16]);
        assert_eq!((read.stray.count, read.stray.first_line), (1, Some(12)));
        let b = &read.blocks[1].net;
        assert_eq!(
            (b.r.count, b.r.sum, b.c.count, b.unchecked),
            (2, 3.0, 1, false)
        );
        // over the limit: counted with no connectivity check, not held
        let (kept, read) = read_included_with(&path, BlockLimit(8)).unwrap();
        let b = &read.blocks[1].net;
        assert_eq!((b.r.count, b.c.count, b.unchecked), (2, 1, true));
        assert!(!kept.text.contains("R3 "), "{}", kept.text);
        assert!(kept.text.contains("RX B:2 A 5"), "{}", kept.text);
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
