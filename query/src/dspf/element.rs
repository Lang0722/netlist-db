//! A parasitic element named by an element query ([`Netlist::walk_element`]):
//! the load does not keep the parasitic lines of an included DSPF, so a
//! path that names no element of the model is looked for among them (a
//! read of the file, see module `reread`), and the line found is lowered
//! as the load lowers a line ([`crate::lower`], on a parse of that line
//! alone) and kept in the model (module `on_demand` of `crate::model`). The answers then read it as any
//! element. A path that names nothing gets the error of the walk, with the
//! parasitic names among its suggestions.

use super::{
    IncludedDspf,
    format::RcLetter,
    reread::{Named, NamedLine},
};
use crate::{
    LoadOptions, Netlist,
    api::QueryError,
    intern::Sym,
    lower::{self, Lowered, run_parser},
    model::{
        DefId, ElemRef, Element, KeepError, LocIdx, MAX_ELEMENTS, OnDemandElement, ParamDef, ROOT,
        Range32, TextRef,
    },
    names::suggest,
    paths::{Walk, Want, walk},
};
use netlist_db::{
    FileId, ParseOptions, TitleLine,
    parser::{DecodedText, SupplyText},
};
use std::{path::PathBuf, sync::Arc};

/// The instance (or the root) of a path whose definition has an included
/// DSPF, where the parasitic names of the rest of the path are.
struct DspfScope {
    walk: Walk,
    /// Where the rest of the path starts.
    rest_at: usize,
    def: DefId,
}

impl Netlist {
    /// Walks `path` to an element (see [`walk`]): in a deck that includes a
    /// DSPF, a path that names no element of the model can name a
    /// parasitic line of the definition of an instance (see the module
    /// doc).
    pub(crate) fn walk_element(&self, path: &str) -> Result<Walk, QueryError> {
        let err = match walk(self, path, Want::Element) {
            Ok(w) => return Ok(w),
            Err(e) => e,
        };
        if !self.has_included_dspf() {
            return Err(err);
        }
        let full = path.trim();
        let Some(DspfScope {
            walk: w,
            rest_at: pos,
            def,
        }) = self.dspf_scope_of(full)
        else {
            return Err(err);
        };
        let rest = &full[pos..];
        let lower = rest.to_ascii_lowercase();
        if let Some(i) = self.on_demand.named(def, &lower) {
            return w.into_element(i, rest).ok_or(err);
        }
        // a name asked again that named nothing is not looked for again
        let close = match self.on_demand.missed(def, &lower) {
            Some(close) => close,
            None => match self.parasitic_named(def, rest)? {
                Named::Found(found) => {
                    let i = self.keep_parasitic(def, &found)?;
                    self.on_demand.name(def, &lower, i);
                    return w.into_element(i, rest).ok_or(err);
                }
                Named::Missing(close) => {
                    self.on_demand.miss(def, &lower, &close);
                    close
                }
            },
        };
        let segment = rest.split('.').next().unwrap_or(rest);
        let close = if segment.len() < rest.len() {
            None
        } else {
            Some(close)
        };
        Err(self.walk_error_in(def, full, pos, err, close))
    }

    /// The error `err` of the walk of `path` (a walk that failed), with
    /// the parasitic names of an included DSPF: a path that goes on below
    /// a parasitic element, and the close names among the suggestions.
    pub(crate) fn dspf_walk_error(&self, path: &str, err: QueryError) -> QueryError {
        let full = path.trim();
        if !self.has_included_dspf() {
            return err;
        }
        let Some(DspfScope {
            rest_at: pos, def, ..
        }) = self.dspf_scope_of(full)
        else {
            return err;
        };
        self.walk_error_in(def, full, pos, err, None)
    }

    /// The longest instance path of `full` before a `.` (or the root)
    /// whose definition has an included DSPF: its walk, where the rest
    /// starts, and the definition.
    fn dspf_scope_of(&self, full: &str) -> Option<DspfScope> {
        let mut at = None;
        for (p, _) in full.rmatch_indices('.') {
            if let Ok(w) = walk(self, &full[..p], Want::Instance)
                && w.scope_def().is_some()
            {
                at = Some((w, p + 1));
                break;
            }
        }
        let (w, pos) = match at {
            Some(found) => found,
            None => (walk(self, "", Want::Instance).ok()?, 0),
        };
        let def = w.scope_def()?;
        self.included_dspf(def)?;
        Some(DspfScope {
            walk: w,
            rest_at: pos,
            def,
        })
    }

