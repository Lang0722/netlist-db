//! The search of [`walk_literal`]: the instances whose full names are prefixes of
//! the path, in HSPICE's creation order, the element that the path names,
//! the caveats of a shared full name, and the errors of a path that names
//! no element.

use super::{
    ctx::{BindScope, Ctxs, bind_in, ctx_below, root_ctx},
    elem_names::candidates,
    walk::{PathEnd, PathLevel, Walk, Want},
};
use crate::{
    Netlist,
    api::QueryError,
    hier::BASE_BUDGET,
    intern::Sym,
    model::{DefId, ElemIdx, ElemKind, ElemRef, ROOT, Root},
    names::suggest,
};
use std::collections::HashMap;

/// No instance.
const NONE: u32 = u32::MAX;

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
/// the longest full name. [`crate::paths::walk()`] reads a path that names
/// nothing again as names that an included DSPF flattens.
pub(super) fn walk_literal(net: &Netlist, path: &str, want: Want) -> Result<Walk, QueryError> {
    let root = path_root(net)?;
    let full = path.trim();
    let mut ctxs = Ctxs::new();
    let root_ctx = ctxs.id(root_ctx(net, root));
    if full.is_empty() || full == "." {
        return Ok(Walk {
            levels: vec![PathLevel {
                scope: BindScope::new(root, ctxs.list[root_ctx as usize].clone()),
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

/// The search of [`walk_literal`] through the instances whose full names are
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
            budget: 4 * (net.defs.len() + lines) + BASE_BUDGET,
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
                let ctx = if net.hier.def(t).hot {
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
                    scope: BindScope::new(x.def, self.ctxs.list[x.ctx as usize].clone()),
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
            None => PathEnd::Element(ElemRef::Line(found.elem)),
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
