//! The checks of the hierarchy that make diagnostics, and the counts of
//! the lines on instance paths that make HSPICE reject the deck, for the
//! note of the expanded totals ([`Rejections`]).
//!
//! A line on an instance path from the root gets an Error, a line in a
//! definition that no instance path reaches a Warning (HSPICE checks such
//! lines only on instance paths). A stopped analysis does not know the
//! paths: an Error then.

use super::{
    Copies, Hier, LoadFacts, MAX_CYCLE_STEPS, MAX_CYCLES, NONE,
    build::{CycleLog, Searched, Unbound},
    diags::{
        Reach, UnresolvedSite, Va, builtin_model_type, cycle_diag, dup_elem_diag, m_diag,
        port_diag, unresolved_diag,
    },
};
use crate::{
    Netlist,
    api::Level,
    intern::Sym,
    model::{DefId, Diag, ROOT},
    names::FxMap,
    show::plural,
};
use std::collections::HashSet;

/// Adds the diagnostics of the checks of `hier` (what the search `s` of
/// `net` found) to `diags`, in their order (see `finish`), and fills
/// `hier.dup_elems`. `infinite`: a call cycle makes the copies of a node
/// infinite. Returns the counts for the note of the expanded totals.
pub(super) fn check(
    net: &Netlist,
    hier: &mut Hier,
    s: &mut Searched,
    facts: &LoadFacts,
    infinite: bool,
    diags: &mut Vec<Diag>,
) -> Rejections {
    cycle_diags(net, &s.cycles, s.n_reached, infinite, diags);
    let unbound = std::mem::take(&mut s.unbound);
    let unresolved = unresolved_diags(net, hier, unbound, &s.alone, diags);
    let ports = port_diags(net, hier, s, diags);
    let m = m_diags(net, hier, &s.defs.active, diags);
    let (dups, dup_elems) = dup_elem_diags(net, hier, &s.defs.active, diags);
    hier.dup_elems = dup_elems;
    // forms that HSPICE rejects and that parameter resolution finds only
    // when a query reaches them
    let names = facts.errors == 0 && facts.protected_regions == 0;
    let forms = crate::rejects::check(net, &s.defs.active, names, |id| on_path(hier, id), diags);
    Rejections {
        unresolved,
        ports,
        m,
        dups,
        forms: forms.forms,
        connect_ports: forms.connect_ports,
        connect_ground: forms.connect_ground,
        load_errors: facts.errors,
        protected: facts.protected_regions,
    }
}

/// An instance path from the root reaches definition `id`, or the analysis
/// stopped (then it does not know the paths).
fn on_path(hier: &Hier, id: DefId) -> bool {
    hier.too_large || hier.reached(id)
}

/// The diagnostics of the call cycles of `cycles` (`n_reached`: the nodes
/// before it are on instance paths from the root), and the note that there
/// can be more.
fn cycle_diags(
    net: &Netlist,
    cycles: &CycleLog,
    n_reached: u32,
    infinite: bool,
    diags: &mut Vec<Diag>,
) {
    // a cycle is on an instance path from the root when its first node is
    // (the copies are not computed when the analysis stopped)
    let on_path = |first: u32| first < n_reached;
    for c in &cycles.cycles {
        diags.push(cycle_diag(net, &c.steps, on_path(c.first)));
    }
    if !cycles.more {
        return;
    }
    let message = if cycles.cycles.len() >= MAX_CYCLES {
        format!("only the first {MAX_CYCLES} call cycles are reported: the deck can have more")
    } else {
        format!(
            "the search for call cycles stopped after {MAX_CYCLE_STEPS} steps: the deck can have more call cycles than the {} reported",
            cycles.cycles.len()
        )
    };
    diags.push(Diag {
        level: if infinite || cycles.cycles.iter().any(|c| on_path(c.first)) {
            Level::Error
        } else {
            Level::Warning
        },
        code: "subckt_cycle",
        message,
        loc: None,
    });
}

