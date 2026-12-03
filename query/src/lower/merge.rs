//! The statements of one `LocalAST` in line order. The parser keeps each
//! kind of statement in a list of its own, each list in line order; the
//! lowering visits them merged, so that the diagnostics of a file are in
//! line order and each name gets the spelling of its first appearance.

use netlist_db::{ParseError, parse_tree::LocalAST};

/// The kinds of statements of a `LocalAST`, in the order that breaks a tie
/// between the first statements of two kinds on one line.
#[derive(Debug, Clone, Copy)]
pub(super) enum Kind {
    Note,
    Subckt,
    Element,
    Model,
    Param,
    Func,
    Global,
    Connect,
    Option,
    Command,
}

const KINDS: [Kind; 10] = [
    Kind::Note,
    Kind::Subckt,
    Kind::Element,
    Kind::Model,
    Kind::Param,
    Kind::Func,
    Kind::Global,
    Kind::Connect,
    Kind::Option,
    Kind::Command,
];

/// A located note of a `LocalAST`, reported in line order.
#[derive(Clone, Copy)]
pub(super) enum Note<'p> {
    Error(&'p ParseError),
    /// The first and the last line of a `.prot` region.
    Protected(u32, u32),
    /// A `.end` line in a file that is not the top file: it was ignored.
    EndInInclude,
}

/// A note and its line.
pub(super) struct LineNote<'p> {
    pub(super) line: u32,
    pub(super) note: Note<'p>,
}

/// The notes of `local` (its errors, protected regions and ignored `.end`
/// lines), sorted by line.
pub(super) fn notes(local: &LocalAST) -> Vec<LineNote<'_>> {
    let mut notes: Vec<LineNote> = Vec::new();
    notes.extend(local.errors.iter().map(|e| LineNote {
        line: e.pos.map_or(0, |p| p.line_num),
        note: Note::Error(e),
    }));
    notes.extend(local.protected.iter().map(|&(a, b)| LineNote {
        line: a,
        note: Note::Protected(a, b),
    }));
    notes.extend(local.ignored_end.iter().map(|&l| LineNote {
        line: l,
        note: Note::EndInInclude,
    }));
    notes.sort_by_key(|n| n.line);
    notes
}

/// The statements of a `LocalAST` and its notes in line order, as (kind,
/// index in the list of that kind).
///
/// It does not sort: it takes the kind whose next statement comes first
/// (on one line, the first in [`KINDS`]), then the statements of that kind
/// up to the line of the next statement of the other kinds, in one run (on
/// that line too). A sort would hold an entry for each statement at once.
pub(super) struct LineMerge<'a> {
    local: &'a LocalAST,
    notes: &'a [LineNote<'a>],
    /// The next statement of each kind, by its place in [`KINDS`].
    next: [usize; KINDS.len()],
    /// The run being read: its kind, and the last line it reads.
    run: Option<(usize, u32)>,
}

impl<'a> LineMerge<'a> {
    pub(super) fn new(local: &'a LocalAST, notes: &'a [LineNote<'a>]) -> Self {
        LineMerge {
            local,
            notes,
            next: [0; KINDS.len()],
            run: None,
        }
    }

    /// The line of statement `i` of kind `k`; each kind is in line order.
    fn line(&self, k: Kind, i: usize) -> Option<u32> {
        let local = self.local;
        match k {
            Kind::Note => self.notes.get(i).map(|n| n.line),
            Kind::Subckt => local.subckt.get(i).map(|s| s.name.line_num.get()),
            Kind::Element => local.instance.get(i).map(|e| e.name.line_num.get()),
            Kind::Model => local.model.get(i).map(|m| m.name.line_num.get()),
            Kind::Param => local.param.get(i).map(|kv| kv.k.line_num.get()),
            Kind::Func => local.param_func.get(i).map(|f| f.name.line_num.get()),
            Kind::Global => local.global.get(i).map(|g| g.line_num.get()),
            Kind::Connect => local.connect.get(i).map(|c| c.node1.line_num.get()),
            Kind::Option => local.option.get(i).map(|(k, _)| k.line_num.get()),
            Kind::Command => local.unknown.get(i).map(|c| c.cmd.line_num.get()),
        }
    }

    /// The next run: the kind with the first next statement, and the line
    /// of the next statement of the other kinds (`u32::MAX`: none).
    fn next_run(&self) -> Option<(usize, u32)> {
        let mut first: Option<(u32, usize)> = None;
        let mut then = u32::MAX;
        for (k, &kind) in KINDS.iter().enumerate() {
            let Some(l) = self.line(kind, self.next[k]) else {
                continue;
            };
            match first {
                Some((fl, _)) if fl <= l => then = then.min(l),
                _ => {
                    if let Some((fl, _)) = first {
                        then = then.min(fl);
                    }
                    first = Some((l, k));
                }
            }
        }
        first.map(|(_, k)| (k, then))
    }
}

impl Iterator for LineMerge<'_> {
    type Item = (Kind, usize);

    fn next(&mut self) -> Option<(Kind, usize)> {
        loop {
            if let Some((k, then)) = self.run
                && let Some(l) = self.line(KINDS[k], self.next[k])
                && l <= then
            {
                let i = self.next[k];
                self.next[k] += 1;
                return Some((KINDS[k], i));
            }
            self.run = Some(self.next_run()?);
        }
    }
}
