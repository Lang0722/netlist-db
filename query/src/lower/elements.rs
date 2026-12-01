//! The lowering of the element lines: each line into its definition (the
//! pins and parameters of each type of element, in the child module
//! `parts`), the MOSFET line read again with the models of the deck, the
//! last value of a repeated parameter, and the checks of the value texts
//! and PWL points.
//!
//! The names of a line are interned in the order pins, model, parameters,
//! and the element name last: the first appearance of a name gives its
//! spelling in answers, so this order is part of the answers.

mod parts;

use super::{Lower, range32, tref};
use crate::{
    api::Level,
    model::{Def, DefId, Element, LocIdx, ParamDef, TextRef},
    text::{after_eq, line_at, one_line, pwl_values, statement_rest},
};
use netlist_db::{
    ParseErrorInner, Pos, Span,
    ast::ValueBuilder,
    instance::{
        CurrentBuilder, InstanceBuilder, InstanceCtxBuilder, MOSFETBuilder, SourceBuilder,
        VoltageBuilder,
    },
};
use parts::{ElemCx, ElemParts};
use std::{collections::HashSet, iter::once};

/// The most nodes that HSPICE reads on a MOSFET line.
const MOS_MAX_NODES: usize = 7;

impl<'p> Lower<'p> {
    /// Lowers one element line into `def`. `report` is false on a later
    /// visit of the file.
    pub(super) fn element(&mut self, inst: &InstanceBuilder, pid: usize, def: DefId, report: bool) {
        // The parser does not know the models, so it reads the last word of a
        // MOSFET as the model. This layer reads the line again with the models
        // of the deck (`reread_mosfet`) and counts the nodes of that reading.
        let reread = match &inst.ctx {
            InstanceCtxBuilder::MOSFET(m) => reread_mosfet(m, &self.texts[pid], &self.mos.models),
            _ => None,
        };
        if let InstanceCtxBuilder::MOSFET(m) = &inst.ctx
            && self.too_many_mos_nodes(reread.as_ref().unwrap_or(m), inst, pid, report)
        {
            return;
        }
        let text: &'p str = &self.texts[pid];
        let loc = LocIdx {
            file: pid as u32,
            line: inst.name.line_num.get(),
        };
        let check = self.push_element(inst, reread.as_ref(), def, loc, report);
        for (t, at) in check {
            self.quote_check(t, at);
        }
        if let InstanceCtxBuilder::Voltage(VoltageBuilder { source, .. })
        | InstanceCtxBuilder::Current(CurrentBuilder { source, .. }) = &inst.ctx
        {
            self.pwl_warnings(source, text, loc);
        }
    }

    /// Adds the element line `inst` (on line `loc`; `reread`: see
    /// [`reread_mosfet`]) to `def`: its pins and parameters, then the
    /// element, with its name interned last (see the module doc). Returns
    /// the value texts that `quote_check` reads when `report`.
    fn push_element(
        &mut self,
        inst: &InstanceBuilder,
        reread: Option<&MOSFETBuilder>,
        def: DefId,
        loc: LocIdx,
        report: bool,
    ) -> Vec<(TextRef, LocIdx)> {
        let text: &'p str = &self.texts[loc.file as usize];
        let d = &mut self.net.defs[def.idx()];
        let pins_start = d.pins.len();
        let params_start = d.elem_params.len();
        let index = d.elements.len();
        let mut cx = ElemCx {
            syms: &mut self.net.syms,
            def: d,
            text,
            file: loc.file,
            line: loc.line,
            alter: self.alter,
        };
        let parts = cx.lower(&inst.ctx, reread, self.mos.wl);
        let name = cx.sym(&inst.name);
        let d = cx.def;
        let check = settle_params(d, index, &parts, params_start, text, loc, report);
        d.elements.push(Element {
            name,
            kind: parts.kind,
            model: parts.model,
            callee: parts.callee,
            pins: range32(pins_start, d.pins.len()),
            params: range32(params_start, d.elem_params.len()),
            loc,
            alter: self.alter,
            parasitic: false,
        });
        check
    }

    /// True when the MOSFET line `inst`, read as `m`, has more nodes than
    /// HSPICE reads: the line is skipped, with the parser's node-count
    /// error when `report`.
    fn too_many_mos_nodes(
        &mut self,
        m: &MOSFETBuilder,
        inst: &InstanceBuilder,
        pid: usize,
        report: bool,
    ) -> bool {
        let found = 4 + m.extra_nodes.len();
        if found <= MOS_MAX_NODES {
            return false;
        }
        if report {
            let err = ParseErrorInner::NodeCount {
                element: "a MOSFET",
                want: "3 to 7",
                found,
            };
            let pos = Pos {
                start: inst.name.start,
                line_num: inst.name.line_num.get(),
            };
            self.parse_error(&err.with(Some(pos)), pid);
        }
        true
    }

