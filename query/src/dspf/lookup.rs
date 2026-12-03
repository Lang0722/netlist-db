//! The `*|NET` block of a net asked below the level where a DSPF has it
//! ([`Netlist::parasitics_above`]): a block that a back-annotated file
//! names by a path below its scope (`XB0/mid`), and the block of the net
//! above that the ports of the instances on the chain join the net to (a
//! net that crosses levels has one block, under its top-most name).

use super::{Dspf, Mode};
use crate::{
    Netlist,
    api::Parasitics,
    model::{DefId, ElemIdx},
    netkey::GROUND_KEY,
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
    dspf: &'d Dspf,
    block: u32,
    /// The level of the scope that owns the block.
    owner: usize,
    /// Ports joined the asked net to the net of the block.
    climbed: bool,
}

impl Netlist {
    /// The parasitics of net `key` of the last instance of `levels` that
    /// the asked level does not give ([`Netlist::net_parasitics`]): from
    /// the asked level up, the block of the net under each scope of a DSPF
    /// above it (by its path below that scope), then the same for the net
    /// of the parent that the port joins it to, while it is a port (not
    /// ground, not a `.global` name). At most the depth of the path, for
    /// each level.
    pub(crate) fn parasitics_above(
        &self,
        levels: &[ScopeLevel<'_>],
        key: u32,
    ) -> Option<Parasitics> {
        if self.dspf.is_empty() || levels.is_empty() {
            return None;
        }
        let asked = levels.len() - 1;
        let (mut lvl, mut key) = (asked, key);
        loop {
            if let Some(hit) = self.block_at(levels, lvl, key, lvl != asked) {
                return Some(self.hit_parasitics(levels, &hit));
            }
            if lvl == 0 {
                return None;
            }
            key = self.port_above(&levels[lvl], key)?;
            lvl -= 1;
        }
    }

    /// The block of net `key` of level `lvl` of `levels`: owned by a scope
    /// at that level (when `climbed`: the asked level is tried by
    /// [`Netlist::net_parasitics`]), else by the nearest scope above it,
    /// by its path below that scope.
    fn block_at<'d>(
        &'d self,
        levels: &[ScopeLevel<'_>],
        lvl: usize,
        key: u32,
        climbed: bool,
    ) -> Option<Hit<'d>> {
        let here = &levels[lvl];
        for owner in (0..=lvl).rev() {
            let at = &levels[owner];
            if owner == lvl && !climbed {
                continue;
            }
            let rel = if owner == lvl {
                ""
            } else if at.path.is_empty() {
                here.path
            } else {
                here.path.get(at.path.len() + 1..)?
            };
            for d in self
                .dspf
                .iter()
                .filter(|d| d.target.matches(at.path, at.def))
            {
                let block = if owner == lvl {
                    d.by_name.get(&key).copied().or_else(|| {
                        (d.mode == Mode::Included)
                            .then(|| d.by_node.get(&key).copied())
                            .flatten()
                    })
                } else {
                    d.below.block(rel, key)
                };
                if let Some(block) = block {
                    return Some(Hit {
                        dspf: d,
                        block,
                        owner,
                        climbed,
                    });
                }
            }
        }
        None
    }

    /// The net key, in the parent, of the net that net `key` of instance
    /// `level` is joined to through its port: `None` when it is no port,
    /// ground or a `.global` name, or the `X` line has too few nodes.
    fn port_above(&self, level: &ScopeLevel<'_>, key: u32) -> Option<u32> {
        if key == GROUND_KEY || self.globals.iter().any(|g| g.0 == key) {
            return None;
        }
        let (parent, x) = level.xline?;
        let def = level.def;
        let port = self.defs[def.idx()]
            .ports
            .iter()
            .position(|&p| self.joined_key(def, self.net_key(p)) == key)?;
        let holder = &self.defs[parent.idx()];
        let node = *holder.element_pins(&holder.elements[x]).get(port)?;
        Some(self.joined_key(parent, self.net_key(node)))
    }

    /// The parasitics of `hit`, which say where the file has the net.
    fn hit_parasitics(&self, levels: &[ScopeLevel<'_>], hit: &Hit<'_>) -> Parasitics {
        let d = hit.dspf;
        let name = &d.nets[hit.block as usize].name;
        let scope = levels[hit.owner].path;
        let at = if scope.is_empty() {
            "the top level".to_owned()
        } else {
            format!("`{scope}`")
        };
        let note = if hit.climbed {
            format!(
                "`{}` has this net as its `*|NET {name}` block at {at}: the ports of the instances on the path join this net to that one, and a net that crosses levels has one block, under its top-most name (not probed in HSPICE)",
                d.file
            )
        } else {
            format!(
                "`{}` names this net `{name}`, a path below {at} (the divider is `{}`): its `*|NET` block is matched through the instances of the path (not probed in HSPICE)",
                d.file, d.divider
            )
        };
        let mut p = d.parasitics(hit.block);
        p.caveats.insert(0, note);
        p.dspf_net = Some(name.clone());
        p.dspf_scope = Some(scope.to_owned());
        p
    }
}
