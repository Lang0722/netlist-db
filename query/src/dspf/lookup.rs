//! The `*|NET` block of a net asked below the level where a DSPF has it
//! ([`Netlist::parasitics_above`]): a block that a back-annotated file
//! names by a path below its scope (`XB0/mid`), and the block of the net
//! above that the ports of the instances on the chain join the net to (a
//! net that crosses levels has one block, under its top-most name).

use super::{Dspf, DspfBlocks};
use crate::{
    Netlist,
    api::Parasitics,
    model::{DefId, ElemIdx},
    show::instance_at,
};

/// One instance of the chain from the root to the scope of a query.
#[derive(Debug, Clone, Copy)]
pub(crate) struct ScopeLevel<'a> {
    /// Its instance path, lowercase (`""`: the root).
    pub(crate) path: &'a str,
    pub(crate) def: DefId,
    /// The `X` line that makes it: the definition of the instance above
    /// and its line there (`None`: the root).
    pub(crate) xline: Option<(DefId, ElemIdx)>,
}

/// A block found at another level than the asked one.
struct Hit<'d> {
    blocks: &'d DspfBlocks,
    block: u32,
    parasitics: Parasitics,
    /// The level of the scope that owns the block.
    owner: usize,
    via: Via,
}

/// How the asked net reaches the block of a [`Hit`].
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Via {
    /// The block names it by its path below a scope above it.
    PathBelow,
    /// Ports join it to the net of the block, at a level above.
    Ports,
}

impl Netlist {
    /// The parasitics of net `key` of the last instance of `levels` that
    /// the asked level does not give ([`Netlist::net_parasitics`]): from
    /// the asked level up, the block of the net under each scope of a DSPF
    /// above it (by its path below that scope), then the same for the nets
    /// of the parent that the ports join it to, while it is a port (not
    /// ground, not a `.global` name), with the block of the parent's own
    /// net first. A net on two ports (two ports that `.connect` joins)
    /// goes up through both, in port order, and the first block found
    /// answers. At most the depth of the path, for each level and net.
    pub(crate) fn parasitics_above(
        &self,
        levels: &[ScopeLevel<'_>],
        key: u32,
    ) -> Option<Parasitics> {
        if self.dspf.is_empty() || levels.is_empty() {
            return None;
        }
        let asked = levels.len() - 1;
        let (mut lvl, mut keys) = (asked, vec![key]);
        loop {
            for &key in &keys {
                let hit = if lvl == asked {
                    // (the asked level's own block is `net_parasitics`)
                    self.block_below_scopes(levels, lvl, key, Via::PathBelow)
                } else {
                    self.own_block(&levels[lvl], lvl, key)
                        .or_else(|| self.block_below_scopes(levels, lvl, key, Via::Ports))
                };
                if let Some(hit) = hit {
                    return Some(self.hit_parasitics(levels, hit));
                }
            }
            if lvl == 0 {
                return None;
            }
            let mut above: Vec<u32> = Vec::new();
            for &key in &keys {
                for k in self.ports_above(&levels[lvl], key) {
                    if !above.contains(&k) {
                        above.push(k);
                    }
                }
            }
            if above.is_empty() {
                return None;
            }
            (lvl, keys) = (lvl - 1, above);
        }
    }

    /// The block of net `key` of `level` (level `lvl` of the chain, which
    /// the ports joined the asked net to) at that level: the block of its
    /// logical net in an included DSPF (as a query of that level reads
    /// it), else the block of a back-annotated file for that scope.
    fn own_block<'d>(&'d self, level: &ScopeLevel<'_>, lvl: usize, key: u32) -> Option<Hit<'d>> {
        let hit = |blocks: &'d DspfBlocks, block: u32, parasitics: Parasitics| Hit {
            blocks,
            block,
            parasitics,
            owner: lvl,
            via: Via::Ports,
        };
        if let Some((d, i)) = self.logical_net(&self.def_nets(level.def), key).block {
            return Some(hit(&d.blocks, i, d.blocks.parasitics(i)));
        }
        self.dspf
            .iter()
            .filter(|d| matches!(d, Dspf::BackAnnotated(_)) && d.matches(level.path, level.def))
            .find_map(|d| {
                let &i = d.blocks().by_name.get(&key)?;
                Some(hit(d.blocks(), i, d.parasitics(i)))
            })
    }

    /// The block of net `key` of level `lvl` of `levels` that a
    /// back-annotated file names by its path below a scope above it, the
    /// nearest scope first.
    fn block_below_scopes<'d>(
        &'d self,
        levels: &[ScopeLevel<'_>],
        lvl: usize,
        key: u32,
        via: Via,
    ) -> Option<Hit<'d>> {
        let here = &levels[lvl];
        for owner in (0..lvl).rev() {
            let at = &levels[owner];
            let rel = if at.path.is_empty() {
                here.path
            } else {
                here.path.get(at.path.len() + 1..)?
            };
            for d in self.back_annotated() {
                if !d.target.matches(at.path, at.def) {
                    continue;
                }
                if let Some(block) = d.fit.below.block(rel, key) {
                    return Some(Hit {
                        blocks: &d.blocks,
                        block,
                        parasitics: d.parasitics(block),
                        owner,
                        via,
                    });
                }
            }
        }
        None
    }

    /// The net keys, in the parent, of the nets that net `key` of
    /// instance `level` is joined to through its ports, in port order:
    /// none when it is no port, ground or a `.global` name, or for a port
    /// past the nodes of the `X` line.
    fn ports_above(&self, level: &ScopeLevel<'_>, key: u32) -> Vec<u32> {
        let nets = self.def_nets(level.def);
        let Some((parent, x)) = level.xline else {
            return Vec::new();
        };
        if nets.is_ground(key) || nets.is_global(key) {
            return Vec::new();
        }
        let holder = &self.defs[parent.idx()];
        let nodes = holder.element_pins(&holder.elements[x]);
        let above = self.def_nets(parent);
        nets.ports_on(key)
            .filter_map(|port| nodes.get(port).map(|&node| above.key(node)))
            .collect()
    }

    /// The parasitics of `hit`, which say where the file has the net.
    fn hit_parasitics(&self, levels: &[ScopeLevel<'_>], hit: Hit<'_>) -> Parasitics {
        let d = hit.blocks;
        let name = &d.nets[hit.block as usize].name;
        let scope = levels[hit.owner].path;
        let at = instance_at(scope);
        let note = match hit.via {
            Via::Ports => format!(
                "`{}` has this net as its `*|NET {name}` block at {at}: the ports of the instances on the path join this net to that one, and a net that crosses levels has one block, under its top-most name (not probed in HSPICE)",
                d.file
            ),
            Via::PathBelow => format!(
                "`{}` names this net `{name}`, a path below {at} (the divider is `{}`): its `*|NET` block is matched through the instances of the path (not probed in HSPICE)",
                d.file,
                d.divider()
            ),
        };
        let mut p = hit.parasitics;
        p.caveats.insert(0, note);
        p.dspf_net = Some(name.clone());
        p.dspf_scope = Some(scope.to_owned());
        p
    }
}