    /// The warnings that HSPICE gives for the points of a PWL source
    /// `src`, which is on the line `loc` of `text`. The values are kept as
    /// written.
    /// - An odd number of values: the last time point has no value. HSPICE
    ///   uses a value for it, with the warning `missing terminal voltage`
    ///   (golden `pwl_r_param_last`).
    /// - A repeat time `R` (the last one, which wins) that is not before
    ///   the last time point: HSPICE drops the repeat, with the warning
    ///   `delay greater than piece-wise` (golden `pwl_repeat_key_only`;
    ///   `pwl_repeat_key_mid` keeps `R=1n` before the last point 2n).
    ///   Only where both read as numbers.
    fn pwl_warnings(&mut self, src: &SourceBuilder, text: &str, loc: LocIdx) {
        let Some(f) = &src.func else { return };
        if !text[f.name.start..f.name.end()].eq_ignore_ascii_case("pwl") {
            return;
        }
        let args = one_line(&text[f.args.start..f.args.end()], false);
        let values = pwl_values(&args);
        let n = values.len();
        let line = line_at(text, f.name.start);
        if n % 2 == 1 {
            let message = format!(
                "the PWL has an odd number of values ({n}), so its last time point `{}` has no value. HSPICE uses a value for it, with a warning (`missing terminal voltage`). The values are kept as written. Line: `{line}`",
                values[n - 1]
            );
            self.diag(Level::Warning, "pwl_odd_values", message, Some(loc));
        }
        let repeat = src
            .params
            .iter()
            .rev()
            .find(|kv| text[kv.k.start..kv.k.end()].eq_ignore_ascii_case("r"));
        let r = repeat.and_then(|kv| match kv.v {
            ValueBuilder::Num(x) => Some(x),
            ValueBuilder::Expr(sp) => netlist_expr::exact_number(&text[sp.start..sp.end()]),
        });
        let last = n
            .checked_sub(if n % 2 == 1 { 1 } else { 2 })
            .map(|k| values[k]);
        if let (Some(r), Some(last)) = (r, last)
            && let Some(t) = netlist_expr::exact_number(last)
            && r >= t
        {
            let message = format!(
                "the repeat time `R` of the PWL ({r:e} s) is not before its last time point `{last}`, so HSPICE drops the repeat, with a warning (`delay greater than piece-wise`). `R` is kept as written. Line: `{line}`"
            );
            self.diag(Level::Warning, "pwl_repeat_dropped", message, Some(loc));
        }
    }
}

/// Settles the parameters `d.elem_params[params_start..]` of element line
/// `index` of `d` (in file `text`, on line `loc`, lowered as `parts`):
/// the last value of a repeated name stays ([`keep_last`]), and an R, C or
/// L line records the end of its nodes ([`record_rcl_end`]). Returns the
/// value texts of the line that `quote_check` reads when `report`, also
/// one that a later `key=` replaces.
fn settle_params(
    d: &mut Def,
    index: usize,
    parts: &ElemParts,
    params_start: usize,
    text: &str,
    loc: LocIdx,
    report: bool,
) -> Vec<(TextRef, LocIdx)> {
    let params = &d.elem_params[params_start..];
    let mut check = if report {
        texts_to_check(params, text)
    } else {
        Vec::new()
    };
    // an R, C or L value from a `key=` (the first parameter): the parser
    // keeps no token of a value after the nodes that it replaces
    let key_value = report
        && parts.rcl_nodes_end.is_some()
        && params.first().is_some_and(|p| written_as_key(p, text));
    keep_last(&mut d.elem_params, params_start);
    if let Some(end) = parts.rcl_nodes_end
        && record_rcl_end(d, index, end, parts.model.is_some(), params_start, text)
        && key_value
    {
        // also the tokens that the parser does not keep: a quoted value
        // that a later `r=` replaces (`R1 a b 'rval $ c' r=5k`), which
        // parameter resolution reads again. The rest of the statement
        // holds every value text of the line, so it is the one text to
        // check.
        let (start, end) = statement_rest(text, end as usize);
        check = vec![(tref(loc.file, start, end), loc)];
    }
    check
}

