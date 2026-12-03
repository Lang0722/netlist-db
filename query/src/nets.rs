//! Connectivity: the pins on a net in one scope ([`Netlist::net_info`]),
//! and where a net goes through ports ([`Netlist::trace_net`], in
//! [`trace`]).
//!
//! A net is a name in the definition of its scope. Ground (`0`, `gnd`,
//! `gnd!`, `ground`, any letter case: golden `ground_alias`) and the
//! `.global` names (golden `global_net`) are one net at every level, so a
//! trace does not follow them through ports. The nodes that the `.connect`
//! statements of a definition join are one net, named by the node that
//! HSPICE keeps: the nets of a definition are read through its
//! [`crate::netkey::DefNets`], and with an included DSPF through
//! `Netlist::logical_net` ([`crate::dspf`]); the caveats that say so are
//! in [`crate::connect_notes`]. An `X` line binds along the
//! instance path (see [`crate::paths`]), so its port names come from that
//! binding. Nothing is expanded: a definition gets its net index on its
//! first query (see [`crate::netkey`]), and a trace visits only the
//! instances it reaches, up to its depth and `MAX_HOPS` steps (module
//! `trace`).

mod trace;

use crate::{
    Netlist,
    api::{Conn, MAX_LIMIT, NetInfo, NetView, Page, Paged, QueryError, page},
    connect_notes::AskedNet,
    dspf::{IncludedDspf, LogicalNet, NodeFacts, ParasiticPin, ScopeLevel},
    intern::Sym,
    model::{Def, DefId, ElemIdx, ElemKind, PinRole, pin_role},
    names::suggest,
    netkey::{ConnectedNet, DefNets, GROUND_KEY},
    paths::{BindScope, Capped, InstanceScope, ScopeUse, instance_scope},
    show::plural,
};
use std::borrow::Cow;

/// An instance whose nets are read: on the chain of the start scope, or
/// reached by a trace.
#[derive(Debug, Clone)]
struct NetScope {
    scope: BindScope,
    /// Its instance path, lowercase (`""`: the root).
    path: String,
    /// Its place in the chain of the start scope (see [`Netlist::chain`]):
    /// the trace goes up only from there.
    up: Option<usize>,
}

/// One instance of the chain from the root to a scope.
struct ChainLevel {
    at: NetScope,
    /// The `X` line that makes it: (the definition of the parent, its
    /// line). `None` for the root.
    xline: Option<(DefId, ElemIdx)>,
}

/// The chain of instances from the root to a scope, and the caveats of its
/// path.
struct Chain {
    levels: Vec<ChainLevel>,
    caveats: Vec<String>,
    /// The scope is a level that an included DSPF flattens: the start of
    /// its net names in the instance at the end (see
    /// [`InstanceScope::flat_prefix`]).
    flat_prefix: Option<String>,
}

impl Chain {
    /// The scope at the end of the chain.
    fn end(&self) -> &NetScope {
        &self.levels.last().expect("the chain has the root").at
    }

    /// Net `asked` of the scope as named in the instance at the end.
    fn local<'a>(&self, asked: &'a str) -> Cow<'a, str> {
        match &self.flat_prefix {
            Some(p) => Cow::Owned(format!("{p}{asked}")),
            None => Cow::Borrowed(asked),
        }
    }

    /// The instances of the chain, for the DSPF lookup above a level.
    fn scope_levels(&self) -> Vec<ScopeLevel<'_>> {
        self.levels
            .iter()
            .map(|l| ScopeLevel {
                path: &l.at.path,
                def: l.at.scope.def,
                xline: l.xline,
            })
            .collect()
    }
}

/// Why [`Netlist::net_at`] has no answer.
enum NetMiss {
    /// The scope has no net of that name (the error gives close names).
    NoSuchNet(QueryError),
    /// Any other error: the scope path, the net name, the page.
    Other(QueryError),
}

impl NetMiss {
    fn into_error(self) -> QueryError {
        match self {
            NetMiss::NoSuchNet(e) | NetMiss::Other(e) => e,
        }
    }
}

impl From<QueryError> for NetMiss {
    fn from(e: QueryError) -> Self {
        NetMiss::Other(e)
    }
}

