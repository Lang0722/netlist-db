//! Lookups by name in the lists of a deck (`.param` lines, `.subckt`
//! defaults, `X`-line overrides, `.param` functions), for one call: a
//! linear scan of a short list, and an index of a long one, built lazily,
//! so that a call that looks up many names costs time linear in the size
//! of the deck. Each lookup counts its steps in the call's [`Work`].

use super::budget::Work;
use crate::{
    Netlist,
    intern::Sym,
    model::{DefId, ElemIdx, FuncDef, LocIdx, ParamDef, ROOT},
};
use std::{cell::RefCell, collections::HashMap, rc::Rc};

/// A definition with at least this many `.param` functions gets an index
/// of them by name at the first lookup in a call.
const SHORT_FUNCS: usize = 16;

/// A list with at least this many items (`.param` lines, `.subckt`
/// defaults, `X`-line overrides) gets an index after [`SCANS`] linear
/// scans in one call, so that a call that looks up many names costs time
/// linear in the size of the deck.
pub(super) const BIG_SCOPE: usize = 256;

const SCANS: u32 = 16;

/// The lookups in one long list in one call: a count of linear scans, then
/// an index (the last first-run item of each name).
enum Scan {
    Count(u32),
    Index(HashMap<Sym, u32>),
}

/// A list of definitions of names that [`ListIndex::last_of`] reads.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub(super) enum List {
    /// The `.param` lines of a definition.
    Params(DefId),
    /// The defaults on the `.subckt` line of a definition.
    Defaults(DefId),
    /// The parameters of an `X` line (the definition that holds it, its
    /// index there).
    Overrides(DefId, ElemIdx),
}

/// The place of a definition of a name: its list and its index there.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub(super) struct DefAt {
    pub(super) list: List,
    pub(super) pos: u32,
}

/// A definition of a name and its place.
pub(super) type Listed<'n> = (DefAt, &'n ParamDef);

/// The functions of one definition with one name: the index of the last
/// first-run one, and those of `.alter` blocks.
#[derive(Debug, Default)]
struct FuncEntry {
    last: Option<u32>,
    alters: Vec<u32>,
}

/// The definitions other than the top level that define a function in the
/// first run, in order, by function name: each set has a small id, so that
/// a memo key holds the set at O(1) cost, and functions defined in the
/// same subckts share one walk. Set 0 is empty.
struct Definers {
    by_name: HashMap<Sym, u32>,
    sets: Vec<Rc<[DefId]>>,
}

/// The `.param` lines of `.alter` blocks by name: the block number and
/// the place of each.
type AlterParams = HashMap<Sym, Vec<(u32, LocIdx)>>;

/// The lookups by name of one call.
pub(super) struct ListIndex<'n> {
    net: &'n Netlist,
    /// The lookups in long lists (see [`ListIndex::last_of`]).
    scans: RefCell<HashMap<List, Scan>>,
    /// The functions of the definitions with long lists of functions, by
    /// name, built at the first lookup.
    funcs: RefCell<HashMap<DefId, HashMap<Sym, FuncEntry>>>,
    /// The definitions of each function name, built at the first use.
    definers: RefCell<Option<Definers>>,
    /// The `.param` lines of `.alter` blocks by name, built at the first
    /// use.
    alter_params: RefCell<Option<AlterParams>>,
}

impl<'n> ListIndex<'n> {
    pub(super) fn new(net: &'n Netlist) -> Self {
        ListIndex {
            net,
            scans: RefCell::new(HashMap::new()),
            funcs: RefCell::new(HashMap::new()),
            definers: RefCell::new(None),
            alter_params: RefCell::new(None),
        }
    }

