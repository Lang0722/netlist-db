//! The sentences that answers and diagnostics write about `.connect`: how
//! they cite its rule ([`RULE`], [`MANUAL`]), and the caveats of a net that
//! `.connect` statements join, as `net_info`
//! ([`Netlist::connect_net_caveats`]), `trace_net`
//! ([`Netlist::connect_trace_note`]) and `element_info`
//! ([`Netlist::connect_pins_caveat`]) give them. Each answer that depends
//! on `.connect` also gives the caveat of its
//! statements in `.if` branches ([`Netlist::connect_if_caveat`]) and of
//! those in `.alter` blocks (`Netlist::connect_alter_caveats`, with the
//! other caveats of the later runs in `crate::other_runs`). The rule
//! itself is in `crate::netkey` (module `connect`); the diagnostics of the
//! forms of a statement are written where they are found
//! (`crate::lower`, `crate::rejects`). Each sentence says where its rule
//! comes from: a deck that HSPICE ran, or the manual.

use crate::{
    Netlist,
    api::PinNet,
    model::{DefId, Element, ROOT},
    netkey::{ConnectedNet, DefNets},
    show::capped_list,
};

/// The rule of the kept node, as the caveats of the answers cite it.
pub(crate) const RULE: &str = "HSPICE keeps the first node of the first `.connect` statement of the net, measured: decks of `scripts/hspice_kit/connect`";

/// How a diagnostic of the form of a `.connect` statement says that its
/// rule is the manual's.
pub(crate) const MANUAL: &str = "the rule is the HSPICE manual's, not probed";

/// The most names or lines that one caveat lists.
const MAX_LISTED: usize = 20;

/// A net of a definition as `net_info` answers it, for its caveats.
pub(crate) struct AskedNet<'a> {
    /// The name asked, and its key (before `.connect`).
    pub(crate) asked: &'a str,
    pub(crate) asked_key: u32,
    /// The name and the key of the answer.
    pub(crate) shown: &'a str,
    pub(crate) key: u32,
    /// The answer is a DSPF net (its `*|NET` block names it).
    pub(crate) in_block: bool,
    /// The scope has a DSPF for this net (included in the definition, or
    /// a `*|NET` block of a `.option sim_dspf` file).
    pub(crate) dspf: bool,
    /// The pins of the answer.
    pub(crate) pins: &'a [(u32, u32)],
}

impl Netlist {
    /// The places of the statements `stmts` of `def`, listed.
    fn stmt_places(&self, def: DefId, stmts: &[u32]) -> String {
        let connects = &self.defs[def.idx()].connects;
        capped_list(
            stmts
                .iter()
                .map(|&i| self.loc_string(connects[i as usize].loc)),
            MAX_LISTED,
        )
    }

    /// The caveats of net `asked` of the definition of `nets` that come
    /// from the `.connect` nets `connected` that it holds (the `.alter`
    /// ones are not here: see `Netlist::connect_alter_caveats`).
    pub(crate) fn connect_net_caveats(
        &self,
        nets: &DefNets<'_>,
        asked: &AskedNet<'_>,
        connected: &[&ConnectedNet],
    ) -> Vec<String> {
        let def = nets.def();
        let mut out = Vec::new();
        for &cn in connected {
            let places = self.stmt_places(def, cn.stmts());
            if !asked.in_block && asked.asked_key != asked.key {
                let kept = if nets.is_ground(asked.key) {
                    "ground".to_owned()
                } else {
                    format!("`{}`", asked.shown)
                };
                out.push(format!(
                    "`{}` is joined to {kept} by `.connect` ({places}): HSPICE evaluates the joined nodes as one node, {kept} ({RULE}). This answer is for that net",
                    asked.asked
                ));
            }
            out.push(self.connected_net_caveat(nets, asked, cn, &places));
            out.extend(self.connect_if_caveat(def, cn));
            if asked.dspf {
                out.push(format!(
                    "`{}` has a DSPF and `.connect` joins nodes of this net: the answer reads the DSPF nets first and then joins the `.connect` nodes (not probed)",
                    self.def_display(def)
                ));
            }
        }
        out
    }

