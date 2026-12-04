//! The net of a node in a definition with an included DSPF: the one place
//! that decides how its `*|NET` blocks and its `.connect` statements make
//! one net ([`Netlist::logical_net`], [`Netlist::physical_net`]).
//!
//! With no included DSPF, the net of a node is the one that
//! [`crate::netkey::DefNets`] gives (ground, the `.connect` net, or the
//! node). With one, a node of a block is on the logical net of the block
//! (the first block that names it, `Dspf::by_node`), which holds every
//! node of the block. With `.connect` statements too, a block and a
//! joined net that share a node are one net, whichever of its nodes is
//! asked: the net holds the first block of the asked node, every block of
//! every node that a joined net of it holds, the nodes of those blocks,
//! and the joined nets of those nodes, until nothing is added. Only a node
//! that `.connect` names leads from a block to another one (to every block
//! that holds it, not only the first: `IncludedDspf::later_blocks`): two
//! blocks that only share a node stay two nets, as with no `.connect`.
//! The net takes the key and the name of its first block in the file;
//! each other block keeps its own parasitics, which a caveat gives
//! ([`Netlist::joined_blocks_caveat`]). None of this was probed in HSPICE.
//!
//! It reads the blocks of its parent's [`IncludedDspf`] (`by_node`,
//! `by_name`, the nodes of each block), and the parent keeps it as a
//! module of its own because the rule reads the nets of `crate::netkey`
//! too.

use super::IncludedDspf;
use crate::{
    Netlist,
    api::{NetView, QueryError},
    names::FxSet,
    netkey::DefNets,
};
use std::borrow::Cow;

/// The net of a node (see the module doc).
pub(crate) struct LogicalNet<'d> {
    /// Its key: that of its first block when it has one, else of its
    /// `.connect` net or of the node.
    pub(crate) key: u32,
    /// The included DSPF of the definition and the block of the net there,
    /// the first in the file.
    pub(crate) block: Option<(&'d IncludedDspf, u32)>,
    /// The other blocks that `.connect` joins to it, in file order.
    pub(crate) more_blocks: Vec<u32>,
    /// The keys of its nodes, before `.connect` (the pins of each are
    /// those of its `.connect` net).
    nodes: Nodes<'d>,
    /// The keys of the `.connect` nets that it holds, sorted.
    pub(crate) connected: Vec<u32>,
}

/// The keys of the nodes of a [`LogicalNet`]: one node (no allocation),
/// or a list.
enum Nodes<'d> {
    One(u32),
    Many(Cow<'d, [u32]>),
}

impl LogicalNet<'_> {
    /// The keys of its nodes, before `.connect`.
    pub(crate) fn nodes(&self) -> &[u32] {
        match &self.nodes {
            Nodes::One(k) => std::slice::from_ref(k),
            Nodes::Many(keys) => keys,
        }
    }

    /// The net of a node with key `key` that no block holds: its `.connect`
    /// net, or itself.
    fn plain(nets: &DefNets<'_>, key: u32) -> Self {
        let joined = nets.joined(key);
        LogicalNet {
            key: joined,
            block: None,
            more_blocks: Vec::new(),
            nodes: Nodes::One(key),
            connected: nets
                .connected(joined)
                .map(|_| vec![joined])
                .unwrap_or_default(),
        }
    }

    /// The net of block `i` of `d` in a definition with no `.connect`
    /// (`key`: the key of the node asked, for a block whose name the deck
    /// does not have).
    fn block(d: &IncludedDspf, i: u32, key: u32) -> LogicalNet<'_> {
        let b = &d.blocks.nets[i as usize];
        LogicalNet {
            key: b.key.unwrap_or(key),
            block: Some((d, i)),
            more_blocks: Vec::new(),
            nodes: Nodes::Many(Cow::Borrowed(&b.nodes)),
            connected: Vec::new(),
        }
    }
}

impl Netlist {
    /// The logical net of the node with key `key` (before `.connect`) in
    /// the definition of `nets` (see the module doc).
    pub(crate) fn logical_net<'d>(&'d self, nets: &DefNets<'d>, key: u32) -> LogicalNet<'d> {
        let Some(d) = self.included_dspf(nets.def()) else {
            return LogicalNet::plain(nets, key);
        };
        if !nets.has_connect() {
            return match d.by_node.get(&key) {
                Some(&i) => LogicalNet::block(d, i, key),
                None => LogicalNet::plain(nets, key),
            };
        }
        joined_blocks(self, nets, d, key, None)
    }

    /// The net of the node with key `key` as written (the physical view):
    /// the block it names (see [`Netlist::block_net`]); else the node and
    /// its `.connect` net.
    pub(crate) fn physical_net<'d>(&'d self, nets: &DefNets<'d>, key: u32) -> LogicalNet<'d> {
        let block = self
            .included_dspf(nets.def())
            .and_then(|d| Some((d, *d.blocks.by_name.get(&key)?)));
        match block {
            Some((d, i)) => self.block_net(nets, d, i, key),
            None => LogicalNet::plain(nets, key),
        }
    }