/// The value texts among `params` (of file `text`) that `quote_check` reads:
/// those with a line end or a `$`.
fn texts_to_check(params: &[ParamDef], text: &str) -> Vec<(TextRef, LocIdx)> {
    params
        .iter()
        .filter_map(|p| p.text.map(|t| (t, p.loc)))
        .filter(|(t, _)| text[t.start as usize..t.end as usize].contains(['\n', '$']))
        .collect()
}

/// The text of `p` (in file `text`) is written as `key=value`.
fn written_as_key(p: &ParamDef, text: &str) -> bool {
    p.text
        .is_some_and(|t| after_eq(text.as_bytes(), t.start as usize))
}

/// Records `end`, the byte after the nodes of R, C or L line `index` of
/// `d`, in [`Def::rcl_ends`] when parameter resolution reads the tokens
/// after the nodes again: the line has a model word (`model`) or a
/// `key=value` among its parameters `d.elem_params[params_start..]`.
/// Returns whether it did.
fn record_rcl_end(
    d: &mut Def,
    index: usize,
    end: u32,
    model: bool,
    params_start: usize,
    text: &str,
) -> bool {
    let read_again = model
        || d.elem_params[params_start..]
            .iter()
            .any(|p| written_as_key(p, text));
    if read_again {
        let index = u32::try_from(index).expect("fewer than 2^32 elements in a definition");
        d.rcl_ends.push((index, end));
    }
    read_again
}

/// The MOSFET line `m` as HSPICE reads it when a word after the fourth node
/// and before the last word names a model of the deck (`models`): the first
/// such word is the model, the words before it are nodes, and the words after
/// it are the first values. `M1 d g s b nch lp wp` has the model `nch`, L=lp
/// and W=wp (golden/NOTES.md, the words before the model name of a MOSFET;
/// decks `q_positional_names`, `q_positional_mix`, `q_two_model_words`).
/// When no word after the fourth node names a model but the fourth word does,
/// the line has three nodes: `M1 d g 0 nch lp` has the model `nch` and L=lp,
/// as the model selector reads it (`Selector::read_line`).
/// `None`: no such word, so the parser's reading, with the last word as the
/// model, stands.
fn reread_mosfet(m: &MOSFETBuilder, text: &str, models: &HashSet<String>) -> Option<MOSFETBuilder> {
    let names = |sp: &Span| models.contains(&text[sp.start..sp.end()].to_ascii_lowercase());
    let at = m.extra_nodes.iter().position(names);
    let three_nodes = at.is_none() && !names(&m.mname) && m.nb.as_ref().is_some_and(names);
    if at.is_none() && !three_nodes {
        return None;
    }
    let mut r = m.clone();
    let words = match at {
        Some(at) => {
            let words = r.extra_nodes.split_off(at + 1);
            r.mname = r.extra_nodes.pop().expect("the model word");
            words
        }
        None => {
            r.mname = r.nb.take().expect("the fourth word");
            std::mem::take(&mut r.extra_nodes)
        }
    };
    // a word is a number as the parser reads a value after the model: a
    // number with an operator after it is an expression
    let values = words.into_iter().chain(once(m.mname)).map(|sp| {
        let word = &text[sp.start..sp.end()];
        let v = match netlist_expr::scan_number_exact(word) {
            Some((x, end, _)) if !word[end..].starts_with(['*', '/', '+', '-']) => {
                ValueBuilder::Num(x)
            }
            _ => ValueBuilder::Expr(sp),
        };
        (sp, v)
    });
    r.positional = values.chain(m.positional.iter().cloned()).collect();
    Some(r)
}

/// Removes from `params[start..]` (the parameters of one element) each
/// parameter that a later one with the same name overrides: the last value
/// of a name wins (golden `elem_dup_kw`).
fn keep_last(params: &mut Vec<ParamDef>, start: usize) {
    let tail = &params[start..];
    let n = tail.len();
    let later = |i: usize| tail[i + 1..].iter().any(|q| q.name == tail[i].name);
    let overridden: Vec<bool> = if n < 2 {
        return;
    } else if n <= 16 {
        // most lines: a few parameters, no repeated name
        if !(0..n).any(later) {
            return;
        }
        (0..n).map(later).collect()
    } else {
        let mut seen = HashSet::with_capacity(n);
        let mut overridden = vec![false; n];
        for i in (0..n).rev() {
            overridden[i] = !seen.insert(tail[i].name);
        }
        if !overridden.contains(&true) {
            return;
        }
        overridden
    };
    let tail = params.split_off(start);
    params.extend(
        tail.into_iter()
            .zip(overridden)
            .filter(|(_, o)| !o)
            .map(|(p, _)| p),
    );
}
