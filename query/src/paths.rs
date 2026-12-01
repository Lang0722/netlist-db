//! Instance paths (`x1.x2.m3`), found as HSPICE names the instances.
//!
//! An instance name can hold a `.` (`X0.AAA`), so a path is not split at
//! every `.`, and two instances can get one full name. HSPICE creates the
//! instances breadth-first: level by level, in a level by the order of the
//! parent instances, and in a parent by `X`-line order. The instance it
//! creates first gets the full name; HSPICE lists a later one as circuit
//! `.` (golden `hier_dotted_collision`, `hier_dotted_collision_deep`,
//! `hier_dotted_collision_order`, `hier_dotted_collision_order_rev`,
//! `hier_dotted_collision_xline_order`). The instances below the later one
//! still get full names from that name (`hier_dotted_collision_below`).
//! HSPICE finds an element by splitting its path at the last `.`: the first
//! instance created with the full name before it, then the element of that
//! name in it (golden `elem_dotted_name_collision`,
//! `elem_dotted_name_collision_rev`). So a device that only a later
//! instance with that full name holds is not found
//! (`hier_dotted_collision_hidden`). [`walk`] searches the instances whose
//! full names are prefixes of the path in creation order. Each `X` line on
//! the path binds to its definition along the path (see [`crate::hier`]).
//!
//! This module also gives the scope that an instance path names
//! ([`instance_scope`]) and the caveats of a walked path
//! ([`Netlist::path_caveats`]).

use crate::{
    Netlist,
    api::QueryError,
    hier::Copies,
    intern::Sym,
    model::{DefId, ElemIdx, ElemKind, ROOT, Root},
    names::suggest,
};
use std::collections::{HashMap, HashSet};
use std::sync::OnceLock;

/// No instance.
const NONE: u32 = u32::MAX;

/// The first-run elements of one definition by name (the first line of
/// each name), and the length of its longest element name. Built on the
/// first walk through the definition.
#[derive(Debug, Default)]
pub(crate) struct ElemNames {
    index: HashMap<Sym, u32>,
    longest: usize,
}

/// The scope that the `X` lines of one instance bind in: the definition of
/// the instance and its lookup context.
#[derive(Debug, Clone)]
pub(crate) struct BindScope {
    pub(crate) def: DefId,
    /// Its lookup context (see [`Ctxs`]).
    ctx: Vec<DefId>,
}

impl BindScope {
    /// The top level of a bare netlist.
    pub(crate) fn top_level() -> Self {
        BindScope {
            def: ROOT,
            ctx: Vec::new(),
        }
    }

    /// The definition that an `X` line calling `callee` in this instance
    /// binds to (see [`bind_in`]).
    pub(crate) fn bind(&self, net: &Netlist, callee: Sym) -> Option<DefId> {
        bind_in(net, self.def, &self.ctx, callee)
    }

    /// The scope of the instance of `t` that an `X` line of this instance
    /// makes.
    pub(crate) fn child(&self, net: &Netlist, t: DefId) -> BindScope {
        let ctx = if !net.hier.defs[t.idx()].hot {
            Vec::new()
        } else {
            ctx_below(net, self.def, &self.ctx).unwrap_or_else(|| self.ctx.clone())
        };
        BindScope { def: t, ctx }
    }
}

/// One instance on a walked path.
#[derive(Debug, Clone)]
pub(crate) struct PathLevel {
    pub(crate) scope: BindScope,
    /// The `X` line that makes it: the definition of the instance above it
    /// and the index of the line there. `None` for the root.
    pub(crate) xline: Option<(DefId, ElemIdx)>,
    /// The length of its full name in the path (0 for the root).
    pub(crate) name_len: usize,
}

impl PathLevel {
    pub(crate) fn def(&self) -> DefId {
        self.scope.def
    }
}

/// What a walked path ends at.
#[derive(Debug, Clone)]
pub(crate) enum PathEnd {
    /// The path is empty: it names the root.
    Root,
    /// Element `i` of the last level, which makes no instance: a device, or
    /// an `X` line with no visible definition.
    Element(ElemIdx),
    /// An `X` line of the last level that binds to a definition, and the
    /// instance it makes.
    Instance(PathLevel),
}

/// A walked instance path.
pub(crate) struct Walk {
    /// The instances on the path that hold its elements, the root first.
    pub(crate) levels: Vec<PathLevel>,
    pub(crate) end: PathEnd,
    /// The path, lowercase.
    pub(crate) path: String,
    /// Other instances or elements with a full name on the path.
    pub(crate) caveats: Vec<String>,
}

impl Walk {
    /// The element that the path names: the definition that holds it and
    /// its index there. `None` for the root.
    pub(crate) fn element(&self) -> Option<(DefId, ElemIdx)> {
        match &self.end {
            PathEnd::Root => None,
            PathEnd::Element(i) => Some((self.last_level().def(), *i)),
            PathEnd::Instance(end) => end.xline,
        }
    }

    /// The instance that the path names, when it ends at an `X` line with
    /// a visible definition.
    pub(crate) fn end_instance(&self) -> Option<&PathLevel> {
        match &self.end {
            PathEnd::Instance(end) => Some(end),
            _ => None,
        }
    }