/// The counts of the `X` lines with no visible definition on some instance
/// path (with copies).
#[derive(Debug, Default)]
pub(super) struct Unresolved {
    /// HSPICE rejects the deck.
    rejected: usize,
    /// A `.prot` region can define the name.
    prot: usize,
    /// The name can be a Verilog-A module or a model of one.
    va: usize,
}

/// The diagnostics of the `X` lines of `unbound` with no visible definition
/// (`alone`: by definition, it was checked in its own context), one for
/// each line: on its instance paths only, for a definition that the root
/// reaches.
fn unresolved_diags(
    net: &Netlist,
    hier: &Hier,
    mut unbound: Vec<Unbound>,
    alone: &[bool],
    diags: &mut Vec<Diag>,
) -> Unresolved {
    unbound.retain(|u| hier.binding_node(u.node));
    let def_of = |u: &Unbound| hier.nodes[u.node as usize].def;
    unbound.sort_unstable_by_key(|u| (def_of(u), u.elem));
    let mut counts = Unresolved::default();
    let models = (!unbound.is_empty()).then(|| ModelTypes::new(net));
    for group in unbound.chunk_by(|a, b| def_of(a) == def_of(b) && a.elem == b.elem) {
        let def = def_of(&group[0]);
        let elem = group[0].elem;
        let missing = group.iter().fold(Copies::Count(0), |c, u| {
            c.add(hier.nodes[u.node as usize].copies)
        });
        let callee = net.defs[def.idx()].elements[elem as usize].callee;
        // a visible model card decides: a built-in type is never a
        // Verilog-A module, also with a `.hdl` line (`hier_model_callee`)
        let visible = models.as_ref().and_then(|m| m.visible(net, def, callee?));
        let va = match visible {
            Some(kind) if builtin_model_type(net.syms.name(kind)) => Va::No,
            Some(kind) => Va::Model(kind),
            None if net.hdl => Va::Hdl,
            None if net.protected => Va::Prot,
            None => Va::No,
        };
        if missing.count().is_some_and(|c| c > 0) {
            match va {
                Va::No => counts.rejected += 1,
                Va::Prot => counts.prot += 1,
                _ => counts.va += 1,
            }
        }
        let reach = if hier.reached(def) {
            Reach::Path { va }
        } else {
            Reach::Imagined {
                alone: alone[def.idx()],
            }
        };
        let site = UnresolvedSite {
            missing,
            total: hier.defs[def.idx()].copies,
            failing_contexts: group.len(),
            contexts: hier.binding_nodes(def).count(),
        };
        diags.push(unresolved_diag(net, def, elem, site, reach));
    }
    counts
}

/// The types of the `.model` cards of the first run, by (scope, name): an
/// `X` line can call a model of a Verilog-A module.
struct ModelTypes(FxMap<(DefId, Sym), Sym>);

impl ModelTypes {
    fn new(net: &Netlist) -> ModelTypes {
        let mut models: FxMap<(DefId, Sym), Sym> = FxMap::default();
        for (i, d) in net.defs.iter().enumerate() {
            for m in d.models.iter().filter(|m| m.alter.is_none()) {
                models.entry((DefId(i as u32), m.name)).or_insert(m.kind);
            }
        }
        ModelTypes(models)
    }

    /// The type of the `.model` card named `c` that is visible from
    /// definition `def` (in it, in a definition it is written inside, or
    /// at the top level).
    fn visible(&self, net: &Netlist, def: DefId, c: Sym) -> Option<Sym> {
        let mut at = Some(def);
        while let Some(d) = at {
            if let Some(&kind) = self.0.get(&(d, c)) {
                return Some(kind);
            }
            at = (d != ROOT).then(|| net.defs[d.idx()].parent.unwrap_or(ROOT));
        }
        None
    }
}