    /// The logical net of block `i` of `d`, the included DSPF of the
    /// definition of `nets`, with what `.connect` joins to it (`key`: the
    /// key of the node asked).
    pub(crate) fn block_net<'d>(
        &'d self,
        nets: &DefNets<'d>,
        d: &'d IncludedDspf,
        i: u32,
        key: u32,
    ) -> LogicalNet<'d> {
        if nets.has_connect() {
            joined_blocks(self, nets, d, key, Some(i))
        } else {
            LogicalNet::block(d, i, key)
        }
    }

    /// The positions of the ports of the definition of `nets` on the net
    /// with key `key`, in order, as `view` reads the nets: in the logical
    /// view, the ports whose logical net it is (a port that is a node of a
    /// DSPF net is on that net); in the physical view, those whose node,
    /// or `.connect` net, it is. `net_info` and `trace_net` both ask this.
    pub(crate) fn ports_on_net(&self, nets: &DefNets<'_>, view: NetView, key: u32) -> Vec<usize> {
        // with no included DSPF, the logical net of a port is its
        // `.connect` net: no work per port
        if view == NetView::Physical || self.included_dspf(nets.def()).is_none() {
            return nets.ports_on(key).collect();
        }
        let ports = &self.defs[nets.def().idx()].ports;
        (0..ports.len())
            .filter(|&p| self.logical_net(nets, self.net_key(ports[p])).key == key)
            .collect()
    }

    /// Adds to `nodes` (lowercase names, the nodes whose parasitic lines
    /// the physical view lists) the nodes of the other blocks of `ln` and
    /// the nodes that `.connect` joins to a node of `nodes`.
    pub(crate) fn add_joined_nodes(
        &self,
        nets: &DefNets<'_>,
        ln: &LogicalNet<'_>,
        nodes: &mut FxSet<Box<str>>,
    ) -> Result<(), QueryError> {
        if !nets.has_connect() {
            return Ok(());
        }
        if let Some((d, _)) = ln.block {
            for &i in &ln.more_blocks {
                nodes.extend(d.block_nodes(i)?);
            }
        }
        let more: Vec<Box<str>> = nodes
            .iter()
            .filter_map(|n| self.syms.get(n))
            .filter_map(|s| nets.connected(nets.key(s)))
            .flat_map(|cn| cn.nodes())
            .map(|&s| self.syms.name(s).to_ascii_lowercase().into())
            .collect();
        nodes.extend(more);
        Ok(())
    }

    /// The caveat of a net whose first block is `block` and that holds the
    /// blocks `more_blocks` too (see [`LogicalNet`]): the parasitics of
    /// the answer are those of its first block, and each other block has
    /// its own.
    pub(crate) fn joined_blocks_caveat(
        &self,
        block: Option<(&IncludedDspf, u32)>,
        more_blocks: &[u32],
    ) -> Option<String> {
        let (d, first) = block?;
        if more_blocks.is_empty() {
            return None;
        }
        let others: Vec<String> = more_blocks
            .iter()
            .map(|&i| {
                let b = &d.blocks.nets[i as usize];
                format!("`{}` ({} R, {} C)", b.name, b.r.count, b.c.count)
            })
            .collect();
        Some(format!(
            "`.connect` joins nodes of the DSPF nets `{}`, {} (their `*|NET` blocks in `{}`) into this net: the answer lists the pins of all their nodes, and `parasitics` is the block of `{}` only; the others have their own parasitics (not probed)",
            d.blocks.nets[first as usize].name,
            others.join(", "),
            d.blocks.file,
            d.blocks.nets[first as usize].name,
        ))
    }
}

/// The net of the node with key `key` (and of block `start`, when given)
/// in `d`, in a definition whose `.connect` statements join nodes: the
/// blocks and the joined nets that share a node, as the module doc says.
fn joined_blocks<'d>(
    net: &Netlist,
    nets: &DefNets<'d>,
    d: &'d IncludedDspf,
    key: u32,
    start: Option<u32>,
) -> LogicalNet<'d> {
    // each node once: (key before `.connect`, its block is on the net)
    let mut keys: Vec<(u32, bool)> = vec![(key, start.is_none())];
    let mut seen: FxSet<u32> = std::iter::once(key).collect();
    let mut blocks: Vec<u32> = Vec::new();
    let mut connected: Vec<u32> = Vec::new();
    let mut add_block = |b: u32, keys: &mut Vec<(u32, bool)>, seen: &mut FxSet<u32>| {
        if !blocks.contains(&b) {
            blocks.push(b);
            for &n in &d.blocks.nets[b as usize].nodes {
                if seen.insert(n) {
                    keys.push((n, false));
                }
            }
        }
    };
    if let Some(b) = start {
        add_block(b, &mut keys, &mut seen);
    }
    let mut at = 0;
    while at < keys.len() {
        let (k, follow) = keys[at];
        at += 1;
        let jk = nets.joined(k);
        let named = nets.connected(jk).inspect(|cn| {
            if !connected.contains(&jk) {
                connected.push(jk);
                for &s in cn.nodes() {
                    let nk = net.net_key(s);
                    if seen.insert(nk) {
                        keys.push((nk, true));
                    }
                }
            }
        });
        // the node asked, and a node that `.connect` names, lead to its
        // first block; a node that `.connect` names also to its later
        // blocks, so the blocks of the net do not depend on which of its
        // nodes is asked
        if (follow || named.is_some())
            && let Some(&b) = d.by_node.get(&k)
        {
            add_block(b, &mut keys, &mut seen);
        }
        if named.is_some() {
            for &b in d.later_blocks.get(&k).into_iter().flatten() {
                add_block(b, &mut keys, &mut seen);
            }
        }
    }
    blocks.sort_unstable();
    connected.sort_unstable();
    let Some((&first, more_blocks)) = blocks.split_first() else {
        return LogicalNet::plain(nets, key);
    };
    let net_key = d.blocks.nets[first as usize]
        .key
        .or_else(|| connected.first().copied())
        .unwrap_or_else(|| nets.joined(key));
    LogicalNet {
        key: net_key,
        block: Some((d, first)),
        more_blocks: more_blocks.to_vec(),
        nodes: Nodes::Many(Cow::Owned(keys.into_iter().map(|(k, _)| k).collect())),
        connected,
    }
}