    /// The definition that the element at the end binds to, when it is an
    /// `X` line with a visible definition.
    pub(crate) fn binding(&self) -> Option<DefId> {
        self.end_instance().map(PathLevel::def)
    }

    /// The instances on the path, the root first, and the one that the
    /// path names.
    pub(crate) fn instances(&self) -> impl Iterator<Item = &PathLevel> {
        self.levels.iter().chain(self.end_instance())
    }

    /// The elements of the path in order (the `X` lines, then the element
    /// at the end): the definition that holds each and its index there.
    pub(crate) fn elements(&self) -> impl Iterator<Item = (DefId, ElemIdx)> + '_ {
        self.lines_with_bindings().map(|(x, _)| x)
    }

    /// The elements of the path in order, each with the definition that it
    /// binds to (`None`: a device, or an `X` line with no visible
    /// definition).
    pub(crate) fn lines_with_bindings(
        &self,
    ) -> impl Iterator<Item = ((DefId, ElemIdx), Option<DefId>)> + '_ {
        let below = self.levels[1..]
            .iter()
            .map(|l| (l.xline.expect("below the root"), Some(l.def())));
        let last = match &self.end {
            PathEnd::Root => None,
            PathEnd::Element(i) => Some(((self.last_level().def(), *i), None)),
            PathEnd::Instance(end) => Some((end.xline.expect("an `X` line"), Some(end.def()))),
        };
        below.chain(last)
    }

    fn last_level(&self) -> &PathLevel {
        self.levels.last().expect("the root is on the path")
    }
}

/// What a path names when it names more than one element.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Want {
    /// An element (`element_info`, `resolve_element`): HSPICE's element
    /// rule first (the device of that name in the first instance with the
    /// full name before the last `.`), else the instance rule.
    Element,
    /// A scope: the instance rule (the `X` line of the first instance
    /// created with that full name), else a device.
    Instance,
}

/// The elements of instance path `path`: for each, the definition that
/// holds it and its index there. `""` or `"."` is the root (no elements).
#[cfg(test)]
pub(crate) fn split_path(net: &Netlist, path: &str) -> Result<Vec<(DefId, ElemIdx)>, QueryError> {
    walk(net, path, Want::Element).map(|w| w.elements().collect())
}

/// What a caller of [`instance_scope`] reads in the scope; it words the
/// errors.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum ScopeUse {
    /// Parameters (`resolve_param`).
    Params,
    /// Nets (`net_info`, `trace_net`).
    Nets,
}

/// The scope that an instance path names (see [`instance_scope`]).
pub(crate) struct InstanceScope {
    /// The walked path; `None` for the top level of a bare netlist.
    pub(crate) walk: Option<Walk>,
    /// The caveats of the path: those of the walk, then
    /// [`Netlist::path_caveats`].
    pub(crate) caveats: Vec<String>,
}

/// The instance that `scope_path` names (`""`: the root; in a bare
/// netlist, the top level), as a scope for `used`. A device, or an `X` line
/// with no visible definition, is not a scope.
pub(crate) fn instance_scope(
    net: &Netlist,
    scope_path: &str,
    used: ScopeUse,
) -> Result<InstanceScope, QueryError> {
    let p = scope_path.trim();
    if (p.is_empty() || p == ".") && net.root == Root::None {
        return Ok(InstanceScope {
            walk: None,
            caveats: Vec::new(),
        });
    }
    let mut w = walk(net, p, Want::Instance)?;
    if let Some((holder, i)) = w.element() {
        let e = &net.defs[holder.idx()].elements[i];
        if e.kind != ElemKind::Instance {
            let instead = match used {
                ScopeUse::Params => "resolve_element for its parameters",
                ScopeUse::Nets => "element_info for its nets",
            };
            return Err(QueryError::BadArgument(format!(
                "`{}` is a {}, not a subckt instance: give the path of the instance that holds it (or use {instead})",
                w.path,
                e.kind.name()
            )));
        }
        if w.binding().is_none() {
            let lacks = match used {
                ScopeUse::Params => "scope",
                ScopeUse::Nets => "nets",
            };
            return Err(QueryError::BadArgument(format!(
                "`{}` calls subckt `{}`, which has no visible definition on this path (diagnostic `unresolved_subckt`): it has no {lacks}",
                w.path,
                e.callee.map_or("", |c| net.syms.name(c))
            )));
        }
    }
    let mut caveats = std::mem::take(&mut w.caveats);
    caveats.extend(net.path_caveats(&w));
    Ok(InstanceScope {
        walk: Some(w),
        caveats,
    })
}

/// The lookup contexts of a search: the definitions above an instance that
/// are lookup scopes, nearest first, without those that change no lookup
/// (see [`canon`]). Context 0 is empty. Only a hot definition (one whose
/// `X` lines, or those below it, can call a nested name) keeps its context:
/// the others bind every `X` line at the top level.
struct Ctxs {
    list: Vec<Vec<DefId>>,
    ids: HashMap<Vec<DefId>, u32>,
    /// The scopes in all the contexts.
    cells: usize,
}