/// The diagnostics of the `X` lines whose node count is not the port count
/// of the definition they bind to: HSPICE rejects it on an instance path
/// (golden `hier_port_more`, `hier_port_fewer`), and runs a deck where no
/// instance path reaches it (`hier_port_unused`). One diagnostic per `X`
/// line, for the first such definition. Returns the count on instance
/// paths.
fn port_diags(net: &Netlist, hier: &Hier, s: &Searched, diags: &mut Vec<Diag>) -> usize {
    let mut bad = if hier.too_large {
        port_mismatches_unbound(net, s)
    } else {
        port_mismatches(net, hier)
    };
    bad.sort_unstable();
    bad.dedup_by_key(|b| (b.0, b.1));
    let mut rejected = 0;
    for (def, elem, t) in bad {
        let on_path = on_path(hier, def);
        rejected += usize::from(on_path);
        diags.push(port_diag(net, def, elem, t, on_path));
    }
    rejected
}

/// The (definition, `X` line, callee) of the `X` lines whose node count is
/// not the port count of the definition they bind to, in the binding nodes
/// of their definition.
fn port_mismatches(net: &Netlist, hier: &Hier) -> Vec<(DefId, u32, DefId)> {
    let mut bad = Vec::new();
    for (n, node) in hier.nodes.iter().enumerate() {
        if !hier.binding_node(n as u32) {
            continue;
        }
        let d = &net.defs[node.def.idx()];
        for e in &hier.edges[node.edges.range()] {
            if e.target == NONE {
                continue;
            }
            let t = hier.nodes[e.target as usize].def;
            let x = &d.elements[e.elem as usize];
            if d.element_pins(x).len() != net.defs[t.idx()].ports.len() {
                bad.push((node.def, e.elem, t));
            }
        }
    }
    bad
}

/// [`port_mismatches`] for a stopped analysis, which has no bindings: it
/// checks the `X` lines that bind the same way in every context, to a
/// definition nested in their own, or by a name that no lookup scope
/// nests.
fn port_mismatches_unbound(net: &Netlist, s: &Searched) -> Vec<(DefId, u32, DefId)> {
    let mut bad = Vec::new();
    for (i, d) in net.defs.iter().enumerate() {
        if !s.defs.active[i] {
            continue;
        }
        let id = DefId(i as u32);
        for &j in s.defs.x_lines.row(i) {
            let x = &d.elements[j as usize];
            let Some(c) = x.callee else { continue };
            let own = (id != ROOT)
                .then(|| net.def_index.get(&(id, c)).copied())
                .flatten();
            let t = match own {
                Some(t) => t,
                None if !s.nested_in.contains(c) => match net.def_index.get(&(ROOT, c)) {
                    Some(&t) => t,
                    None => continue,
                },
                None => continue,
            };
            if d.element_pins(x).len() != net.defs[t.idx()].ports.len() {
                bad.push((id, j, t));
            }
        }
    }
    bad
}

/// The diagnostics of the lines with `m` <= 0 (of the `active`
/// definitions): HSPICE rejects it on an instance path (golden
/// `hier_m_zero`, `hier_m_negative`, `elem_m_zero`, `elem_m_negative`), and
/// does not check it in a definition that no instance path reaches
/// (`elem_m_zero_unused`). Returns the count on instance paths.
fn m_diags(net: &Netlist, hier: &Hier, active: &[bool], diags: &mut Vec<Diag>) -> usize {
    let Some(m) = net.syms.get("m") else {
        return 0;
    };
    let mut rejected = 0;
    for (i, d) in net.defs.iter().enumerate() {
        if !active[i] {
            continue;
        }
        let id = DefId(i as u32);
        let on_path = on_path(hier, id);
        for e in d.elements.iter().filter(|e| e.alter.is_none()) {
            if let Some(text) = net.m_not_positive(d, e, m) {
                rejected += usize::from(on_path);
                diags.push(m_diag(net, id, e, &text, on_path));
            }
        }
    }
    rejected
}