/// The answer of [`Netlist::net_at`], with what a trace starts from.
struct NetAnswer {
    info: NetInfo,
    /// The net key of the answer (the logical net in the logical view).
    key: u32,
    /// The chain of the scope of the answer; its caveats are also in
    /// `info.caveats`.
    chain: Chain,
}

/// The answer of [`Netlist::full_name`].
struct FullNameAnswer {
    answer: NetAnswer,
    /// The caveats that the reading of the name added (also first in
    /// `answer.info.caveats`).
    notes: Vec<String>,
}

/// A net found in a definition (see [`Netlist::find_net`]).
struct FoundNet<'a> {
    /// The key of the net as asked.
    asked_key: u32,
    /// The key of the answer: in the logical view, the logical net.
    key: u32,
    /// The DSPF `*|NET` block of the answer, and its index there (the
    /// first one in the file, see `Netlist::logical_net`).
    block: Option<(&'a IncludedDspf, u32)>,
    /// The other blocks of the answer, which `.connect` joins to it.
    more_blocks: Vec<u32>,
    pins: Cow<'a, [(u32, u32)]>,
    /// The pins of parasitic lines (physical view), in line order.
    parasitic: Vec<ParasiticPin>,
    /// The spelling of a node that only parasitic lines name.
    spelled: Option<String>,
    is_ground: bool,
    is_global: bool,
    is_port: bool,
    /// A node that only parasitic R and C touch (logical view).
    only_parasitic: bool,
    /// The nets that `.connect` statements join in it.
    connected: Vec<&'a ConnectedNet>,
}

impl FoundNet<'_> {
    /// It names a net of the definition: a net with pins (also only of
    /// parasitic lines), a port, a name that is one net at every level,
    /// a DSPF net, or nodes that `.connect` joins.
    fn is_a_net(&self) -> bool {
        !self.pins.is_empty()
            || !self.parasitic.is_empty()
            || self.only_parasitic
            || self.is_port
            || self.is_global
            || self.is_ground
            || self.block.is_some()
            || !self.connected.is_empty()
    }
}

/// The net of a node in a view, with its pins and what the parasitic
/// lines say of the node (see [`Netlist::find_net`]).
struct ViewNet<'a> {
    net: LogicalNet<'a>,
    pins: Cow<'a, [(u32, u32)]>,
    facts: NodeFacts,
}

/// A pin of the physical view: of an element of the model (its index and
/// the pin), or of a parasitic line (its index in `FoundNet::parasitic`).
enum Merged {
    Device { elem: u32, pin: u32 },
    Parasitic(usize),
}

/// What makes an answer `connectivity_incomplete`: elements of types that
/// the parser does not read, and element lines that a load error skipped.
struct NetIncomplete {
    /// The names, at most [`MAX_LIMIT`].
    due_to: Vec<String>,
    caveats: Vec<String>,
    any: bool,
}

/// The notes of the pin roles of an answer: `X` lines with no port names.
struct PinNotes {
    /// No visible definition.
    unbound: Capped,
    /// A node count that is not the port count.
    mismatch: Capped,
}

impl PinNotes {
    fn new() -> Self {
        PinNotes {
            unbound: Capped::new("`X` line"),
            mismatch: Capped::new("`X` line"),
        }
    }

    fn done(self) -> impl Iterator<Item = String> {
        self.unbound.done().into_iter().chain(self.mismatch.done())
    }
}