impl Ctxs {
    fn new() -> Self {
        Ctxs {
            list: vec![Vec::new()],
            ids: HashMap::new(),
            cells: 0,
        }
    }

    fn id(&mut self, ctx: Vec<DefId>) -> u32 {
        if ctx.is_empty() {
            return 0;
        }
        if let Some(&id) = self.ids.get(&ctx) {
            return id;
        }
        let id = self.list.len() as u32;
        self.cells += ctx.len();
        self.list.push(ctx.clone());
        self.ids.insert(ctx, id);
        id
    }
}

/// The lookup scopes `scopes` (nearest first) without those that change no
/// lookup: a scope is kept when it is the nearest one for a name that it
/// nests. A lookup takes the nearest scope that nests the name, so a scope
/// that is dropped is never taken, and two contexts that bind every name
/// the same way get one id. A context is at most as long as the number of
/// names that are nested somewhere, so a deep chain of scopes that nest the
/// same names has short contexts.
fn canon(net: &Netlist, scopes: impl Iterator<Item = DefId>) -> Vec<DefId> {
    let mut covered: HashSet<Sym> = HashSet::new();
    let mut out = Vec::new();
    for s in scopes {
        let mut new = false;
        for &c in &net.defs[s.idx()].nested {
            let name = net.defs[c.idx()].name;
            if net.def_index.contains_key(&(s, name)) {
                new |= covered.insert(name);
            }
        }
        if new {
            out.push(s);
        }
    }
    out
}

/// The definition that an `X` line calling `callee` in an instance of `def`
/// with lookup context `ctx` binds to: a nested definition of `def`, else of
/// the nearest scope of the context, else the top-level one. An instance of
/// a definition that is not hot binds at the top level.
fn bind_in(net: &Netlist, def: DefId, ctx: &[DefId], callee: Sym) -> Option<DefId> {
    let top = || net.def_index.get(&(ROOT, callee)).copied();
    if !net.hier.defs[def.idx()].hot {
        return top();
    }
    let own = (def != ROOT)
        .then(|| net.def_index.get(&(def, callee)))
        .flatten();
    own.or_else(|| ctx.iter().find_map(|&s| net.def_index.get(&(s, callee))))
        .copied()
        .or_else(top)
}

/// The lookup context that an instance of `def` with context `ctx` gives
/// to the instances of hot definitions that its `X` lines make: when `def`
/// is a lookup scope, `def` and then `ctx` (see [`canon`]); `None` when it
/// is not, and they get `ctx` itself.
fn ctx_below(net: &Netlist, def: DefId, ctx: &[DefId]) -> Option<Vec<DefId>> {
    net.hier.defs[def.idx()]
        .scoped
        .then(|| canon(net, std::iter::once(def).chain(ctx.iter().copied())))
}

/// The lookup context of the root `root`: a nested `top` sees the
/// definitions it is written inside, as if it were instantiated in an
/// instance of each, nearest first (golden/NOTES.md, "Choices not probed").
fn root_ctx(net: &Netlist, root: DefId) -> Vec<DefId> {
    if !net.hier.defs[root.idx()].hot {
        return Vec::new();
    }
    let mut parents = Vec::new();
    let mut at = net.defs[root.idx()].parent;
    while let Some(p) = at {
        if net.hier.defs[p.idx()].scoped {
            parents.push(p);
        }
        at = net.defs[p.idx()].parent;
    }
    canon(net, parents.into_iter())
}

impl Netlist {
    /// The name index of definition `def` (built on first use).
    fn elem_names(&self, def: DefId) -> &ElemNames {
        let all = self
            .elem_names
            .get_or_init(|| (0..self.defs.len()).map(|_| OnceLock::new()).collect());
        all[def.idx()].get_or_init(|| {
            let mut names = ElemNames::default();
            for (i, e) in self.defs[def.idx()].elements.iter().enumerate() {
                if e.alter.is_some() {
                    continue;
                }
                names.index.entry(e.name).or_insert(i as u32);
                names.longest = names.longest.max(self.syms.name(e.name).len());
            }
            names
        })
    }
}

/// The elements of definition `def` whose name is a prefix of `rest` that
/// ends at a `.` or at the end: (name length, index), in line order, the
/// first line of each name (HSPICE rejects two lines with one name,
/// diagnostic `duplicate_element`). Only the prefixes up to the longest
/// element name of `def` are looked up, in its name index.
fn candidates(net: &Netlist, def: DefId, rest: &str) -> Vec<(usize, ElemIdx)> {
    let names = net.elem_names(def);
    let bytes = rest.as_bytes();
    let scan = (names.longest + 1).min(bytes.len());
    let ends = (1..scan)
        .filter(|&k| bytes[k] == b'.')
        .chain((bytes.len() <= names.longest).then_some(bytes.len()));
    let mut out: Vec<(usize, ElemIdx)> = ends
        .filter_map(|end| {
            let s = net.syms.get(&rest[..end])?;
            names.index.get(&s).map(|&i| (end, i as ElemIdx))
        })
        .collect();
    out.sort_unstable_by_key(|c| c.1);
    out
}