/// The diagnostics of the element lines (of the `active` definitions) with
/// the name of an earlier line of their definition: HSPICE rejects it on
/// an instance path (golden `elem_dup_name`, `elem_dup_name_sub`,
/// `hier_dup_instance`, `hier_dup_instance_sub`), and does not check a
/// definition that no instance path reaches (`elem_dup_name_unused`,
/// `hier_dup_instance_unused`). Returns the count on instance paths, and
/// the (definition, name) of each such name.
fn dup_elem_diags(
    net: &Netlist,
    hier: &Hier,
    active: &[bool],
    diags: &mut Vec<Diag>,
) -> (usize, HashSet<(DefId, Sym)>) {
    let dups = repeated_names(net, active);
    let mut rejected = 0;
    let mut names = HashSet::new();
    // the first line of each such name, in each definition with one
    let mut first: FxMap<Sym, u32> = FxMap::default();
    for group in dups.chunk_by(|a, b| a.0 == b.0) {
        let id = group[0].0;
        let d = &net.defs[id.idx()];
        first.clear();
        for &(_, j) in group {
            first.insert(d.elements[j as usize].name, NONE);
        }
        for (j, e) in d.elements.iter().enumerate() {
            if e.alter.is_none()
                && let Some(f) = first.get_mut(&e.name)
                && *f == NONE
            {
                *f = j as u32;
            }
        }
        let on_path = on_path(hier, id);
        for &(_, j) in group {
            let e = &d.elements[j as usize];
            names.insert((id, e.name));
            rejected += usize::from(on_path && !d.has_if);
            let earlier = &d.elements[first[&e.name] as usize];
            diags.push(dup_elem_diag(net, id, e, earlier, on_path));
        }
    }
    (rejected, names)
}

/// The first-run element lines of the `active` definitions that have the
/// name of an earlier line of their definition, as (definition, line), in
/// order.
fn repeated_names(net: &Netlist, active: &[bool]) -> Vec<(DefId, u32)> {
    // by name, the last definition that has it
    let mut seen = vec![NONE; net.syms.len()];
    let mut dups: Vec<(DefId, u32)> = Vec::new();
    for (i, d) in net.defs.iter().enumerate() {
        if !active[i] {
            continue;
        }
        for (j, e) in d.elements.iter().enumerate() {
            if e.alter.is_some() {
                continue;
            }
            let s = &mut seen[e.name.0 as usize];
            if *s == i as u32 {
                dups.push((DefId(i as u32), j as u32));
            } else {
                *s = i as u32;
            }
        }
    }
    dups
}

/// The counts of the lines on instance paths that make HSPICE reject the
/// deck, and the facts of the load, for the note of the expanded totals.
#[derive(Debug, Default)]
pub(super) struct Rejections {
    unresolved: Unresolved,
    /// `X` lines whose node count is not the port count.
    ports: usize,
    /// Lines with `m` <= 0.
    m: usize,
    /// Lines with the name of an earlier line.
    dups: usize,
    /// Lines of the forms of [`crate::rejects`].
    forms: usize,
    /// `.connect` statements of two ports ([`crate::rejects`]).
    connect_ports: usize,
    /// `.connect` statements that replace ground ([`crate::rejects`]).
    connect_ground: usize,
    /// Error diagnostics of the load.
    load_errors: usize,
    /// `.prot` regions.
    protected: usize,
}

/// `s` for the plural of a count of `n`.
fn s(n: usize) -> &'static str {
    plural(n, "", "s")
}

impl Rejections {
    /// The note of the expanded totals: a lower bound, and caveats.
    pub(super) fn note(&self) -> Option<String> {
        let mut notes = self.unresolved_notes();
        self.rejected_line_caveats(&mut notes);
        self.load_caveats(&mut notes);
        (!notes.is_empty()).then(|| notes.join("; "))
    }

    /// The notes on the `X` lines with no visible definition: lower bounds,
    /// or lines counted as nothing.
    fn unresolved_notes(&self) -> Vec<String> {
        let mut notes = Vec::new();
        let Unresolved {
            rejected: unresolved,
            prot,
            va,
        } = self.unresolved;
        if unresolved > 0 {
            notes.push(format!(
                "lower bound: {unresolved} `X` line{} {} a subckt with no visible definition on some instance paths, and HSPICE rejects the deck (diagnostic `unresolved_subckt`); the instances they would make are not counted",
                s(unresolved),
                plural(unresolved, "calls", "call")
            ));
        }
        if prot > 0 {
            notes.push(format!(
                "lower bound: {prot} `X` line{} on instance paths {} a subckt with no visible definition, which a `.prot` region (not parsed) can define (golden `prot_subckt`: HSPICE runs the deck); the instances they make are not counted",
                s(prot),
                plural(prot, "calls", "call")
            ));
        }
        if va > 0 {
            notes.push(format!(
                "{va} `X` line{} on instance paths {} a name with no subckt definition, which can be a Verilog-A module (`.hdl`) or a model of one (diagnostic `unresolved_subckt`); {} counted neither as subckt instances nor as devices",
                s(va),
                plural(va, "calls", "call"),
                plural(va, "it is", "they are")
            ));
        }
        notes
    }

