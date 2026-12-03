//! The caveats of the nets that `.connect` statements join (the rule is in
//! [`crate::netkey`], module `joined`): a node asked by a name that
//! `.connect` replaces, the nodes of a joined net, the statements in `.if`
//! branches and in `.alter` blocks, and a joined net that meets a DSPF.
//! Each says that the rule is the HSPICE manual's and was not probed.

use super::FoundNet;
use crate::{
    Netlist,
    intern::Sym,
    model::{ConnectDef, DefId},
    netkey::JoinedNet,
};

/// The most names or lines that one caveat lists.
const MAX_LISTED: usize = 20;

/// The rule, as the caveats cite it.
const RULE: &str =
    "the HSPICE manual's rule: the first node of `.connect` replaces the second; not probed";

/// `items` joined by `, `, at most [`MAX_LISTED`] of them, then how many
/// more there are.
fn listed(items: impl ExactSizeIterator<Item = String>) -> String {
    let total = items.len();
    let mut out: Vec<String> = items.take(MAX_LISTED).collect();
    if total > MAX_LISTED {
        out.push(format!("and {} more", total - MAX_LISTED));
    }
    out.join(", ")
}

impl Netlist {
    /// The places of the statements `stmts` of `def`, listed.
    fn stmt_places(&self, def: DefId, stmts: &[u32]) -> String {
        let connects = &self.defs[def.idx()].connects;
        listed(
            stmts
                .iter()
                .map(|&i| self.loc_string(connects[i as usize].loc)),
        )
    }

    /// The caveats of net `found` of `def`, asked as `asked` and shown as
    /// `shown`, that come from `.connect`. `dspf`: the scope has a DSPF
    /// for this net (included in `def`, or a `*|NET` block of a
    /// `.option sim_dspf` file).
    pub(super) fn joined_caveats(
        &self,
        found: &FoundNet<'_>,
        def: DefId,
        asked: &str,
        shown: &str,
        dspf: bool,
    ) -> Vec<String> {
        let mut out = Vec::new();
        if self.defs[def.idx()].connects.is_empty() {
            return out;
        }
        if let Some(jn) = found.joined {
            let places = self.stmt_places(def, &jn.stmts);
            if found.block.is_none() && found.asked_key != found.key {
                let kept = if found.is_ground {
                    "ground".to_owned()
                } else {
                    format!("`{shown}`")
                };
                out.push(format!(
                    "`{asked}` is joined to {kept} by `.connect` ({places}): HSPICE evaluates the joined nodes as one node, {kept} ({RULE}). This answer is for that net"
                ));
            }
            out.push(self.joined_net_caveat(found, jn, def, shown, &places));
            out.extend(self.joined_if_caveat(def, jn));
            if dspf {
                out.push(format!(
                    "`{}` has a DSPF and `.connect` joins nodes of this net: the answer reads the DSPF nets first and then joins the `.connect` nodes (not probed)",
                    self.def_display(def)
                ));
            }
        }
        out.extend(self.alter_connect_caveats(def, found.key, found.asked_key));
        out
    }

    /// The caveat of joined net `jn` (`found`, shown as `shown`) of `def`,
    /// whose statements are at `places`: its nodes, and what makes it
    /// ground or a `.global` net, joins ports, or names nodes that nothing
    /// else uses.
    fn joined_net_caveat(
        &self,
        found: &FoundNet<'_>,
        jn: &JoinedNet,
        def: DefId,
        shown: &str,
        places: &str,
    ) -> String {
        let d = &self.defs[def.idx()];
        let names = listed(jn.nodes.iter().map(|&s| format!("`{}`", self.syms.name(s))));
        let mut text = format!(
            "net `{shown}` joins {} nodes by `.connect` ({places}): {names}. HSPICE evaluates them as one node ({RULE}), so the pins of all of them are listed",
            jn.nodes.len()
        );
        if found.is_ground {
            text.push_str(". A name of ground makes the joined net ground, whichever side of `.connect` ground is on (not probed)");
        } else if found.is_global {
            text.push_str(&format!(
                ". The `.global` name `{shown}` makes the joined net that net at every level (not probed)"
            ));
        }
        if jn.conflict {
            text.push_str(". It holds two names that are one net at every level: HSPICE can join them at every level, and this answer joins them in this definition only (not probed)");
        }
        let ports = jn.nodes.iter().filter(|s| d.ports.contains(s)).count();
        if ports > 1 {
            text.push_str(&format!(
                ". It joins {ports} ports of `{}`, and the HSPICE manual says that HSPICE rejects such a definition (diagnostic `connect_ports`)",
                self.def_display(def)
            ));
        }
        let unused: Vec<String> = jn
            .nodes
            .iter()
            .filter(|&&s| !d.ports.contains(&s) && !self.has_pin(def, found, s))
            .map(|&s| format!("`{}`", self.syms.name(s)))
            .collect();
        if !unused.is_empty() {
            text.push_str(&format!(
                ". No element line and no port of `{}` uses {}",
                self.def_display(def),
                listed(unused.into_iter())
            ));
        }
        text
    }

    /// An element line of `def` has a pin on node `s`, among the pins of
    /// net `found`.
    fn has_pin(&self, def: DefId, found: &FoundNet<'_>, s: Sym) -> bool {
        let d = &self.defs[def.idx()];
        let k = self.net_key(s);
        found.pins.iter().any(|&(i, p)| {
            let e = &d.elements[i as usize];
            self.net_key(d.element_pins(e)[p as usize]) == k
        })
    }

    /// The caveat of the statements of joined net `jn` of `def` that are in
    /// an `.if` branch.
    fn joined_if_caveat(&self, def: DefId, jn: &JoinedNet) -> Option<String> {
        let connects = &self.defs[def.idx()].connects;
        let in_if: Vec<u32> = jn
            .stmts
            .iter()
            .copied()
            .filter(|&i| connects[i as usize].in_if)
            .collect();
        if in_if.is_empty() {
            return None;
        }
        Some(format!(
            "the `.connect` line at {} is in a branch of an `.if` block: the query layer reads every branch (diagnostic `if_block`), so the nodes are joined whatever the condition",
            self.stmt_places(def, &in_if)
        ))
    }

    /// The caveats of the `.connect` statements of `.alter` blocks of `def`
    /// that name a node of net `key` (asked with the key `asked`).
    fn alter_connect_caveats(&self, def: DefId, key: u32, asked: u32) -> Vec<String> {
        let on_net = |c: &ConnectDef| {
            [c.node1, c.node2].iter().any(|&s| {
                let k = self.net_key(s);
                k == asked || self.joined_key(def, k) == key
            })
        };
        self.defs[def.idx()]
            .connects
            .iter()
            .filter(|c| on_net(c))
            .filter_map(|c| {
                let a = c.alter?;
                Some(format!(
                    "`.connect {} {}` of .alter #{a} at {} joins these nodes in the later runs: this answer describes the first run",
                    self.syms.name(c.node1),
                    self.syms.name(c.node2),
                    self.loc_string(c.loc)
                ))
            })
            .collect()
    }
}
