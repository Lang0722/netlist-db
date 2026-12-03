//! Elements that a query reads again from a file after the load: the
//! parasitic R and C of an included DSPF, which the load counts but does
//! not hold (see `crate::dspf`). Each line that a query names is lowered
//! then, and kept here for the life of the netlist ([`OnDemand`], which a
//! query adds to through `&Netlist`): its element, pins, parameters and
//! text. Memory follows the lines that queries named, not the file.
//!
//! A kept element has an element index with [`KEPT`] set, and its texts
//! and lines are those of a file index with [`KEPT_FILE`] set (its own
//! text). The accessors here ([`Netlist::element`], [`Netlist::file_text`],
//! [`Netlist::loc`] in `crate::show`) take either, so the readings of an
//! element (`element_info`, `resolve_element`, `crate::rcl`) work on both.

use crate::{
    Netlist,
    append_only::AppendOnly,
    intern::Sym,
    model::{DefId, ElemIdx, Element, LocIdx, ParamDef},
    names::FxMap,
};
use std::sync::Mutex;

/// The bit of an element index of a kept element.
pub(crate) const KEPT: ElemIdx = 1 << (usize::BITS - 1);

/// The bit of a file index of the text of a kept element.
pub(crate) const KEPT_FILE: u32 = 1 << 31;

/// One kept element.
#[derive(Debug)]
pub(crate) struct OnDemandElement {
    /// Its pins and parameters are ranges of `pins` and `params`; its
    /// texts and lines are those of file `KEPT_FILE | k`.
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

/// The kept elements.
#[derive(Debug, Default)]
pub(crate) struct OnDemand {
    elements: AppendOnly<OnDemandElement>,
    /// By (definition, the file and line of the statement): its index.
    by_line: Mutex<FxMap<(DefId, LocIdx), usize>>,
    /// By (definition, element name in lowercase): its index (with
    /// [`KEPT`]), so that a name asked again is not looked for again.
    by_name: Mutex<FxMap<(DefId, Box<str>), ElemIdx>>,
}

impl OnDemand {
    /// The kept element of the statement at `at` in `holder`, made by
    /// `make` when it is not kept yet: its index (with [`KEPT`]).
    pub(crate) fn keep(
        &self,
        holder: DefId,
        at: LocIdx,
        make: impl FnOnce(u32) -> Option<OnDemandElement>,
    ) -> Option<ElemIdx> {
        let mut by_line = self
            .by_line
            .lock()
            .unwrap_or_else(|poisoned| poisoned.into_inner());
        if let Some(&k) = by_line.get(&(holder, at)) {
            return Some(KEPT | k);
        }
        // the index that the next push gets (pushes are under the lock)
        let next = u32::try_from(self.elements.len())
            .ok()
            .filter(|&k| k < KEPT_FILE)?;
        let kept = make(KEPT_FILE | next)?;
        let k = self.elements.push(kept);
        by_line.insert((holder, at), k);
        Some(KEPT | k)
    }

    /// The kept element named `name` (lowercase) in `holder`, when a query
    /// found it already.
    pub(crate) fn named(&self, holder: DefId, name: &str) -> Option<ElemIdx> {
        let by_name = self
            .by_name
            .lock()
            .unwrap_or_else(|poisoned| poisoned.into_inner());
        by_name.get(&(holder, Box::from(name))).copied()
    }

    /// Notes that the kept element `i` of `holder` is named `name`
    /// (lowercase).
    pub(crate) fn name(&self, holder: DefId, name: &str, i: ElemIdx) {
        self.by_name
            .lock()
            .unwrap_or_else(|poisoned| poisoned.into_inner())
            .insert((holder, name.into()), i);
    }

    fn get(&self, i: ElemIdx) -> &OnDemandElement {
        self.elements.get(i & !KEPT).expect("a kept element")
    }
}

impl Netlist {
    /// Element `i` of `holder`: of the model, or a kept one (see the module
    /// doc).
    pub(crate) fn element(&self, holder: DefId, i: ElemIdx) -> &Element {
        if i & KEPT != 0 {
            &self.on_demand.get(i).element
        } else {
            &self.defs[holder.idx()].elements[i]
        }
    }

    /// The nodes of element `i` of `holder`.
    pub(crate) fn pins_of(&self, holder: DefId, i: ElemIdx) -> &[Sym] {
        if i & KEPT != 0 {
            &self.on_demand.get(i).pins
        } else {
            let d = &self.defs[holder.idx()];
            d.element_pins(&d.elements[i])
        }
    }

    /// The parameters of element `i` of `holder`.
    pub(crate) fn params_of(&self, holder: DefId, i: ElemIdx) -> &[ParamDef] {
        if i & KEPT != 0 {
            &self.on_demand.get(i).params
        } else {
            let d = &self.defs[holder.idx()];
            d.element_params(&d.elements[i])
        }
    }

    /// The byte right after the second node token of R, C or L line `i`
    /// of `holder` (see `crate::model::Def::rcl_ends`).
    pub(crate) fn nodes_end_of(&self, holder: DefId, i: ElemIdx) -> Option<usize> {
        if i & KEPT != 0 {
            self.on_demand.get(i).nodes_end
        } else {
            self.defs[holder.idx()].nodes_end(i)
        }
    }

    /// The text of file `file`: a loaded file, or the text of a kept
    /// element.
    pub(crate) fn file_text(&self, file: u32) -> &str {
        if file & KEPT_FILE != 0 {
            &self.on_demand.get((file & !KEPT_FILE) as usize).text
        } else {
            &self.files[file as usize].text
        }
    }

    /// The line of a loaded file that `loc` is: itself, or for a line of
    /// the text of a kept element, that line of its file.
    pub(crate) fn file_loc(&self, loc: LocIdx) -> LocIdx {
        if loc.file & KEPT_FILE == 0 {
            return loc;
        }
        let at = self.on_demand.get((loc.file & !KEPT_FILE) as usize).at;
        LocIdx {
            file: at.file,
            line: at.line + loc.line.saturating_sub(1),
        }
    }
}