    /// [`Netlist::dspf_walk_error`] for the rest of `full` from `pos` in
    /// definition `def` (`close`: the close parasitic names of its first
    /// name, when read already). An error of the read of the file is the
    /// answer then.
    fn walk_error_in(
        &self,
        def: DefId,
        full: &str,
        pos: usize,
        err: QueryError,
        close: Option<Vec<String>>,
    ) -> QueryError {
        let QueryError::NotFound { what, name, .. } = err else {
            return err;
        };
        let rest = &full[pos..];
        let lower = full.to_ascii_lowercase();
        let above = &lower[..pos];
        let segment = rest.split('.').next().unwrap_or(rest);
        let close = match close {
            Some(c) => c,
            None => {
                let named = match self.parasitic_named(def, segment) {
                    Ok(named) => named,
                    Err(read) => return read,
                };
                match named {
                    Named::Found(device) if segment.len() < rest.len() => {
                        let kind = match device.letter {
                            RcLetter::R => "resistor",
                            RcLetter::C => "capacitor",
                        };
                        return QueryError::BadArgument(format!(
                            "`{above}{}` is a {kind}, not a subckt instance: the path cannot go on below it",
                            segment.to_ascii_lowercase()
                        ));
                    }
                    Named::Found(_) => Vec::new(),
                    Named::Missing(close) => close,
                }
            }
        };
        let d = &self.defs[def.idx()];
        let model = d.elements.iter().filter(|e| e.alter.is_none()).map(|e| {
            let n = self.syms.name(e.name);
            (n, format!("{above}{}", n.to_ascii_lowercase()))
        });
        let kept: Vec<(String, String)> = close
            .into_iter()
            .map(|n| {
                let shown = format!("{above}{}", n.to_ascii_lowercase());
                (n, shown)
            })
            .collect();
        let names = model.chain(kept.iter().map(|(n, s)| (n.as_str(), s.clone())));
        QueryError::NotFound {
            what,
            name,
            suggestions: suggest(segment, names),
        }
    }

    /// The kept element of the parasitic line `found` of definition `def`
    /// (lowered on its first use).
    fn keep_parasitic(&self, def: DefId, found: &NamedLine<'_>) -> Result<ElemRef, QueryError> {
        let at = LocIdx {
            file: found.dspf.file_idx,
            line: found.line,
        };
        self.on_demand
            .keep(def, at, |file| {
                self.lower_line(found.dspf, &found.statement, at, file)
            })
            .map_err(|e| match e {
                KeepError::Full => QueryError::OverLimit(format!(
                    "{MAX_ELEMENTS} parasitic elements were read again from the DSPF files since the load, the most that a netlist keeps: load the deck again to read more"
                )),
                KeepError::NotAnElement => QueryError::BadArgument(format!(
                    "line {} of `{}`, a parasitic line, cannot be read as an element",
                    found.line, found.dspf.blocks.file
                )),
            })
    }

    /// The parasitic statement `text` (at `at`, a line of `d`)
    /// lowered as the load lowers a line, its texts and lines those of
    /// file `file` (see `crate::model`, module `on_demand`).
    fn lower_line(
        &self,
        d: &IncludedDspf,
        text: &str,
        at: LocIdx,
        file: u32,
    ) -> Option<OnDemandElement> {
        let path = PathBuf::from(&self.files[d.file_idx as usize].path);
        let owned = text.to_owned();
        let supply = SupplyText(Arc::new(move |_: &std::path::Path| {
            Some(Ok(DecodedText {
                text: owned.clone(),
                first_non_utf8: None,
                lone_cr: Vec::new(),
            }))
        }));
        let popts = ParseOptions {
            title_line: TitleLine::No,
            lib_override: Vec::new(),
            skip_prot: true,
            supply: Some(supply),
        };
        let (parsed, files) = run_parser(FileId::Include { path: path.clone() }, &popts).ok()?;
        let texts = files.inner;
        let paths = vec![path.display().to_string(); texts.len()];
        let maps = vec![None; texts.len()];
        let mut opts = LoadOptions::new(path);
        opts.title_line = TitleLine::No;
        let Lowered { net: line, .. } = lower::lower(&parsed, &texts, &paths, &maps, &opts).ok()?;
        let d = &line.defs[ROOT.idx()];
        let e = d.elements.first()?;
        let sym = |s: Sym| self.syms.add_later(line.syms.name(s));
        let pins: Vec<Sym> = d.element_pins(e).iter().map(|&s| sym(s)).collect();
        let params: Vec<ParamDef> = d
            .element_params(e)
            .iter()
            .map(|p| ParamDef {
                name: sym(p.name),
                text: p.text.map(|t| TextRef { file, ..t }),
                num: p.num,
                loc: LocIdx {
                    file,
                    line: p.loc.line,
                },
                alter: None,
            })
            .collect();
        let element = Element {
            name: sym(e.name),
            kind: e.kind,
            model: e.model.map(sym),
            callee: e.callee.map(sym),
            pins: Range32 {
                start: 0,
                end: pins.len() as u32,
            },
            params: Range32 {
                start: 0,
                end: params.len() as u32,
            },
            loc: LocIdx {
                file,
                line: e.loc.line,
            },
            alter: None,
        };
        Some(OnDemandElement {
            element,
            pins,
            params,
            nodes_end: d.nodes_end(0),
            text: texts.into_iter().next()?,
            at,
        })
    }
}