/// The root of the instance paths.
fn path_root(net: &Netlist) -> Result<DefId, QueryError> {
    match net.root {
        Root::TopLevel => Ok(ROOT),
        Root::Subckt(id) => Ok(id),
        Root::None => Err(QueryError::BadArgument(
            "the deck has no top-level instances (a bare netlist), so instance paths have no root: load it with `top` set to a subckt name".to_owned(),
        )),
    }
}

/// Walks instance path `path` from the root.
///
/// The search goes through the instances whose full names are prefixes of
/// the path, in HSPICE's creation order (breadth-first, see the module
/// doc): at each one, the elements of its definition whose name is a prefix
/// of the rest of the path that ends at a `.` or at the end, in line order.
/// The first instance with a full name owns it. For an element,
/// [`Want::Element`] takes HSPICE's element rule: the device named by the
/// part after the last `.` in the first instance with the full name before
/// it (golden `elem_dotted_name_collision`). An instance path names the
/// first instance created with that full name (golden
/// `hier_dotted_collision_order`). The search keeps the later instances
/// with a full name, because the instances below them get full names too
/// (`hier_dotted_collision_below`). Two instances with one place in the
/// path, one definition and one lookup context have the same instances
/// below them, and the later one never creates an instance first, so only
/// the first is kept, and it counts for both. A definition that is not hot
/// has one context, so on a deck with no nested definitions the search has
/// at most one instance for each `.` of the path. When more than one
/// instance or element gets a full name on the path, the answer has a
/// caveat. With no element, the error comes from the first instance with
/// the longest full name.
pub(crate) fn walk(net: &Netlist, path: &str, want: Want) -> Result<Walk, QueryError> {
    let root = path_root(net)?;
    let full = path.trim();
    let mut ctxs = Ctxs::new();
    let root_ctx = ctxs.id(root_ctx(net, root));
    if full.is_empty() || full == "." {
        return Ok(Walk {
            levels: vec![PathLevel {
                scope: BindScope {
                    def: root,
                    ctx: ctxs.list[root_ctx as usize].clone(),
                },
                xline: None,
                name_len: 0,
            }],
            end: PathEnd::Root,
            path: String::new(),
            caveats: Vec::new(),
        });
    }
    if full.ends_with('.') {
        return Err(QueryError::BadArgument(format!(
            "the path `{full}` ends with `.`: name an element after it"
        )));
    }
    let mut search = Search::new(net, full, root, root_ctx, ctxs);
    search.expand()?;
    let pick = search.pick(want)?;
    let chain = search.chain(pick.found.inst);
    let caveats = search.caveats(&chain, &pick);
    Ok(search.into_walk(&chain, pick.found, caveats))
}

/// One instance of a [`Search`]: its full name is the path up to `pos`,
/// without the `.` there.
#[derive(Debug, Clone, Copy)]
struct Inst {
    def: DefId,
    /// The start of the rest of the path (0 for the root).
    pos: usize,
    /// Its lookup context (see [`Ctxs`]): 0 when `def` is not hot.
    ctx: u32,
    /// The instance above it ([`NONE`] for the root), and its `X` line in
    /// the definition of that instance.
    parent: u32,
    elem: ElemIdx,
}

/// An element that the whole path names: element `elem` of the definition
/// of instance `inst` of the search.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
struct Found {
    inst: u32,
    elem: ElemIdx,
}

/// A kept instance of the search, and an instance whose `X` line makes an
/// instance that it stands for.
#[derive(Debug, Clone, Copy)]
struct Made {
    kept: u32,
    by: u32,
}

/// Which rule picked the element of a path.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum PickedBy {
    /// HSPICE's element rule (golden `elem_dotted_name_collision`).
    ElementRule,
    /// The instance rule (golden `hier_dotted_collision_order`).
    InstanceRule,
    /// Neither: a device with a `.` in its name, whose instance does not
    /// have the full name before the last `.` of the path (not probed).
    DottedName,
}

/// The element that [`Search::pick`] takes, and why.
struct Pick {
    found: Found,
    by: PickedBy,
}

/// The search of [`walk`] through the instances whose full names are
/// prefixes of the path.
struct Search<'n> {
    net: &'n Netlist,
    /// The path, trimmed, as asked.
    full: &'n str,
    ctxs: Ctxs,
    /// In creation order.
    insts: Vec<Inst>,
    /// By place in the path: the first instance there.
    first: Vec<u32>,
    /// The instance kept for each (place, definition, context).
    kept: HashMap<(usize, DefId, u32), u32>,
    /// The instances that are not kept count through these (sorted by the
    /// place of the kept instance once the search is done).
    made: Vec<Made>,
    /// The elements that the whole path names, in creation order: `X`
    /// lines and devices.
    found_x: Vec<Found>,
    found_dev: Vec<Found>,
    /// The most instances and lookup scopes of the search.
    budget: usize,
}