    /// The caveats on the lines that make HSPICE reject the deck and that
    /// the totals count, added to `notes`.
    fn rejected_line_caveats(&self, notes: &mut Vec<String>) {
        let ports = self.ports;
        if ports > 0 {
            notes.push(format!(
                "caveat: {ports} `X` line{} on instance paths {} a node count that is not the port count of the subckt {}, and HSPICE rejects the deck (diagnostic `port_count_mismatch`); {} instances are counted",
                s(ports),
                plural(ports, "has", "have"),
                plural(ports, "it calls", "they call"),
                plural(ports, "its", "their")
            ));
        }
        let m = self.m;
        if m > 0 {
            notes.push(format!(
                "caveat: {m} element or `X` line{} on instance paths {} `m` <= 0, and HSPICE rejects the deck (diagnostic `m_not_positive`); they are counted",
                s(m),
                plural(m, "has", "have")
            ));
        }
        let dups = self.dups;
        if dups > 0 {
            notes.push(format!(
                "caveat: {dups} element or `X` line{} on instance paths {} the name of an earlier line of {} definition, and HSPICE rejects the deck (diagnostic `duplicate_element`); {} counted",
                s(dups),
                plural(dups, "has", "have"),
                plural(dups, "its", "their"),
                plural(dups, "it is", "they are")
            ));
        }
        let forms = self.forms;
        if forms > 0 {
            notes.push(format!(
                "caveat: {forms} line{} {} a form that HSPICE rejects (diagnostics `undefined_param`, `override_self`, `statistical_in_element`, `name_then_model`, `inductor_model_level`); the counts do not change",
                s(forms),
                plural(forms, "has", "have")
            ));
        }
        let connects = self.connect_ports;
        if connects > 0 {
            notes.push(format!(
                "caveat: {connects} `.connect` statement{} on instance paths {} two ports of {} subckt, which the HSPICE manual says that HSPICE rejects (diagnostic `connect_ports`, not probed); the counts do not change",
                s(connects),
                plural(connects, "joins", "join"),
                plural(connects, "its", "their")
            ));
        }
        let ground = self.connect_ground;
        if ground > 0 {
            notes.push(format!(
                "caveat: {ground} `.connect` statement{} on instance paths {} ground by another node, and HSPICE rejects the deck (diagnostic `connect_ground`); the counts do not change",
                s(ground),
                plural(ground, "replaces", "replace")
            ));
        }
    }

    /// The caveats on what the load did not read, added to `notes`.
    fn load_caveats(&self, notes: &mut Vec<String>) {
        let load_errors = self.load_errors;
        if load_errors > 0 {
            notes.push(format!(
                "caveat: the load gave {load_errors} error diagnostic{}; a statement that an error skipped is not counted",
                s(load_errors)
            ));
        }
        let protected = self.protected;
        if protected > 0 {
            notes.push(format!(
                "caveat: {protected} protected region{} (`.prot`, diagnostic `protected_region`) not parsed; the elements and instances inside are not counted",
                s(protected)
            ));
        }
    }
}

#[cfg(test)]
mod tests {
    use super::{Rejections, Unresolved};