    /// The caveat of joined net `cn` of the answer `asked`, whose
    /// statements are at `places`: its nodes, and what makes it ground or
    /// a `.global` net, the `.global` names that it replaces in its
    /// definition, the ports that it joins, or the nodes that nothing
    /// else uses.
    fn connected_net_caveat(
        &self,
        nets: &DefNets<'_>,
        asked: &AskedNet<'_>,
        cn: &ConnectedNet,
        places: &str,
    ) -> String {
        let def = nets.def();
        let d = &self.defs[def.idx()];
        let shown = asked.shown;
        let names = capped_list(
            cn.nodes()
                .iter()
                .map(|&s| format!("`{}`", self.syms.name(s))),
            MAX_LISTED,
        );
        let mut text = format!(
            "net `{shown}` joins {} nodes by `.connect` ({places}): {names}. HSPICE evaluates them as one node ({RULE}), so the pins of all of them are listed",
            cn.nodes().len()
        );
        if nets.is_ground(asked.key) {
            text.push_str(". A name of ground makes the joined net ground, whichever side of `.connect` ground is on (not probed)");
        } else if nets.is_global(asked.key) {
            text.push_str(&format!(
                ". The kept name `{shown}` is a `.global` name, so the joined net is that `.global` net (deck `connect3_global_first`)"
            ));
        }
        // in a subckt, a `.global` name that the net replaces (at the top
        // level the `.global` net is the net of the top level)
        let replaced: Vec<String> = cn
            .nodes()
            .iter()
            .filter(|&&s| {
                let k = self.net_key(s);
                def != ROOT && k != asked.key && self.is_global_key(k)
            })
            .map(|&s| format!("`{}`", self.syms.name(s)))
            .collect();
        if !replaced.is_empty() && !nets.is_ground(asked.key) {
            text.push_str(&format!(
                ". The `.global` name {} is this net in `{}` only: the `.global` net of the other levels does not change (decks `connect2_global_used`, `connect2_two_globals_used`)",
                capped_list(replaced.into_iter(), MAX_LISTED),
                self.def_display(def)
            ));
        }
        let ports = cn.nodes().iter().filter(|s| d.ports.contains(s)).count();
        if ports > 1 {
            text.push_str(&format!(
                ". It joins {ports} ports of `{}`, and the HSPICE manual says that HSPICE rejects such a definition (diagnostic `connect_ports`)",
                self.def_display(def)
            ));
        }
        let has_pin = |s| {
            let k = self.net_key(s);
            asked.pins.iter().any(|&(i, p)| {
                let e = &d.elements[i as usize];
                self.net_key(d.element_pins(e)[p as usize]) == k
            })
        };
        let unused: Vec<String> = cn
            .nodes()
            .iter()
            .filter(|&&s| !d.ports.contains(&s) && !has_pin(s))
            .map(|&s| format!("`{}`", self.syms.name(s)))
            .collect();
        if !unused.is_empty() {
            text.push_str(&format!(
                ". No element line and no port of `{}` uses {}",
                self.def_display(def),
                capped_list(unused.into_iter(), MAX_LISTED)
            ));
        }
        text
    }

    /// The caveat of the statements of joined net `cn` of `def` that are in
    /// an `.if` branch.
    pub(crate) fn connect_if_caveat(&self, def: DefId, cn: &ConnectedNet) -> Option<String> {
        let connects = &self.defs[def.idx()].connects;
        let in_if: Vec<u32> = cn
            .stmts()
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

    /// The note of a trace that reaches joined net `cn` (named `name`) of
    /// the instance `path`: the trace goes on from all its nodes (the first
    /// [`MAX_LISTED`] named).
    pub(crate) fn connect_trace_note(&self, cn: &ConnectedNet, name: &str, path: &str) -> String {
        let nodes = cn.nodes().iter().map(|&s| self.syms.name(s).to_owned());
        format!(
            "`{name}` in `{path}` joins the nodes {} by `.connect`: HSPICE evaluates them as one node ({RULE}), so the trace goes on from all of them",
            capped_list(nodes, MAX_LISTED)
        )
    }

    /// The caveat of the pins `pins` of element `e` whose nodes `.connect`
    /// joins to a node that HSPICE keeps (their `joined_net`).
    pub(crate) fn connect_pins_caveat(&self, e: &Element, pins: &[PinNet]) -> Option<String> {
        let moved: Vec<String> = pins
            .iter()
            .filter_map(|p| {
                let to = p.joined_net.as_deref()?;
                Some(format!("{} on `{}` is on `{to}`", p.role, p.net))
            })
            .collect();
        if moved.is_empty() {
            return None;
        }
        Some(format!(
            "`.connect` joins nodes of `{}` to other nodes, so HSPICE evaluates them as the nodes it keeps: {} ({RULE}). `net` is the node as written; `joined_net` is the node that HSPICE keeps, and `net_info` gives one net for either name",
            self.syms.name(e.name),
            moved.join(", ")
        ))
    }
}