impl<'n> Search<'n> {
    fn new(net: &'n Netlist, full: &'n str, root: DefId, root_ctx: u32, ctxs: Ctxs) -> Self {
        let mut first = vec![NONE; full.len() + 2];
        first[0] = 0;
        // as the hierarchy analysis: only a deck that also stops it can get
        // here
        let lines: usize = net.defs.iter().map(|d| d.elements.len()).sum();
        Search {
            net,
            full,
            ctxs,
            insts: vec![Inst {
                def: root,
                pos: 0,
                ctx: root_ctx,
                parent: NONE,
                elem: 0,
            }],
            first,
            kept: HashMap::new(),
            made: Vec::new(),
            found_x: Vec::new(),
            found_dev: Vec::new(),
            budget: 4 * (net.defs.len() + lines) + 4_000_000,
        }
    }

    /// The definition that an `X` line calling `callee` in instance `it`
    /// binds to.
    fn bind(&self, it: &Inst, callee: Sym) -> Option<DefId> {
        bind_in(self.net, it.def, &self.ctxs.list[it.ctx as usize], callee)
    }

    /// Visits the instances in creation order: at each, the elements whose
    /// names continue the path either end it (they are found) or are `X`
    /// lines that make the next instances.
    fn expand(&mut self) -> Result<(), QueryError> {
        let (net, full) = (self.net, self.full);
        let h = &net.hier.defs;
        let mut k = 0;
        while k < self.insts.len() {
            let it = self.insts[k];
            let elements = &net.defs[it.def.idx()].elements;
            // the context of the instances it makes, once
            let mut below: Option<u32> = None;
            for (n, i) in candidates(net, it.def, &full[it.pos..]) {
                let e = &elements[i];
                let end = it.pos + n;
                if end == full.len() {
                    let found = Found {
                        inst: k as u32,
                        elem: i,
                    };
                    if e.kind == ElemKind::Instance {
                        self.found_x.push(found);
                    } else {
                        self.found_dev.push(found);
                    }
                    continue;
                }
                if e.kind != ElemKind::Instance {
                    continue;
                }
                let Some(t) = e.callee.and_then(|c| self.bind(&it, c)) else {
                    continue;
                };
                let ctx = if h[t.idx()].hot {
                    *below.get_or_insert_with(|| {
                        match ctx_below(net, it.def, &self.ctxs.list[it.ctx as usize]) {
                            Some(ctx) => self.ctxs.id(ctx),
                            None => it.ctx,
                        }
                    })
                } else {
                    0
                };
                let kept = self.keep(end + 1, t, ctx, k as u32, i)?;
                self.made.push(Made { kept, by: k as u32 });
            }
            k += 1;
        }
        // for the multiplicities: a maker is at a lower place than the
        // instance it makes
        let insts = &self.insts;
        self.made
            .sort_unstable_by_key(|m| insts[m.kept as usize].pos);
        Ok(())
    }

    /// The instance kept for an instance of `t` with context `ctx` at place
    /// `pos`, made by `X` line `elem` of instance `parent`: a new one when
    /// none is kept there yet.
    fn keep(
        &mut self,
        pos: usize,
        t: DefId,
        ctx: u32,
        parent: u32,
        elem: ElemIdx,
    ) -> Result<u32, QueryError> {
        if let Some(&j) = self.kept.get(&(pos, t, ctx)) {
            return Ok(j);
        }
        let budget = self.budget;
        if self.insts.len() + self.ctxs.cells >= budget {
            return Err(QueryError::BadArgument(format!(
                "the path `{}` has too many readings: more than {budget} instances and lookup scopes have full names that are prefixes of it (instance names with a `.`, nested definitions used in very many combinations)",
                self.full
            )));
        }
        let j = self.insts.len() as u32;
        if self.first[pos] == NONE {
            self.first[pos] = j;
        }
        self.insts.push(Inst {
            def: t,
            pos,
            ctx,
            parent,
            elem,
        });
        self.kept.insert((pos, t, ctx), j);
        Ok(j)
    }

    /// By place in the path: the number of instances with that full name.
    /// The `X` lines that the whole path names make the instances at
    /// `full.len() + 1`.
    fn multiplicities(&self) -> Vec<u64> {
        // the number of instances each kept one stands for: the sum over
        // the instances that make it (`made` is sorted by place, and a
        // maker is at a lower place, so its number is known first)
        let mut mult = vec![0_u64; self.insts.len()];
        mult[0] = 1;
        for m in &self.made {
            mult[m.kept as usize] = mult[m.kept as usize].saturating_add(mult[m.by as usize]);
        }
        let end = self.full.len() + 1;
        let mut count = vec![0_u64; end + 1];
        for (j, it) in self.insts.iter().enumerate() {
            count[it.pos] = count[it.pos].saturating_add(mult[j]);
        }
        for f in &self.found_x {
            count[end] = count[end].saturating_add(mult[f.inst as usize]);
        }
        count
    }

    /// The place of the element part of the path: after its last `.` (0
    /// when it has none).
    fn element_place(&self) -> usize {
        self.full.rfind('.').map_or(0, |l| l + 1)
    }

