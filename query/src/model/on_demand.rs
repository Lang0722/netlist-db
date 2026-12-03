//! Elements that a query reads again from a file after the load: the
//! parasitic R and C of an included DSPF, which the load counts but does
//! not hold (see `crate::dspf`). Each line that a query names is lowered
//! then, and kept here for the life of the netlist ([`OnDemand`], which a
//! query adds to through `&Netlist`): its element, pins, parameters and
//! text.
//!
//! An element kept here is an [`ElemRef::OnDemand`]; its texts and lines
//! are those of a file index of its own (the index of the element with
//! [`ON_DEMAND_FILE`] set, private to this module). The accessors here
//! ([`Netlist::element`], [`Netlist::file_text`], [`Netlist::file_loc`],
//! which `crate::show` uses for every place) take both kinds, so the
//! readings of an element (`element_info`, `resolve_element`,
//! `crate::rcl`) work on both.
//!
//! The invariants:
//! - An element, once kept, is never moved or dropped while the netlist
//!   lives ([`AppendOnly`]), so a `&` to it lives as long as the netlist.
//! - The file index of the text of the element `k` is `k` with the tag
//!   set: the index is taken under the lock of `by_line`, which every
//!   push holds, so the next push gets it.
//! - What a query adds changes no answer of another query: an element is
//!   found only by its line or its name, and a name that a line adds to
//!   the names is found by `Interner::get` never (`Interner::add_later`).
//!
//! The locks: `by_line` is held while one line is lowered (the parse and
//! the lowering of one statement; the read of the file that found it runs
//! before, with no lock), so two queries that make an element make one at
//! a time; the interner's lock of the names added later is taken inside
//! it. `by_name` and `misses` are taken alone. No lock is taken while
//! another of these is held, but for that order (`by_line`, then the
//! interner's), so they cannot deadlock.
//!
//! Bounds: at most [`MAX_ELEMENTS`] elements are kept (a query past it
//! gets an error that says so), and at most [`MAX_MISSES`] names that
//! named no parasitic line are remembered (then they are forgotten all at
//! once): memory follows the lines that queries named, with a bound.

use crate::{
    Netlist,
    append_only::AppendOnly,
    intern::Sym,
    model::{DefId, ElemRef, Element, LocIdx, ParamDef},
    names::FxMap,
};
use std::sync::{Mutex, MutexGuard};

/// The most elements kept.
pub(crate) const MAX_ELEMENTS: usize = 1 << 20;

/// The most names remembered as naming no parasitic line.
pub(crate) const MAX_MISSES: usize = 1 << 12;

/// The tag of the file index of the text of an on-demand element.
const ON_DEMAND_FILE: u32 = 1 << 31;

/// An element kept by [`OnDemand`]: its index there.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub(crate) struct OnDemandId(u32);

/// One kept element.
#[derive(Debug)]
pub(crate) struct OnDemandElement {
    /// Its pins and parameters are ranges of `pins` and `params`; its
    /// texts and lines are those of its own file index (see the module
    /// doc).
    pub(crate) element: Element,
    pub(crate) pins: Vec<Sym>,
    pub(crate) params: Vec<ParamDef>,
    /// The byte right after its second node token (see
    /// `crate::model::Def::rcl_ends`).
    pub(crate) nodes_end: Option<usize>,
    /// The text of the statement (its line, and its `+` lines).
    pub(crate) text: String,
    /// The file and line of the first line of `text`.
    pub(crate) at: LocIdx,
}

/// Why an element was not kept.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum KeepError {
    /// [`MAX_ELEMENTS`] are kept already.
    Full,
    /// The line does not lower to an element.
    NotAnElement,
}

/// The kept elements (see the module doc).
#[derive(Debug, Default)]
pub(crate) struct OnDemand {
    elements: AppendOnly<OnDemandElement>,
    /// By (definition, the file and line of the statement): its index.
    by_line: Mutex<FxMap<(DefId, LocIdx), OnDemandId>>,
    /// By (definition, element name in lowercase): its index, so that a
    /// name asked again is not looked for again.
    by_name: Mutex<ByName<OnDemandId>>,
    /// By (definition, name in lowercase): a name that named no
    /// parasitic line, with the close names found then.
    misses: Mutex<ByName<Vec<String>>>,
}

/// By (definition, name in lowercase).
type ByName<T> = FxMap<(DefId, Box<str>), T>;

/// `m` locked: a lock that a panic poisoned still holds whole entries
/// (each is inserted at once).
fn lock<T>(m: &Mutex<T>) -> MutexGuard<'_, T> {
    m.lock().unwrap_or_else(|poisoned| poisoned.into_inner())
}

