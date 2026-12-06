//! How the names of a back-annotated DSPF fit the netlist ([`NameFit`]):
//! what the resolver of the names (`back_annotated`, module `names`)
//! fills, the diagnostics (module `diags`) report and the load holds (the
//! blocks below the scope, the counts of the `*|I` records).

use crate::{model::DefId, names::FxMap, paths::PathsBelow};
use std::collections::hash_map::Entry;

/// The examples that a diagnostic or a caveat shows of a list of names
/// (`diags::first_names`).
pub(super) const EXAMPLES: usize = 5;

/// An instance below the scope that a name of the file reaches.
#[derive(Debug)]
pub(super) struct PathBelow {
    /// Lowercase element names joined by `.`.
    pub(super) path: String,
    pub(super) def: DefId,
    /// The blocks of its nets.
    pub(super) blocks: u32,
}

/// The blocks of a back-annotated file that name a net below its scope,
/// and the instances there that its names reach.
#[derive(Debug, Default)]
pub(super) struct BlocksBelow {
    /// By id: the instances of [`PathsBelow`], in the order they were
    /// found (the scope is not here).
    pub(super) paths: Vec<PathBelow>,
    /// By path: its id.
    ids: FxMap<Box<str>, u32>,
    /// By (id, net key in its definition): the block.
    blocks: FxMap<(u32, u32), u32>,
}

impl BlocksBelow {
    /// The block of net `key` of the instance `path` below the scope.
    pub(super) fn block(&self, path: &str, key: u32) -> Option<u32> {
        let id = *self.ids.get(path)?;
        self.blocks.get(&(id, key)).copied()
    }

    /// The number of blocks.
    pub(super) fn len(&self) -> usize {
        self.blocks.len()
    }

    /// Block `b` names net `key` of instance `id` of [`PathsBelow`]. A
    /// second block of one net is not kept.
    pub(super) fn add(&mut self, id: u32, key: u32, b: u32) {
        if let Entry::Vacant(v) = self.blocks.entry((id, key)) {
            v.insert(b);
        }
    }

    /// Takes the instances of `tree` (their ids are those of
    /// [`BlocksBelow::add`]) and counts their blocks.
    pub(super) fn finish(&mut self, tree: &PathsBelow<'_>) {
        self.paths = (0..tree.len() as u32)
            .map(|id| {
                let level = tree.level(id);
                PathBelow {
                    path: level.path.clone(),
                    def: level.scope.def,
                    blocks: 0,
                }
            })
            .collect();
        for &(id, _) in self.blocks.keys() {
            self.paths[id as usize].blocks += 1;
        }
        // the scope (id 0) has no path below it
        self.ids = self.paths[1..]
            .iter()
            .zip(1..)
            .map(|(p, id)| (p.path.as_str().into(), id))
            .collect();
    }

    /// The instances below the scope (not the scope itself).
    pub(super) fn instances(&self) -> &[PathBelow] {
        self.paths.get(1..).unwrap_or(&[])
    }
}

/// Why a name of the file fits no part of the netlist, in the order of
/// the diagnostics.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(super) enum Reason {
    /// A name on the path is no instance below the scope.
    InstanceMissing,
    /// The instance has no net of the name (`*|NET`).
    NetMissing,
    /// The instance has no element of the name (`*|I`).
    DeviceMissing,
    /// The pin name names no terminal of the element (`*|I`).
    PinUnknown,
}

impl Reason {
    pub(super) const ALL: [Reason; 4] = [
        Reason::InstanceMissing,
        Reason::NetMissing,
        Reason::DeviceMissing,
        Reason::PinUnknown,
    ];

    pub(super) fn idx(self) -> usize {
        self as usize
    }
}

/// The names of one reason: how many, and the first few as examples.
#[derive(Debug, Default)]
pub(super) struct Misses {
    /// `*|NET` blocks.
    pub(super) blocks: usize,
    /// `*|I` records.
    pub(super) records: usize,
    pub(super) examples: Vec<String>,
}

impl Misses {
    pub(super) fn add(&mut self, of: NameOf, example: impl FnOnce() -> String) {
        if of == NameOf::Record {
            self.records += 1;
        } else {
            self.blocks += 1;
        }
        if self.examples.len() < EXAMPLES {
            self.examples.push(example());
        }
    }
}

/// How the `*|I` records of a file fit the netlist.
#[derive(Debug, Default, Clone, Copy, PartialEq, Eq)]
pub(super) struct PinCounts {
    pub(super) records: usize,
    pub(super) resolved: usize,
    /// Resolved without a letter in front of the path.
    pub(super) by_letter: usize,
}

/// A `*|I` path read without its first letter: as written, and as read.
#[derive(Debug, Clone, PartialEq, Eq)]
pub(super) struct LetterExample {
    pub(super) written: String,
    pub(super) read: String,
}

/// What a name of the file that does not resolve is.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(super) enum NameOf {
    /// The name of a `*|NET` block.
    Block,
    /// The instance path of a `*|I` record.
    Record,
}

/// How the names of a back-annotated file fit the netlist.
#[derive(Debug, Default)]
pub(super) struct NameFit {
    pub(super) below: BlocksBelow,
    /// The names of the blocks with no divider that name no net of the
    /// scope (diagnostic `dspf_net_unmatched`).
    pub(super) unmatched: Vec<String>,
    /// By [`Reason`].
    pub(super) misses: [Misses; 4],
    pub(super) pins: PinCounts,
    /// The first record read without its letter: as written, and as read.
    pub(super) letter_example: Option<LetterExample>,
    /// The blocks (their indices in the file) that hold a `*|I` record
    /// whose path names an element that is not there, in file order, each
    /// once: HSPICE does not expand them.
    pub(super) not_expanded: Vec<u32>,
    /// A `*|NET` or `*|I` name holds the divider.
    pub(super) hierarchical: bool,
}

impl NameFit {
    /// The blocks that give no parasitics.
    pub(super) fn unmatched_blocks(&self) -> usize {
        self.unmatched.len() + self.misses.iter().map(|m| m.blocks).sum::<usize>()
    }
}

#[cfg(test)]
mod tests {
    use super::{BlocksBelow, EXAMPLES, Misses, NameOf};

    #[test]
    fn blocks_below_keep_the_first() {
        let mut b = BlocksBelow::default();
        b.add(1, 7, 0);
        b.add(1, 7, 1);
        b.add(2, 7, 2);
        b.add(2, 8, 3);
        assert_eq!(b.len(), 3);
        assert_eq!(b.blocks[&(1, 7)], 0);
    }

    #[test]
    fn misses_cap_examples() {
        let mut m = Misses::default();
        for k in 0..9 {
            let of = if k % 2 == 0 {
                NameOf::Record
            } else {
                NameOf::Block
            };
            m.add(of, || k.to_string());
        }
        assert_eq!((m.records, m.blocks, m.examples.len()), (5, 4, EXAMPLES));
    }
}