    /// The element that the path names for `want`. HSPICE's element rule
    /// takes the first instance with the full name before the last `.` (the
    /// root when the path has none), then the device of that name in it.
    fn pick(&self, want: Want) -> Result<Pick, QueryError> {
        let owner = self.first[self.element_place()];
        let dev = self.found_dev.iter().copied().find(|f| f.inst == owner);
        let x = self.found_x.first().copied();
        let picked = match want {
            Want::Element => dev.or(x),
            Want::Instance => x.or(dev),
        };
        if let Some(found) = picked {
            let by = if Some(found) == dev {
                PickedBy::ElementRule
            } else {
                PickedBy::InstanceRule
            };
            return Ok(Pick { found, by });
        }
        self.dotted_device().map(|found| Pick {
            found,
            by: PickedBy::DottedName,
        })
    }

    /// The path names no device of the element rule and no `X` line: a
    /// device with a `.` in its name in the first instance with its full
    /// name, else the error.
    fn dotted_device(&self) -> Result<Found, QueryError> {
        let cpos = self.element_place();
        // a device that only a later instance with that full name holds
        let later = self
            .found_dev
            .iter()
            .copied()
            .find(|f| self.insts[f.inst as usize].pos == cpos);
        let own = self
            .found_dev
            .iter()
            .copied()
            .find(|f| self.first[self.insts[f.inst as usize].pos] == f.inst);
        match (later, own, self.found_dev.first()) {
            (None, Some(f), _) => Ok(f),
            (Some(f), _, _) | (None, None, Some(&f)) => Err(self.hidden(f)),
            (None, None, None) => Err(self.no_element()),
        }
    }

    /// The instances of the search from the root to instance `at`.
    fn chain(&self, at: u32) -> Vec<u32> {
        let mut chain = vec![at];
        while let Some(&k) = chain.last()
            && self.insts[k as usize].parent != NONE
        {
            chain.push(self.insts[k as usize].parent);
        }
        chain.reverse();
        chain
    }

    /// The caveats of the path whose instances are `chain`: a full name on
    /// the path that more than one instance gets, and a path that names
    /// more than one element.
    fn caveats(&self, chain: &[u32], pick: &Pick) -> Vec<String> {
        let full = self.full;
        let lower = full.to_ascii_lowercase();
        let f = pick.found;
        let e = &self.net.defs[self.insts[f.inst as usize].def.idx()].elements[f.elem];
        let mut caveats = Vec::new();
        let count = self.multiplicities();
        let mut places: Vec<usize> = chain[1..]
            .iter()
            .map(|&k| self.insts[k as usize].pos)
            .collect();
        if e.kind == ElemKind::Instance {
            places.push(full.len() + 1);
        }
        let shared: Vec<usize> = places.into_iter().filter(|&p| count[p] > 1).collect();
        if let Some(&pos) = shared.first() {
            let more = match shared.len() - 1 {
                0 => String::new(),
                1 => ", and 1 more full name on the path is shared".to_owned(),
                m => format!(", and {m} more full names on the path are shared"),
            };
            caveats.push(format!(
                "{} instances have the full name `{}` (instance names with a `.`){more}: HSPICE gives a full name to the instance it creates first, breadth-first, and lists the others as circuit `.` (golden `hier_dotted_collision_order`); this answer follows it",
                count[pos],
                &lower[..pos - 1]
            ));
        }
        let named = self.found_x.len() + self.found_dev.len();
        let cpos = self.element_place();
        match pick.by {
            PickedBy::DottedName => {
                let why = if self.first[cpos] == NONE {
                    format!("no instance has the full name `{}`", &lower[..cpos - 1])
                } else {
                    format!(
                        "the first instance with the full name `{}` has no `{}`",
                        &lower[..cpos - 1],
                        &lower[cpos..]
                    )
                };
                caveats.push(format!(
                    "HSPICE splits an element path at its last `.` (golden `elem_dotted_name_collision`), and {why}: this answer is a device with a `.` in its name. Not probed: HSPICE may not find it"
                ));
            }
            by if named > 1 => {
                let rule = if by == PickedBy::ElementRule {
                    "HSPICE splits an element path at its last `.` and takes the element of the first instance with the full name before it (golden `elem_dotted_name_collision`)"
                } else {
                    "an instance path names the instance created first (golden `hier_dotted_collision_order`)"
                };
                caveats.push(format!(
                    "`{lower}` names {named} elements (names with a `.`): {rule}; this answer follows it"
                ));
            }
            _ => {}
        }
        caveats
    }

    /// The walk of the path whose instances are `chain` and whose element
    /// is `found`.
    fn into_walk(self, chain: &[u32], found: Found, caveats: Vec<String>) -> Walk {
        let levels: Vec<PathLevel> = chain
            .iter()
            .map(|&k| {
                let x = &self.insts[k as usize];
                PathLevel {
                    scope: BindScope {
                        def: x.def,
                        ctx: self.ctxs.list[x.ctx as usize].clone(),
                    },
                    xline: (x.parent != NONE).then(|| (self.insts[x.parent as usize].def, x.elem)),
                    name_len: x.pos.saturating_sub(1),
                }
            })
            .collect();
        let it = &self.insts[found.inst as usize];
        let e = &self.net.defs[it.def.idx()].elements[found.elem];
        let binding = (e.kind == ElemKind::Instance)
            .then(|| e.callee.and_then(|c| self.bind(it, c)))
            .flatten();
        let end = match binding {
            Some(t) => PathEnd::Instance(PathLevel {
                scope: levels
                    .last()
                    .expect("the root is on the path")
                    .scope
                    .child(self.net, t),
                xline: Some((it.def, found.elem)),
                name_len: self.full.len(),
            }),
            None => PathEnd::Element(found.elem),
        };
        Walk {
            levels,
            end,
            path: self.full.to_ascii_lowercase(),
            caveats,
        }
    }