impl OnDemand {
    /// The kept element of the statement at `at` in `holder`, made by
    /// `make` (from the file index of its text) when it is not kept yet.
    pub(crate) fn keep(
        &self,
        holder: DefId,
        at: LocIdx,
        make: impl FnOnce(u32) -> Option<OnDemandElement>,
    ) -> Result<ElemRef, KeepError> {
        let mut by_line = lock(&self.by_line);
        if let Some(&k) = by_line.get(&(holder, at)) {
            return Ok(ElemRef::OnDemand(k));
        }
        // the index that the next push gets (pushes are under the lock)
        let next = self.elements.len();
        if next >= MAX_ELEMENTS {
            return Err(KeepError::Full);
        }
        let next = u32::try_from(next).expect("MAX_ELEMENTS fits a u32");
        let kept = make(ON_DEMAND_FILE | next).ok_or(KeepError::NotAnElement)?;
        let k = OnDemandId(u32::try_from(self.elements.push(kept)).expect("pushed at `next`"));
        by_line.insert((holder, at), k);
        Ok(ElemRef::OnDemand(k))
    }

    /// The kept element named `name` (lowercase) in `holder`, when a query
    /// found it already.
    pub(crate) fn named(&self, holder: DefId, name: &str) -> Option<ElemRef> {
        lock(&self.by_name)
            .get(&(holder, Box::from(name)))
            .map(|&k| ElemRef::OnDemand(k))
    }

    /// Notes that the kept element `i` of `holder` is named `name`
    /// (lowercase).
    pub(crate) fn name(&self, holder: DefId, name: &str, i: ElemRef) {
        if let ElemRef::OnDemand(k) = i {
            lock(&self.by_name).insert((holder, name.into()), k);
        }
    }

    /// The close names of `name` (lowercase) in `holder`, when a query
    /// found that it names no parasitic line.
    pub(crate) fn missed(&self, holder: DefId, name: &str) -> Option<Vec<String>> {
        lock(&self.misses).get(&(holder, Box::from(name))).cloned()
    }

    /// Notes that `name` (lowercase) names no parasitic line of `holder`,
    /// and its close names `close`.
    pub(crate) fn miss(&self, holder: DefId, name: &str, close: &[String]) {
        let mut misses = lock(&self.misses);
        if misses.len() >= MAX_MISSES {
            misses.clear();
        }
        misses.insert((holder, name.into()), close.to_vec());
    }

    fn get(&self, k: OnDemandId) -> &OnDemandElement {
        self.elements
            .get(k.0 as usize)
            .expect("an id is given once its element is pushed")
    }

    /// The element whose text has the file index `file`, when it has the
    /// tag.
    fn of_file(&self, file: u32) -> Option<&OnDemandElement> {
        (file & ON_DEMAND_FILE != 0).then(|| self.get(OnDemandId(file & !ON_DEMAND_FILE)))
    }
}

impl Netlist {
    /// Element `i` of `holder`: of the model, or an on-demand one (see the
    /// module doc).
    pub(crate) fn element(&self, holder: DefId, i: ElemRef) -> &Element {
        match i {
            ElemRef::Line(i) => &self.defs[holder.idx()].elements[i],
            ElemRef::OnDemand(k) => &self.on_demand.get(k).element,
        }
    }

    /// The nodes of element `i` of `holder`.
    pub(crate) fn pins_of(&self, holder: DefId, i: ElemRef) -> &[Sym] {
        match i {
            ElemRef::Line(i) => {
                let d = &self.defs[holder.idx()];
                d.element_pins(&d.elements[i])
            }
            ElemRef::OnDemand(k) => &self.on_demand.get(k).pins,
        }
    }

    /// The parameters of element `i` of `holder`.
    pub(crate) fn params_of(&self, holder: DefId, i: ElemRef) -> &[ParamDef] {
        match i {
            ElemRef::Line(i) => {
                let d = &self.defs[holder.idx()];
                d.element_params(&d.elements[i])
            }
            ElemRef::OnDemand(k) => &self.on_demand.get(k).params,
        }
    }

    /// The byte right after the second node token of R, C or L line `i`
    /// of `holder` (see `crate::model::Def::rcl_ends`).
    pub(crate) fn nodes_end_of(&self, holder: DefId, i: ElemRef) -> Option<usize> {
        match i {
            ElemRef::Line(i) => self.defs[holder.idx()].nodes_end(i),
            ElemRef::OnDemand(k) => self.on_demand.get(k).nodes_end,
        }
    }

    /// The text of file `file`: a loaded file, or the text of an on-demand
    /// element.
    pub(crate) fn file_text(&self, file: u32) -> &str {
        match self.on_demand.of_file(file) {
            Some(e) => &e.text,
            None => &self.files[file as usize].text,
        }
    }

    /// The line of a loaded file that `loc` is: itself, or for a line of
    /// the text of an on-demand element, that line of its file.
    pub(crate) fn file_loc(&self, loc: LocIdx) -> LocIdx {
        match self.on_demand.of_file(loc.file) {
            Some(e) => LocIdx {
                file: e.at.file,
                line: e.at.line + loc.line.saturating_sub(1),
            },
            None => loc,
        }
    }
}