    /// The note of the expanded totals, for one and for two of each count.
    #[test]
    fn rejections_note() {
        let one = Rejections {
            unresolved: Unresolved {
                rejected: 1,
                prot: 1,
                va: 1,
            },
            ports: 1,
            m: 1,
            dups: 1,
            forms: 1,
            connect_ports: 1,
            connect_ground: 1,
            load_errors: 1,
            protected: 1,
        };
        assert_eq!(
            one.note().unwrap(),
            "lower bound: 1 `X` line calls a subckt with no visible definition on some instance paths, and HSPICE rejects the deck (diagnostic `unresolved_subckt`); the instances they would make are not counted; lower bound: 1 `X` line on instance paths calls a subckt with no visible definition, which a `.prot` region (not parsed) can define (golden `prot_subckt`: HSPICE runs the deck); the instances they make are not counted; 1 `X` line on instance paths calls a name with no subckt definition, which can be a Verilog-A module (`.hdl`) or a model of one (diagnostic `unresolved_subckt`); it is counted neither as subckt instances nor as devices; caveat: 1 `X` line on instance paths has a node count that is not the port count of the subckt it calls, and HSPICE rejects the deck (diagnostic `port_count_mismatch`); its instances are counted; caveat: 1 element or `X` line on instance paths has `m` <= 0, and HSPICE rejects the deck (diagnostic `m_not_positive`); they are counted; caveat: 1 element or `X` line on instance paths has the name of an earlier line of its definition, and HSPICE rejects the deck (diagnostic `duplicate_element`); it is counted; caveat: 1 line has a form that HSPICE rejects (diagnostics `undefined_param`, `override_self`, `statistical_in_element`, `name_then_model`, `inductor_model_level`); the counts do not change; caveat: 1 `.connect` statement on instance paths joins two ports of its subckt, which the HSPICE manual says that HSPICE rejects (diagnostic `connect_ports`, not probed); the counts do not change; caveat: 1 `.connect` statement on instance paths replaces ground by another node, and HSPICE rejects the deck (diagnostic `connect_ground`); the counts do not change; caveat: the load gave 1 error diagnostic; a statement that an error skipped is not counted; caveat: 1 protected region (`.prot`, diagnostic `protected_region`) not parsed; the elements and instances inside are not counted"
        );
        let two = Rejections {
            unresolved: Unresolved {
                rejected: 2,
                prot: 2,
                va: 2,
            },
            ports: 2,
            m: 2,
            dups: 2,
            forms: 2,
            connect_ports: 2,
            connect_ground: 2,
            load_errors: 2,
            protected: 2,
        };
        assert_eq!(
            two.note().unwrap(),
            "lower bound: 2 `X` lines call a subckt with no visible definition on some instance paths, and HSPICE rejects the deck (diagnostic `unresolved_subckt`); the instances they would make are not counted; lower bound: 2 `X` lines on instance paths call a subckt with no visible definition, which a `.prot` region (not parsed) can define (golden `prot_subckt`: HSPICE runs the deck); the instances they make are not counted; 2 `X` lines on instance paths call a name with no subckt definition, which can be a Verilog-A module (`.hdl`) or a model of one (diagnostic `unresolved_subckt`); they are counted neither as subckt instances nor as devices; caveat: 2 `X` lines on instance paths have a node count that is not the port count of the subckt they call, and HSPICE rejects the deck (diagnostic `port_count_mismatch`); their instances are counted; caveat: 2 element or `X` lines on instance paths have `m` <= 0, and HSPICE rejects the deck (diagnostic `m_not_positive`); they are counted; caveat: 2 element or `X` lines on instance paths have the name of an earlier line of their definition, and HSPICE rejects the deck (diagnostic `duplicate_element`); they are counted; caveat: 2 lines have a form that HSPICE rejects (diagnostics `undefined_param`, `override_self`, `statistical_in_element`, `name_then_model`, `inductor_model_level`); the counts do not change; caveat: 2 `.connect` statements on instance paths join two ports of their subckt, which the HSPICE manual says that HSPICE rejects (diagnostic `connect_ports`, not probed); the counts do not change; caveat: 2 `.connect` statements on instance paths replace ground by another node, and HSPICE rejects the deck (diagnostic `connect_ground`); the counts do not change; caveat: the load gave 2 error diagnostics; a statement that an error skipped is not counted; caveat: 2 protected regions (`.prot`, diagnostic `protected_region`) not parsed; the elements and instances inside are not counted"
        );
        assert_eq!(Rejections::default().note(), None);
    }
}