    /// The error of a path whose device `f` only a later instance with its
    /// full name holds: HSPICE gives the name to the first instance, which
    /// has no such element (golden `hier_dotted_collision_hidden`).
    fn hidden(&self, f: Found) -> QueryError {
        let net = self.net;
        let lower = self.full.to_ascii_lowercase();
        let it = &self.insts[f.inst as usize];
        let owner = &self.insts[self.first[it.pos] as usize];
        QueryError::BadArgument(format!(
            "`{}{}` is in a later instance with the full name `{}` (a `{}`): HSPICE gives that name to the instance it creates first (a `{}`), which has no such element (golden `hier_dotted_collision_hidden`)",
            &lower[..it.pos],
            net.syms
                .name(net.defs[it.def.idx()].elements[f.elem].name)
                .to_ascii_lowercase(),
            &lower[..it.pos - 1],
            net.def_display(it.def),
            net.def_display(owner.def)
        ))
    }

    /// The error of a path that names no element: the error of the first
    /// instance with the longest full name.
    fn no_element(&self) -> QueryError {
        let (net, full) = (self.net, self.full);
        let lower = full.to_ascii_lowercase();
        let shown = |it: &Inst, i: ElemIdx| {
            format!(
                "{}{}",
                &lower[..it.pos],
                net.syms
                    .name(net.defs[it.def.idx()].elements[i].name)
                    .to_ascii_lowercase()
            )
        };
        let first = &self.first;
        let pos = (0..first.len().min(full.len() + 1))
            .rev()
            .find(|&p| first[p] != NONE)
            .expect("the root is at place 0");
        let it = &self.insts[first[pos] as usize];
        let d = &net.defs[it.def.idx()];
        let cands = candidates(net, it.def, &full[pos..]);
        // the candidates do not end the path: `X` lines with no visible
        // definition, or devices
        let unbound = cands.iter().map(|c| c.1).find(|&i| {
            let e = &d.elements[i];
            e.kind == ElemKind::Instance && e.callee.and_then(|c| self.bind(it, c)).is_none()
        });
        let device = cands
            .iter()
            .map(|c| c.1)
            .find(|&i| d.elements[i].kind != ElemKind::Instance);
        if let Some(i) = unbound {
            let callee = d.elements[i].callee.map_or("", |c| net.syms.name(c));
            QueryError::BadArgument(format!(
                "`{}` calls subckt `{callee}`, which has no visible definition on this path (diagnostic `unresolved_subckt`): the path cannot go on below it",
                shown(it, i)
            ))
        } else if let Some(i) = device {
            QueryError::BadArgument(format!(
                "`{}` is a {}, not a subckt instance: the path cannot go on below it",
                shown(it, i),
                d.elements[i].kind.name()
            ))
        } else {
            let rest = &full[pos..];
            let segment = rest.split('.').next().unwrap_or(rest);
            let above = &lower[..pos];
            let names = d.elements.iter().filter(|e| e.alter.is_none()).map(|e| {
                let name = net.syms.name(e.name);
                (name, format!("{above}{}", name.to_ascii_lowercase()))
            });
            QueryError::NotFound {
                what: "element".to_owned(),
                name: full.to_owned(),
                suggestions: suggest(segment, names),
            }
        }
    }
}

impl Netlist {
    /// The caveats of an answer about the walked path `w` (beyond
    /// `w.caveats`): HSPICE rejects the deck because of an `X` line on the
    /// path or the element at its end (a node count that is not the port
    /// count, `m` <= 0 as written, a name of more than one line), a call
    /// cycle, or a duplicate definition on the path. One caveat for each
    /// kind, with the number of other lines or definitions of that kind.
    pub(crate) fn path_caveats(&self, w: &Walk) -> Vec<String> {
        [
            self.port_count_caveat(w),
            self.cycle_caveat(w),
            self.m_not_positive_caveat(w),
            self.dup_element_caveat(w),
            self.dup_subckt_caveat(w),
        ]
        .into_iter()
        .flatten()
        .collect()
    }

    /// An `X` line on the path whose node count is not the port count of
    /// the definition it binds to (golden `hier_port_more`,
    /// `hier_port_fewer`).
    fn port_count_caveat(&self, w: &Walk) -> Option<String> {
        let mut ports = Capped::new("`X` line");
        for ((at, j), binding) in w.lines_with_bindings() {
            let holder = &self.defs[at.idx()];
            let x = &holder.elements[j];
            if x.kind != ElemKind::Instance {
                continue;
            }
            if let Some(b) = binding {
                let (nodes, ports_n) =
                    (holder.element_pins(x).len(), self.defs[b.idx()].ports.len());
                if nodes != ports_n {
                    ports.add(|| {
                        format!(
                            "`{}` has {nodes} nodes, but subckt `{}` has {ports_n} ports: HSPICE rejects the deck (diagnostic `port_count_mismatch`)",
                            self.syms.name(x.name),
                            self.def_display(b)
                        )
                    });
                }
            }
        }
        ports.done()
    }