impl Netlist {
    /// The pins on `nodes` (keys before `.connect`) of the definition of
    /// `nets`, in line order. In a definition with an included DSPF,
    /// without its parasitic R and C unless `physical`. A node that
    /// `.connect` joins gives the pins of its joined net.
    fn pins_on<'a>(
        &'a self,
        nets: &DefNets<'a>,
        nodes: &[u32],
        physical: bool,
    ) -> Cow<'a, [(u32, u32)]> {
        let filter = !physical && self.included_dspf(nets.def()).is_some();
        if let [one] = nodes
            && !filter
        {
            return Cow::Borrowed(nets.pins(nets.joined(*one)));
        }
        let mut keys: Vec<u32> = nodes.iter().map(|&k| nets.joined(k)).collect();
        if nets.has_connect() {
            // two nodes of a DSPF net can be in one joined net
            keys.sort_unstable();
            keys.dedup();
        }
        let mut out: Vec<(u32, u32)> = keys.iter().flat_map(|&n| nets.pins(n)).copied().collect();
        out.sort_unstable();
        Cow::Owned(out)
    }

    /// The pins of the logical net of the node with key `key` (see
    /// `Netlist::logical_net`).
    fn logical_pins<'a>(&'a self, nets: &DefNets<'a>, key: u32) -> Cow<'a, [(u32, u32)]> {
        self.pins_on(nets, self.logical_net(nets, key).nodes(), false)
    }

    /// The chain of instances from the root to the instance that
    /// `scope_path` names, and the caveats of the path (see
    /// [`instance_scope`]).
    fn chain(&self, scope_path: &str) -> Result<Chain, QueryError> {
        let InstanceScope {
            walk,
            caveats,
            flat_prefix,
        } = instance_scope(self, scope_path, ScopeUse::Nets)
            .map_err(|e| self.dspf_walk_error(scope_path, e))?;
        let Some(w) = walk else {
            // a bare netlist: the top level
            let at = NetScope {
                scope: BindScope::top_level(),
                path: String::new(),
                up: Some(0),
            };
            return Ok(Chain {
                levels: vec![ChainLevel { at, xline: None }],
                caveats,
                flat_prefix,
            });
        };
        let levels = w
            .instances()
            .enumerate()
            .map(|(j, level)| ChainLevel {
                at: NetScope {
                    scope: level.scope.clone(),
                    path: w.path[..level.name_len].to_owned(),
                    up: Some(j),
                },
                xline: level.xline,
            })
            .collect();
        Ok(Chain {
            levels,
            caveats,
            flat_prefix,
        })
    }

    /// Whether an `X` line name holds a `.` (cached).
    fn dotted_instances(&self) -> bool {
        *self.dotted_instances.get_or_init(|| {
            self.defs.iter().any(|d| {
                d.elements
                    .iter()
                    .any(|e| e.kind == ElemKind::Instance && self.syms.name(e.name).contains('.'))
            })
        })
    }

    /// The role of pin `k` of element `i` of `d`, whose `X` lines bind in
    /// `scope`. An `X` line with no visible definition, or with a node count
    /// that is not the port count, has no port names: `n1`, `n2`, … and a
    /// note in `notes`.
    fn pin_role_in(
        &self,
        d: &Def,
        scope: &BindScope,
        i: usize,
        k: usize,
        notes: &mut PinNotes,
    ) -> String {
        let e = &d.elements[i];
        let p = match pin_role(e.kind, k) {
            PinRole::Fixed(n) => return n.to_owned(),
            PinRole::Extra(n) => return format!("e{n}"),
            PinRole::Node(n) => return format!("n{n}"),
            PinRole::Port(p) => p,
        };
        let x = self.syms.name(e.name);
        let Some(t) = e.callee.and_then(|c| scope.bind(self, c)) else {
            let callee = e.callee.map_or("", |c| self.syms.name(c));
            notes.unbound.add(|| {
                format!(
                    "`{x}` calls subckt `{callee}`, which has no visible definition on this path (diagnostic `unresolved_subckt`); its pins are listed as n1, n2, …"
                )
            });
            return format!("n{}", p + 1);
        };
        let ports = &self.defs[t.idx()].ports;
        let nodes = d.element_pins(e).len();
        if ports.len() == nodes {
            return self.syms.name(ports[p as usize]).to_owned();
        }
        notes.mismatch.add(|| {
            format!(
                "`{x}` has {nodes} nodes, but subckt `{}` has {} ports: HSPICE rejects the deck (diagnostic `port_count_mismatch`); its pins are listed as n1, n2, …",
                self.def_display(t),
                ports.len()
            )
        });
        format!("n{}", p + 1)
    }

    /// The names of the element lines of `def` that a load error skipped.
    fn skipped_in(&self, def: DefId) -> impl Iterator<Item = &str> {
        let at = self.skipped.partition_point(|s| s.def < def);
        self.skipped[at..]
            .iter()
            .take_while(move |s| s.def == def)
            .map(|s| s.name.as_str())
    }

    /// The elements of a type that the parser does not read among `pins`
    /// of `def`.
    fn unparsed_in(&self, def: DefId, pins: &[(u32, u32)]) -> Vec<ElemIdx> {
        let d = &self.defs[def.idx()];
        let mut out: Vec<ElemIdx> = pins
            .iter()
            .map(|&(i, _)| i as ElemIdx)
            .filter(|&i| matches!(d.elements[i].kind, ElemKind::Other(_)))
            .collect();
        // the pins of one element are next to each other
        out.dedup();
        out
    }

    /// The pins on net `net` (any letter case) in the instance `scope_path`
    /// (`""`: the root; in a bare netlist, the top level), with their roles:
    /// device pins by type, and the port names of the definition that each
    /// `X` line binds to on this path. Ground and the `.global` names are
    /// one net at every level: the list holds the pins in this scope only.
    /// An element of a type that the parser does not read makes the answer
    /// `connectivity_incomplete`.
    ///
    /// In a definition with an included DSPF, [`NetView::Logical`] answers
    /// for the logical net of the node (its `*|NET` block): the pins on all
    /// its nodes, without the parasitic R and C. [`NetView::Physical`] lists
    /// the pins on the nodes as written, with the parasitic R and C: all
    /// the nodes of a DSPF net, or one node. `parasitics` comes from the
    /// `*|NET` block of the net (included, or `.option sim_dspf` for this
    /// scope).
    ///
    /// `net` can also be an HSPICE full node name below the scope
    /// (`x1.xm1.n1`, see `Netlist::full_name`).
    pub fn net_info(
        &self,
        scope_path: &str,
        net: &str,
        view: NetView,
        page_req: &Page,
    ) -> Result<NetInfo, QueryError> {
        self.full_name(scope_path, net, view, page_req)
            .map(|a| a.answer.info)
    }

    /// [`Netlist::net_info`] for `net` in `scope_path`. When the scope has
    /// no net `net` and `net` holds a `.`, `net` is an HSPICE full node
    /// name below the scope (`x1.xm1.n1`): an instance path below
    /// `scope_path`, a `.`, and a net of that instance. A net name can hold
    /// a `.` too, so each `.` is tried, the last one first: HSPICE finds
    /// `x1.n.1` as net `n.1` of `x1` (golden `node_dotted_in_subckt`).
    /// HSPICE joins the nets that have one full name into one node (golden
    /// `node_dotted_collision`, `node_dotted_two_splits_a`), which the
    /// model does not do: a caveat names the other nets with the full name
    /// of the answer.
    fn full_name(
        &self,
        scope_path: &str,
        net: &str,
        view: NetView,
        page_req: &Page,
    ) -> Result<FullNameAnswer, QueryError> {
        let asked = net.trim();
        let (mut answer, local, mut notes) = match self.net_at(scope_path, asked, view, page_req) {
            Ok(answer) => {
                let local = answer.chain.local(asked).into_owned();
                (answer, local, Vec::new())
            }
            Err(NetMiss::Other(e)) => return Err(e),
            Err(NetMiss::NoSuchNet(err)) => {
                let (answer, local) = self
                    .below_scope(scope_path, asked, view, page_req)
                    .map_err(|first| first.unwrap_or(err))?;
                let note = format!(
                    "`{asked}` is read as an HSPICE full node name: net `{local}` of instance `{}`",
                    answer.info.scope
                );
                (answer, local, vec![note])
            }
        };
        notes.extend(self.full_name_collisions(&answer.info, &local));
        for (k, n) in notes.iter().enumerate() {
            answer.info.caveats.insert(k, n.clone());
        }
        Ok(FullNameAnswer { answer, notes })
    }

    /// `asked`, which is no net of `scope_path`, read as an instance path
    /// below the scope, a `.` and a net of that instance, at each `.` from
    /// the last one: the first reading that names a net, and the net as
    /// named in its instance. Else the error of the first reading (the
    /// name has a `.` and is no net of the scope, so the errors of the full
    /// name are the useful ones), `None` when there is no reading.
    fn below_scope(
        &self,
        scope_path: &str,
        asked: &str,
        view: NetView,
        page_req: &Page,
    ) -> Result<(NetAnswer, String), Option<QueryError>> {
        let scope = scope_path.trim();
        let mut first_err = None;
        for (p, _) in asked.rmatch_indices('.') {
            let (inst, local) = (asked[..p].trim(), asked[p + 1..].trim());
            if inst.is_empty() || local.is_empty() {
                continue;
            }
            let full = if scope.is_empty() || scope == "." {
                inst.to_owned()
            } else {
                format!("{scope}.{inst}")
            };
            match self.net_at(&full, local, view, page_req) {
                Ok(answer) => {
                    let local = answer.chain.local(local).into_owned();
                    return Ok((answer, local));
                }
                Err(e) => {
                    first_err.get_or_insert(e.into_error());
                }
            }
        }
        Err(first_err)
    }

    /// A caveat for each other net with the HSPICE full name of net
    /// `local` of the instance `info.scope` (`x1.n` is net `n` of `x1`,
    /// and also a top-level net written `x1.n`): HSPICE joins them into one
    /// node, so their pins are on this net too. Ground and the `.global`
    /// names are one net already.
    fn full_name_collisions(&self, info: &NetInfo, local: &str) -> Vec<String> {
        if info.is_ground || info.is_global {
            return Vec::new();
        }
        let local = local.to_ascii_lowercase();
        let full = if info.scope.is_empty() {
            local.clone()
        } else {
            format!("{}.{local}", info.scope)
        };
        if !full.contains('.') {
            return Vec::new();
        }
        let readings = std::iter::once(("", full.as_str())).chain(
            full.match_indices('.')
                .map(|(p, _)| (&full[..p], &full[p + 1..])),
        );
        let mut out = Vec::new();
        for (inst, net) in readings {
            if net.is_empty() || (inst == info.scope && net == local) {
                continue;
            }
            if self.has_net(inst, net) {
                let at = if inst.is_empty() {
                    "at the top level".to_owned()
                } else {
                    format!("of instance `{inst}`")
                };
                out.push(format!(
                    "`{full}` is also the full name of net `{net}` {at}: HSPICE joins the nets that have one full name into one node (golden `node_dotted_collision`, `node_dotted_two_splits_a`), so its pins are on this net too. This answer lists the pins of one of them: net_info(\"{inst}\", \"{net}\") lists the others"
                ));
            }
        }
        out
    }

    /// The instance `scope_path` has a net `net` (as written, logical
    /// view): [`Netlist::net_at`] has an answer.
    fn has_net(&self, scope_path: &str, net: &str) -> bool {
        !net.trim().is_empty()
            && self.chain(scope_path).is_ok_and(|chain| {
                self.find_net(
                    chain.end().scope.def,
                    &chain.local(net.trim()),
                    NetView::Logical,
                )
                .is_ok()
            })
    }

    /// [`Netlist::net_info`] for `net` as written in `scope_path`.
    fn net_at(
        &self,
        scope_path: &str,
        net: &str,
        view: NetView,
        page_req: &Page,
    ) -> Result<NetAnswer, NetMiss> {
        let asked = net.trim();
        if asked.is_empty() {
            return Err(QueryError::BadArgument("the net name is empty".to_owned()).into());
        }
        let chain = self.chain(scope_path)?;
        let local = chain.local(asked);
        let asked = local.as_ref();
        let here = chain.end();
        let def = here.scope.def;
        let found = self
            .find_net(def, asked, view)
            .map_err(NetMiss::NoSuchNet)?;
        let shown = self.shown_name(&found, def, asked);
        let parasitics = self.net_parasitics(&here.path, def, found.key).or_else(|| {
            // no DSPF: no work
            (!self.dspf.is_empty())
                .then(|| self.parasitics_above(&chain.scope_levels(), found.key))
                .flatten()
        });
        let mut caveats = chain.caveats.clone();
        caveats.extend(self.net_caveats(&found, def, asked, &shown, view));
        caveats.extend(self.connect_caveats(&found, def, asked, &shown, parasitics.is_some()));
        let incomplete = self.incomplete(def, &found.pins);
        caveats.extend(incomplete.caveats);
        let mut notes = PinNotes::new();
        let connections = self.connections(def, &here.scope, &found, view, page_req, &mut notes)?;
        caveats.extend(notes.done());
        let info = NetInfo {
            scope: here.path.clone(),
            def: self.def_display(def),
            net: shown,
            is_port: found.is_port,
            is_global: found.is_global,
            is_ground: found.is_ground,
            connectivity_incomplete: incomplete.any,
            incomplete_due_to: incomplete.due_to,
            total: found.pins.len() + found.parasitic.len(),
            connections,
            parasitics,
            caveats,
        };
        Ok(NetAnswer {
            info,
            key: found.key,
            chain,
        })
    }

    /// Page `page_req` of the pins of net `found` of `def`, whose `X`
    /// lines bind in `scope`: the device pins, and in the physical view
    /// with their nodes, and the parasitic pins in line order. The notes
    /// of the pin roles go to `notes`.
    fn connections(
        &self,
        def: DefId,
        scope: &BindScope,
        found: &FoundNet<'_>,
        view: NetView,
        page_req: &Page,
        notes: &mut PinNotes,
    ) -> Result<Paged<Conn>, QueryError> {
        let d = &self.defs[def.idx()];
        let physical = view == NetView::Physical;
        let mut device = |i: u32, k: u32| {
            let e = &d.elements[i as usize];
            Conn {
                element: self.syms.name(e.name).to_owned(),
                kind: e.kind.name().to_owned(),
                pin_role: self.pin_role_in(d, scope, i as usize, k as usize, notes),
                callee: e.callee.map(|c| self.syms.name(c).to_owned()),
                node: physical.then(|| self.syms.name(d.element_pins(e)[k as usize]).to_owned()),
            }
        };
        if found.parasitic.is_empty() {
            return Ok(page(found.pins.iter(), page_req)?.map(|&(i, k)| device(i, k)));
        }
        let merged = self.merged_pins(def, &found.pins, &found.parasitic);
        Ok(page(merged.into_iter(), page_req)?.map(|p| match p {
            Merged::Device { elem, pin } => device(elem, pin),
            Merged::Parasitic(j) => {
                let p = &found.parasitic[j];
                Conn {
                    element: p.element.clone(),
                    kind: p.kind.name().to_owned(),
                    pin_role: (p.pin + 1).to_string(),
                    callee: None,
                    node: Some(p.node.clone()),
                }
            }
        }))
    }

    /// The device pins `pins` and the parasitic pins `parasitic` of
    /// definition `def` in line order (the order of its elements before
    /// the load left the parasitic lines out).
    fn merged_pins(
        &self,
        def: DefId,
        pins: &[(u32, u32)],
        parasitic: &[ParasiticPin],
    ) -> Vec<Merged> {
        let d = &self.defs[def.idx()];
        let file = self.included_dspf(def).map(|x| x.file_idx);
        // the line of each element in the DSPF (an element of another file
        // takes the line of the one before it)
        let mut pos = Vec::with_capacity(d.elements.len());
        let mut last = 0;
        for e in &d.elements {
            if Some(e.loc.file) == file {
                last = e.loc.line;
            }
            pos.push(last);
        }
        let mut out = Vec::with_capacity(pins.len() + parasitic.len());
        let mut dev = pins.iter().peekable();
        for (j, p) in parasitic.iter().enumerate() {
            while let Some(&&(i, k)) = dev.peek() {
                if pos[i as usize] > p.line {
                    break;
                }
                out.push(Merged::Device { elem: i, pin: k });
                dev.next();
            }
            out.push(Merged::Parasitic(j));
        }
        out.extend(dev.map(|&(i, k)| Merged::Device { elem: i, pin: k }));
        out
    }

    /// Net `asked` (not empty) of definition `def` in `view`, or the
    /// `NotFound` error with close names. In a definition with an included
    /// DSPF, a name that the model does not have can be a node of its
    /// parasitic lines, and the physical view lists the parasitic pins:
    /// both read the file again (see `crate::dspf`).
    fn find_net(&self, def: DefId, asked: &str, view: NetView) -> Result<FoundNet<'_>, QueryError> {
        let nets = self.def_nets(def);
        let asked_key = self.asked_key(asked);
        let ViewNet { net, pins, facts } = self.view_net(&nets, asked, asked_key, view)?;
        let parasitic = match view {
            NetView::Physical if self.included_dspf(def).is_some() => {
                self.parasitic_pins_of(&nets, &net, asked)?
            }
            _ => Vec::new(),
        };
        let found = FoundNet {
            asked_key,
            key: net.key,
            block: net.block,
            is_ground: nets.is_ground(net.key),
            is_global: nets.is_global(net.key),
            is_port: !self.ports_on_net(&nets, view, net.key).is_empty(),
            only_parasitic: pins.is_empty()
                && parasitic.is_empty()
                && (!nets.pins(asked_key).is_empty() || facts.touched),
            connected: net
                .connected
                .iter()
                .filter_map(|&k| nets.connected(k))
                .collect(),
            more_blocks: net.more_blocks,
            pins,
            parasitic,
            spelled: facts.spelled,
        };
        if found.is_a_net() {
            return Ok(found);
        }
        Err(self.no_such_net(&nets, asked, &facts.close))
    }

    /// The net of the node `asked` (with key `asked_key`) of the definition
    /// of `nets` in `view`, and its pins. In a definition with an included
    /// DSPF, a node with no pin (that no block holds, in the logical view)
    /// is looked for among the parasitic lines: in the logical view it is
    /// then on the net of the first block that holds it.
    fn view_net<'a>(
        &'a self,
        nets: &DefNets<'a>,
        asked: &str,
        asked_key: u32,
        view: NetView,
    ) -> Result<ViewNet<'a>, QueryError> {
        let physical = view == NetView::Physical;
        let net = match view {
            NetView::Physical => self.physical_net(nets, asked_key),
            NetView::Logical => self.logical_net(nets, asked_key),
        };
        let pins = self.pins_on(nets, net.nodes(), physical);
        let read_facts = pins.is_empty() && (net.block.is_none() || !physical);
        let Some(x) = self.included_dspf(nets.def()).filter(|_| read_facts) else {
            return Ok(ViewNet {
                net,
                pins,
                facts: NodeFacts::default(),
            });
        };
        let facts = self.node_facts(nets.def(), asked)?;
        if !physical
            && net.block.is_none()
            && let Some(i) = facts.block
        {
            let net = self.block_net(nets, x, i, net.key);
            let pins = self.pins_on(nets, net.nodes(), false);
            return Ok(ViewNet { net, pins, facts });
        }
        Ok(ViewNet { net, pins, facts })
    }

    /// The parasitic pins of `net` (the physical view of node `asked` of
    /// the definition of `nets`): on the nodes of its block, or on the
    /// node itself, and on the nodes that `.connect` joins to them.
    fn parasitic_pins_of(
        &self,
        nets: &DefNets<'_>,
        net: &LogicalNet<'_>,
        asked: &str,
    ) -> Result<Vec<ParasiticPin>, QueryError> {
        let mut nodes = match net.block {
            Some((x, i)) => x.block_nodes(i)?,
            None => std::iter::once(asked.to_ascii_lowercase().into()).collect(),
        };
        self.add_joined_nodes(nets, net, &mut nodes)?;
        self.parasitic_pins(nets.def(), &nodes)
    }

    /// The `NotFound` error of net `asked` of the definition of `nets`,
    /// with the close names of its nets, its ports and `close` (the close
    /// names of the parasitic lines).
    fn no_such_net(&self, nets: &DefNets<'_>, asked: &str, close: &[String]) -> QueryError {
        let def = nets.def();
        let keys = nets.keys();
        let names = keys
            .iter()
            .filter(|&&k| k != GROUND_KEY)
            .map(|&k| Sym(k))
            .chain(self.defs[def.idx()].ports.iter().copied())
            .map(|s| {
                let n = self.syms.name(s);
                (n, n.to_owned())
            })
            .chain(close.iter().map(|n| (n.as_str(), n.clone())))
            .filter(|(n, _)| !n.eq_ignore_ascii_case(asked));
        QueryError::NotFound {
            what: format!("net in `{}`", self.def_display(def)),
            name: asked.to_owned(),
            suggestions: suggest(asked, names),
        }
    }

    /// The name of net `found`, asked as `asked`: its DSPF block, ground as
    /// asked (`0` for a node that `.connect` joins to ground), the node that
    /// HSPICE keeps for a node that `.connect` replaces, else the deck's
    /// spelling.
    fn shown_name(&self, found: &FoundNet<'_>, def: DefId, asked: &str) -> String {
        if let Some((x, i)) = found.block {
            x.blocks.nets[i as usize].name.clone()
        } else if found.is_ground && found.asked_key == GROUND_KEY {
            asked.to_owned()
        } else if found.key != found.asked_key {
            self.def_nets(def).name(found.key).to_owned()
        } else {
            self.syms.get(asked).map_or_else(
                || found.spelled.clone().unwrap_or_else(|| asked.to_owned()),
                |s| self.syms.name(s).to_owned(),
            )
        }
    }

    /// The caveats of what net `found` of `def` is: ground or a `.global`
    /// name, a node of parasitics only, a port with such a name, a node of
    /// a DSPF net.
    fn net_caveats(
        &self,
        found: &FoundNet<'_>,
        def: DefId,
        asked: &str,
        shown: &str,
        view: NetView,
    ) -> Vec<String> {
        let mut caveats = Vec::new();
        if found.is_ground {
            caveats.push("ground (`0`, `gnd`, `gnd!`, `ground`) is one net at every level (golden `ground_alias`): these are its pins in this scope only".to_owned());
        } else if found.is_global {
            caveats.push(format!("`{shown}` is a `.global` net: the same net at every level (golden `global_net`); these are its pins in this scope only"));
        }
        if found.only_parasitic {
            caveats.push(format!("only parasitic R and C of a DSPF touch `{shown}`: the logical view lists no pin; the physical view lists them"));
        }
        if found.is_port && (found.is_global || found.is_ground) {
            caveats.push(format!("`{shown}` is a port of `{}` and a name that is one net at every level: the answer reads it as that net, not as the net that each `X` line connects to the port (this conflict was not probed in HSPICE)", self.def_display(def)));
        }
        if let Some((x, _)) = found.block
            && view == NetView::Logical
            && found.key != found.asked_key
        {
            caveats.push(format!(
                "`{asked}` is a node of the DSPF net `{shown}` (its `*|NET` block in `{}`): the answer is for that net; the physical view lists the pins of the node itself",
                x.blocks.file
            ));
        }
        caveats
    }

    /// The caveats of net `found` of `def` (asked as `asked`, shown as
    /// `shown`) that come from `.connect`: its joined nets, the DSPF blocks
    /// that they join, and the `.connect` statements of `.alter` blocks
    /// that name its nodes. `sim_dspf`: a `.option sim_dspf` file gives the
    /// net parasitics.
    fn connect_caveats(
        &self,
        found: &FoundNet<'_>,
        def: DefId,
        asked: &str,
        shown: &str,
        sim_dspf: bool,
    ) -> Vec<String> {
        if self.defs[def.idx()].connects.is_empty() {
            return Vec::new();
        }
        let nets = self.def_nets(def);
        let net = AskedNet {
            asked,
            asked_key: found.asked_key,
            shown,
            key: found.key,
            in_block: found.block.is_some(),
            dspf: sim_dspf || self.included_dspf(def).is_some(),
            pins: &found.pins,
        };
        let mut out = self.connect_net_caveats(&nets, &net, &found.connected);
        out.extend(self.joined_blocks_caveat(found.block, &found.more_blocks));
        out.extend(self.connect_alter_caveats(&nets, found.key, found.asked_key));
        out
    }

    /// The elements on `pins` of `def` of types that the parser does not
    /// read, and the lines of `def` that a load error skipped.
    fn incomplete(&self, def: DefId, pins: &[(u32, u32)]) -> NetIncomplete {
        let d = &self.defs[def.idx()];
        let unparsed = self.unparsed_in(def, pins);
        let mut due_to: Vec<String> = unparsed
            .iter()
            .take(MAX_LIMIT)
            .map(|&i| self.syms.name(d.elements[i].name).to_owned())
            .collect();
        let mut caveats = Vec::new();
        let skipped: Vec<&str> = self.skipped_in(def).collect();
        if !skipped.is_empty() {
            let n = skipped.len();
            caveats.push(format!(
                "{n} element line{} of this definition {} skipped by a load error (`diagnostics`): {} pins are not known, so {} can touch this net",
                plural(n, "", "s"),
                plural(n, "was", "were"),
                plural(n, "its", "their"),
                plural(n, "it", "they"),
            ));
            let room = MAX_LIMIT.saturating_sub(due_to.len());
            due_to.extend(skipped.iter().take(room).map(|s| (*s).to_owned()));
        }
        if unparsed.len() > MAX_LIMIT {
            caveats.push(format!(
                "{} elements of types that the parser does not read touch this net; `incomplete_due_to` lists {MAX_LIMIT}",
                unparsed.len()
            ));
        }
        NetIncomplete {
            due_to,
            caveats,
            any: !unparsed.is_empty() || !skipped.is_empty(),
        }
    }
}