    /// The last first-run `.param` of `n` in the body of `def`.
    pub(super) fn local_param(&self, work: &Work, def: DefId, n: Sym) -> Option<Listed<'n>> {
        let params = &self.net.defs[def.idx()].params;
        self.last_of(work, List::Params(def), params, n)
    }

    /// The last first-run `.subckt` default of `n` of `def`.
    pub(super) fn default(&self, work: &Work, def: DefId, n: Sym) -> Option<Listed<'n>> {
        let defaults = &self.net.defs[def.idx()].defaults;
        self.last_of(work, List::Defaults(def), defaults, n)
    }

    /// The last override of `n` on `X` line `i` of `holder`.
    pub(super) fn override_of(
        &self,
        work: &Work,
        holder: DefId,
        i: ElemIdx,
        n: Sym,
    ) -> Option<Listed<'n>> {
        let d = &self.net.defs[holder.idx()];
        let list = d.element_params(&d.elements[i]);
        self.last_of(work, List::Overrides(holder, i), list, n)
    }

    /// The last first-run item named `n` of `list` (the list `key`), with
    /// its place: a linear scan, or, for a long list scanned [`SCANS`]
    /// times in this call, an index.
    fn last_of(&self, work: &Work, key: List, list: &'n [ParamDef], n: Sym) -> Option<Listed<'n>> {
        let found = |i: usize| {
            let pos = u32::try_from(i).expect("fewer than 2^32 items");
            (DefAt { list: key, pos }, &list[i])
        };
        let scan = || {
            work.step(list.len());
            list.iter()
                .rposition(|p| p.name == n && p.alter.is_none())
                .map(found)
        };
        if list.len() < BIG_SCOPE {
            return scan();
        }
        let mut scans = self.scans.borrow_mut();
        let entry = scans.entry(key).or_insert(Scan::Count(0));
        if let Scan::Count(c) = entry {
            *c += 1;
            if *c <= SCANS {
                return scan();
            }
            // later items replace earlier ones: the last one wins
            work.step(list.len());
            let index = list
                .iter()
                .enumerate()
                .filter(|(_, p)| p.alter.is_none())
                .map(|(i, p)| (p.name, u32::try_from(i).expect("fewer than 2^32 items")))
                .collect();
            *entry = Scan::Index(index);
        }
        match entry {
            Scan::Index(index) => index.get(&n).map(|&i| found(i as usize)),
            Scan::Count(_) => unreachable!("indexed above"),
        }
    }

    /// The last first-run `.param` function `sym` of definition `def`
    /// (golden `func_redef`): a linear scan of a short list, else an index
    /// of the list built once in this call.
    pub(super) fn func_of(&self, work: &Work, def: DefId, sym: Sym) -> Option<&'n FuncDef> {
        let funcs: &'n [FuncDef] = &self.net.defs[def.idx()].funcs;
        if funcs.len() < SHORT_FUNCS {
            work.step(funcs.len());
            return funcs.iter().rfind(|f| f.name == sym && f.alter.is_none());
        }
        work.step(1);
        let i = self.with_funcs(work, def, |index| index.get(&sym)?.last)?;
        Some(&funcs[i as usize])
    }

    /// The `.alter` blocks that define the function `sym` of `def` again.
    pub(super) fn func_alters(&self, work: &Work, def: DefId, sym: Sym) -> Vec<&'n FuncDef> {
        let funcs: &'n [FuncDef] = &self.net.defs[def.idx()].funcs;
        if self.net.alters.is_empty() {
            return Vec::new();
        }
        if funcs.len() < SHORT_FUNCS {
            work.step(funcs.len());
            return funcs
                .iter()
                .filter(|g| g.name == sym && g.alter.is_some())
                .collect();
        }
        work.step(1);
        let alters = self.with_funcs(work, def, |index| {
            index
                .get(&sym)
                .map(|e| e.alters.clone())
                .unwrap_or_default()
        });
        alters.into_iter().map(|i| &funcs[i as usize]).collect()
    }

    /// `f` of the `.param` functions of `def` by name, indexed at the
    /// first use.
    fn with_funcs<T>(
        &self,
        work: &Work,
        def: DefId,
        f: impl FnOnce(&HashMap<Sym, FuncEntry>) -> T,
    ) -> T {
        let funcs: &'n [FuncDef] = &self.net.defs[def.idx()].funcs;
        let mut all = self.funcs.borrow_mut();
        let index = all.entry(def).or_insert_with(|| {
            work.step(funcs.len());
            let mut index: HashMap<Sym, FuncEntry> = HashMap::new();
            for (i, f) in funcs.iter().enumerate() {
                let i = u32::try_from(i).expect("fewer than 2^32 functions");
                let entry = index.entry(f.name).or_default();
                match f.alter {
                    None => entry.last = Some(i),
                    Some(_) => entry.alters.push(i),
                }
            }
            index
        });
        f(index)
    }

    /// The id of the set of definitions of the function `sym` (see
    /// [`Definers`]), built for all names at the first use in this call.
    pub(super) fn definers(&self, work: &Work, sym: Sym) -> u32 {
        work.step(1);
        let mut guard = self.definers.borrow_mut();
        let d = guard.get_or_insert_with(|| {
            let mut m: HashMap<Sym, Vec<DefId>> = HashMap::new();
            for (i, d) in self.net.defs.iter().enumerate().skip(ROOT.idx() + 1) {
                let id = DefId(u32::try_from(i).expect("fewer than 2^32 definitions"));
                work.step(d.funcs.len());
                for f in d.funcs.iter().filter(|f| f.alter.is_none()) {
                    let v = m.entry(f.name).or_default();
                    if v.last() != Some(&id) {
                        v.push(id);
                    }
                }
            }
            let empty: Rc<[DefId]> = Rc::from(Vec::new());
            let mut ids: HashMap<Rc<[DefId]>, u32> = HashMap::from([(Rc::clone(&empty), 0)]);
            let mut sets = vec![empty];
            let mut by_name = HashMap::with_capacity(m.len());
            for (name, defs) in m {
                work.step(defs.len());
                let defs: Rc<[DefId]> = Rc::from(defs);
                let id = *ids.entry(Rc::clone(&defs)).or_insert_with(|| {
                    sets.push(defs);
                    u32::try_from(sets.len() - 1).expect("fewer than 2^32 sets")
                });
                by_name.insert(name, id);
            }
            Definers { by_name, sets }
        });
        d.by_name.get(&sym).copied().unwrap_or(0)
    }

    /// The definitions of set `set` (see [`Definers`]).
    pub(super) fn definer_set(&self, set: u32) -> Rc<[DefId]> {
        match &*self.definers.borrow() {
            Some(d) => Rc::clone(&d.sets[set as usize]),
            None => Rc::from(Vec::new()),
        }
    }

    /// The `.alter` blocks that define the parameter `n` again (`.alter`
    /// lines are at the top level): the block number and the place.
    pub(super) fn alter_params(&self, n: Sym) -> Vec<(u32, LocIdx)> {
        let net = self.net;
        if net.alters.is_empty() {
            return Vec::new();
        }
        let mut guard = self.alter_params.borrow_mut();
        let by_name = guard.get_or_insert_with(|| {
            let mut m = AlterParams::new();
            for p in &net.defs[ROOT.idx()].params {
                if let Some(a) = p.alter {
                    m.entry(p.name).or_default().push((a, p.loc));
                }
            }
            m
        });
        by_name.get(&n).cloned().unwrap_or_default()
    }
}