    /// A definition of an instance on the path (or of the one the last `X`
    /// line makes) in or below a call cycle.
    fn cycle_caveat(&self, w: &Walk) -> Option<String> {
        let d = w
            .instances()
            .map(PathLevel::def)
            .find(|d| self.hier.defs[d.idx()].copies == Copies::Cycle)?;
        Some(format!(
            "subckt `{}` is in or below a call cycle (diagnostic `subckt_cycle`): HSPICE rejects this deck",
            self.def_display(d)
        ))
    }

    /// `m` <= 0 on the element or on an `X` line of the path.
    fn m_not_positive_caveat(&self, w: &Walk) -> Option<String> {
        let m = self.syms.get("m")?;
        let mut ms = Capped::new("line");
        for (at, k) in w.elements() {
            let holder = &self.defs[at.idx()];
            let x = &holder.elements[k];
            if let Some(text) = self.m_not_positive(holder, x, m) {
                ms.add(|| {
                    format!(
                        "`{}` has `m={text}`: HSPICE rejects a multiplier of zero or less on an instance path (diagnostic `m_not_positive`)",
                        self.syms.name(x.name)
                    )
                });
            }
        }
        ms.done()
    }

    /// A name of more than one line of its definition: the walk took the
    /// first line.
    fn dup_element_caveat(&self, w: &Walk) -> Option<String> {
        let mut dups = Capped::new("name");
        for (at, k) in w.elements() {
            let x = &self.defs[at.idx()].elements[k];
            if self.hier.dup_element(at, x.name) {
                let why = if self.defs[at.idx()].has_if {
                    "the lines can be in different `.if` branches"
                } else {
                    "HSPICE rejects this deck"
                };
                dups.add(|| {
                    format!(
                        "`{}` names more than one element line in `{}`: {why} (diagnostic `duplicate_element`). This answer uses the first line",
                        self.syms.name(x.name),
                        self.def_display(at)
                    )
                });
            }
        }
        dups.done()
    }

    /// A definition on the path that is defined more than once.
    fn dup_subckt_caveat(&self, w: &Walk) -> Option<String> {
        let mut defs = Capped::new("subckt");
        for on_path in w.instances().map(PathLevel::def) {
            if self.defs[on_path.idx()].has_dup {
                defs.add(|| {
                    format!(
                        "HSPICE rejects this deck: subckt `{}` is defined more than once (golden `dup_subckt`). Queries use the first definition",
                        self.def_display(on_path)
                    )
                });
            }
        }
        defs.done()
    }
}

/// The first caveat of one kind, and the number of the others.
pub(crate) struct Capped {
    first: Option<String>,
    more: usize,
    what: &'static str,
}

impl Capped {
    pub(crate) fn new(what: &'static str) -> Self {
        Capped {
            first: None,
            more: 0,
            what,
        }
    }

    pub(crate) fn add(&mut self, text: impl FnOnce() -> String) {
        if self.first.is_none() {
            self.first = Some(text());
        } else {
            self.more += 1;
        }
    }

    pub(crate) fn done(self) -> Option<String> {
        let mut first = self.first?;
        match self.more {
            0 => {}
            1 => first.push_str(&format!(
                " (1 more {} on the path has the same problem)",
                self.what
            )),
            m => first.push_str(&format!(
                " ({m} more {}s on the path have the same problem)",
                self.what
            )),
        }
        Some(first)
    }
}

#[cfg(test)]
mod tests {
    use super::split_path;
    use crate::{
        LoadOptions, Netlist, QueryError,
        model::{DefId, ROOT},
    };
    use std::path::Path;

    #[test]
    fn split_path_levels() {
        let deck = Path::new(env!("CARGO_MANIFEST_DIR")).join("../golden/cases/nested_def/deck.sp");
        let net = Netlist::load(&LoadOptions::new(deck)).unwrap();
        let def = |name: &str| match net.find_def(name) {
            crate::DefLookup::Found(id) => id,
            other => panic!("{other:?}"),
        };
        assert!(split_path(&net, "").unwrap().is_empty());
        assert!(split_path(&net, " . ").unwrap().is_empty());
        let got = split_path(&net, "X1.xd.XC.rc").unwrap();
        let defs: Vec<DefId> = got.iter().map(|&(d, _)| d).collect();
        assert_eq!(
            defs,
            [ROOT, def("outer"), def("outer>deep"), def("outer>cell")]
        );
        let (d, i) = got[3];
        assert_eq!(net.syms.name(net.defs[d.idx()].elements[i].name), "rc");
        assert!(matches!(
            split_path(&net, "x1.nosuch"),
            Err(QueryError::NotFound { .. })
        ));
        assert!(matches!(
            split_path(&net, "x1."),
            Err(QueryError::BadArgument(_))
        ));
    }
}
