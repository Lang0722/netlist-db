//! [`Netlist::resolve_element`]: the parameters of an element, each
//! resolved in its scope, then the passes that depend on their values
//! (the line's `scale=`, TC1/TC2, `m`, `.option scale`).

use super::{
    budget::on_big_stack,
    fail::Fail,
    fmt::{cap_caveats, fmt_num},
    graph::Frame,
    path_m::path_m_caveats,
    reasons::{self, OUT_OF_RANGE},
    resolver::{Resolver, Statistical},
    scope::{LastLine, Text, scopes},
    source_t0::source_t0,
};
use crate::{
    Netlist,
    api::{ChainStep, ElementParams, MAX_LIMIT, QueryError, Resolved, StepKind},
    intern::Sym,
    model::{DefId, ElemIdx, ElemKind, LocIdx, ParamDef, ROOT},
    paths::{Want, walk},
    rcl::{RclItem, RclSrc},
};
use std::collections::HashSet;

/// The transient functions of a V/I line.
const SOURCE_FUNCS: [&str; 7] = ["pulse", "sin", "exp", "pwl", "sffm", "am", "pat"];

/// The element parameters that `.option scale` multiplies.
const GEOMETRIC: [&str; 8] = ["w", "l", "ad", "as", "pd", "ps", "area", "pj"];

/// One parameter of an element, as it is read.
struct Item<'n> {
    name: String,
    sym: Option<Sym>,
    src: Src<'n>,
    caveats: Vec<String>,
    /// Where its text is evaluated.
    scope: ItemScope,
}

/// The scope that evaluates the text of an [`Item`].
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum ItemScope {
    /// The scope of the definition that holds the line.
    Line,
    /// An override of an `X` line that binds to a definition: the scope of
    /// the new instance (see [`Text::Override`]).
    NewInstance,
}

enum Src<'n> {
    /// A parameter of the line.
    Param(&'n ParamDef),
    /// A word of the line read as the value (an R/C/L word that names no
    /// visible `.model`), on line `LocIdx`.
    Word(String, LocIdx),
    /// No value, for this reason (the parameter of the line, if any).
    Fail(String, Option<&'n ParamDef>),
    /// A value that HSPICE gives with no text, described.
    Builtin(f64, &'static str),
    /// The DC value of a source with none: its function at t=0, with a
    /// `TD=` of the line.
    SourceT0(&'n ParamDef, Option<&'n ParamDef>),
}

impl<'n> Item<'n> {
    fn param(net: &Netlist, p: &'n ParamDef) -> Self {
        Item {
            name: net.syms.name(p.name).to_owned(),
            sym: Some(p.name),
            src: Src::Param(p),
            caveats: Vec::new(),
            scope: ItemScope::Line,
        }
    }

    /// An item named by the built-in name `name` (lowercase).
    fn named(net: &Netlist, name: &str, src: Src<'n>) -> Self {
        Item {
            name: name.to_owned(),
            sym: net.syms.get(name),
            src,
            caveats: Vec::new(),
            scope: ItemScope::Line,
        }
    }
}

impl<'n> From<RclItem<'n>> for Item<'n> {
    fn from(it: RclItem<'n>) -> Self {
        Item {
            name: it.name,
            sym: it.sym,
            src: match it.src {
                RclSrc::Param(p) => Src::Param(p),
                RclSrc::Word(w, loc) => Src::Word(w, loc),
                RclSrc::Fail(why, p) => Src::Fail(why, p),
            },
            caveats: it.caveats,
            scope: ItemScope::Line,
        }
    }
}

/// The items of an element, its model and the caveats on the element.
struct ElementItems<'n> {
    items: Vec<Item<'n>>,
    model: Option<Sym>,
    caveats: Vec<String>,
}

/// The resolved parameters of an element (`syms[i]` is the name of
/// `out[i]`), for the passes that depend on their values.
struct Values<'a> {
    kind: ElemKind,
    syms: &'a [Option<Sym>],
    out: &'a mut [Resolved],
}

impl Values<'_> {
    /// The index of the parameter named `s`.
    fn at(&self, s: Option<Sym>) -> Option<usize> {
        let n = self.out.len();
        s.and_then(|s| self.syms.iter().position(|&t| t == Some(s)))
            .filter(|&i| i < n)
    }
}

impl Netlist {
    /// The parameters of the element at `path` (a device or an `X` line),
    /// each resolved in the scope of the definition that holds it (the
    /// overrides of an `X` line in the scope of the instance it makes,
    /// golden `ovr_scope_local`): the R/C/L value as `r`/`c`/`l` (the
    /// element's own value, times its `scale=`, golden `src_delay_scale`,
    /// `elem_scale_cl`; the `.op` listing prints R/m under an instance with
    /// `m`), the `dc`, function, `ac` and `acphase` of a source, and every
    /// `key=value`. An `X`-line override that a definition above the new
    /// instance beats (GLOBAL, golden `nested_global`) keeps its own value,
    /// with a caveat that gives the value the instance uses.
    ///
    /// R/C/L: the tokens after the nodes are read as `crate::rcl` reads
    /// them (a word is a model only when a `.model` card of that name is
    /// visible, golden `res_model`). TC1/TC2 at a temperature other than
    /// TNOM give a caveat with the temperature-adjusted value that `.op`
    /// prints.
    ///
    /// Sources: with no DC value, `dc` is the value of the function at
    /// t=0 (golden `src_fn_nodc`, `src_sin_t0`, `src_delay_scale`, `pwl_*`:
    /// PULSE, EXP, SFFM their first argument, SIN offset + amplitude ×
    /// sin(phase), PWL its value at t=0, AM 0), with a caveat; other
    /// functions are unresolved. With no DC value and no function it is 0.
    /// An AC magnitude with no phase has the phase 0
    /// (`src_ac_default_phase`).
    pub fn resolve_element(&self, path: &str) -> Result<ElementParams, QueryError> {
        on_big_stack(|| self.resolve_element_here(path).map(|(ep, _)| ep))?
    }

    /// [`Netlist::resolve_element`], and the work of the call (see
    /// `super::budget::Work`).
    #[cfg(test)]
    pub(crate) fn resolve_element_work(
        &self,
        path: &str,
    ) -> Result<(ElementParams, u64), QueryError> {
        on_big_stack(|| self.resolve_element_here(path))?
    }

    fn resolve_element_here(&self, path: &str) -> Result<(ElementParams, u64), QueryError> {
        let w = walk(self, path, Want::Element)?;
        let Some((holder, i)) = w.element() else {
            return Err(QueryError::BadArgument(
                "the path is empty: it names the root, not an element".to_owned(),
            ));
        };
        let e = &self.defs[holder.idx()].elements[i];
        let mut caveats = w.caveats.clone();
        match e.kind {
            ElemKind::Other(_) => caveats.push(
                "element type not parsed: its node list and its parameters are not trusted"
                    .to_owned(),
            ),
            ElemKind::Instance if w.binding().is_none() => caveats.push(format!(
                "no definition of subckt `{}` is visible on this path (diagnostic `unresolved_subckt`)",
                e.callee.map_or("", |c| self.syms.name(c))
            )),
            _ => {}
        }
        caveats.extend(self.path_caveats(&w));
        caveats.extend(self.alter_caveats(&w));
        // an `X` line's overrides are evaluated in the scope of the
        // instance it makes (one level below the line)
        let last = if e.kind == ElemKind::Instance && w.binding().is_some() {
            LastLine::Instance
        } else {
            LastLine::Holder
        };
        let mut r = Resolver::new(self, scopes(self, &w, last));
        let k = r.last_level() - usize::from(last == LastLine::Instance);
        caveats.extend(path_m_caveats(&mut r, k));
        let items = self.element_items(holder, i, last);
        caveats.extend(items.caveats);
        let total = items.items.len();
        let syms: Vec<Option<Sym>> = items.items.iter().map(|it| it.sym).collect();
        let mut out: Vec<Resolved> = items
            .items
            .into_iter()
            .take(MAX_LIMIT)
            .map(|it| resolve_with_shadow(&mut r, it, k, last, &w.path))
            .collect();
        let mut values = Values {
            kind: e.kind,
            syms: &syms,
            out: &mut out,
        };
        self.apply_line_scale(&mut values);
        self.tc_caveats(&mut r, &mut values);
        self.m_caveat(&mut values);
        self.option_scale_caveats(&mut values);
        // `.dc v1 0 1 0.1`: the DC value of a top-level source is swept
        if matches!(e.kind, ElemKind::Vsource | ElemKind::Isource)
            && holder == ROOT
            && !self.swept.is_empty()
            && let Some(dc) = out.iter_mut().find(|p| p.name == "dc")
        {
            dc.caveats.extend(self.swept_caveats(e.name));
        }
        for p in &mut out {
            // `1e300 scale=1e10`, a PWL of huge values
            if p.value.is_some_and(|v| !v.is_finite()) {
                p.value = None;
                p.unresolved = Some(OUT_OF_RANGE.to_owned());
            }
            cap_caveats(&mut p.caveats);
        }
        cap_caveats(&mut caveats);
        let ep = ElementParams {
            path: w.path,
            kind: e.kind.name().to_owned(),
            model: items.model.map(|m| self.syms.name(m).to_owned()),
            params: out,
            params_total: total,
            caveats,
        };
        Ok((ep, r.work()))
    }

    /// The items of element `i` of `holder` by the kind of the element.
    /// `last`: whether the scopes go on into the instance that an `X` line
    /// makes (see [`Netlist::x_items`]).
    fn element_items(&self, holder: DefId, i: ElemIdx, last: LastLine) -> ElementItems<'_> {
        let d = &self.defs[holder.idx()];
        let e = &d.elements[i];
        let params = d.element_params(e);
        let (items, model, caveats) = match e.kind {
            ElemKind::Resistor | ElemKind::Capacitor | ElemKind::Inductor => {
                let reading = self.read_rcl(holder, i);
                let items = reading.items.into_iter().map(Item::from).collect();
                (items, reading.model, reading.caveats)
            }
            ElemKind::Vsource | ElemKind::Isource => (self.source_items(params), None, Vec::new()),
            ElemKind::Instance => (self.x_items(params, last), e.model, Vec::new()),
            ElemKind::Other(_) => {
                let items = params
                    .iter()
                    .map(|p| Item {
                        src: Src::Fail(
                            "element type not parsed: its parameters are not resolved".to_owned(),
                            Some(p),
                        ),
                        ..Item::param(self, p)
                    })
                    .collect();
                (items, None, Vec::new())
            }
            _ => (
                params.iter().map(|p| Item::param(self, p)).collect(),
                e.model,
                Vec::new(),
            ),
        };
        ElementItems {
            items,
            model,
            caveats,
        }
    }

    /// The parameters of an `X` line. An override is evaluated in the scope
    /// of the instance that the line makes (with [`LastLine::Instance`]:
    /// the line binds to a definition on this path), with the overridden
    /// name itself from the line's scope (see [`Text`]); `m` in the line's
    /// scope (golden `ovr_scope_more_local`). With no binding, the scope of
    /// an override is not known: only a number has a value.
    fn x_items<'n>(&'n self, params: &'n [ParamDef], last: LastLine) -> Vec<Item<'n>> {
        let m = self.syms.get("m");
        params
            .iter()
            .map(|p| {
                let item = Item::param(self, p);
                if Some(p.name) == m || p.num.is_some() {
                    item
                } else if last == LastLine::Instance {
                    Item {
                        scope: ItemScope::NewInstance,
                        ..item
                    }
                } else {
                    Item {
                        src: Src::Fail(
                            "the subckt that the line calls has no visible definition on this path, and HSPICE evaluates an override in the scope of the new instance: not resolved".to_owned(),
                            Some(p),
                        ),
                        ..item
                    }
                }
            })
            .collect()
    }

    /// The parameters of a V/I line: `dc` first (from the function at t=0,
    /// or 0, when the line has none), then the others in order, with
    /// `acphase` 0 after an `ac` with no phase.
    fn source_items<'n>(&'n self, params: &'n [ParamDef]) -> Vec<Item<'n>> {
        let sym = |n: &str| self.syms.get(n);
        let (dc, ac, acphase, td) = (sym("dc"), sym("ac"), sym("acphase"), sym("td"));
        let is_func = |p: &ParamDef| {
            let n = self.syms.name(p.name);
            SOURCE_FUNCS.iter().any(|f| f.eq_ignore_ascii_case(n)) && !self.after_eq(p)
        };
        let func = params.iter().find(|p| is_func(p));
        let mut items = Vec::with_capacity(params.len() + 2);
        match (params.iter().find(|p| Some(p.name) == dc), func) {
            (Some(p), _) => items.push(Item::param(self, p)),
            (None, Some(f)) => {
                let td = params.iter().find(|p| Some(p.name) == td);
                items.push(Item::named(self, "dc", Src::SourceT0(f, td)));
            }
            (None, None) => items.push(Item {
                caveats: vec![
                    "the line has no DC value and no function: its DC value is 0, as in SPICE (not probed)"
                        .to_owned(),
                ],
                ..Item::named(self, "dc", Src::Builtin(0.0, "0 (no DC value on the line)"))
            }),
        }
        let has_phase = params.iter().any(|p| Some(p.name) == acphase);
        let has_dc = params.iter().any(|p| Some(p.name) == dc);
        for p in params {
            if Some(p.name) == dc {
                continue;
            }
            if is_func(p) {
                let fname = self.syms.name(p.name);
                let why = if has_dc {
                    format!(
                        "a {fname} waveform has no single value: `.op` uses the DC value of the line (golden `src_forms`)"
                    )
                } else {
                    format!(
                        "a {fname} waveform has no single value: with no DC value on the line, `dc` is its value at t=0"
                    )
                };
                items.push(Item {
                    src: Src::Fail(why, Some(p)),
                    ..Item::param(self, p)
                });
                continue;
            }
            items.push(Item::param(self, p));
            if Some(p.name) == ac && !has_phase {
                // golden `src_ac_default_phase`
                items.push(Item::named(
                    self,
                    "acphase",
                    Src::Builtin(0.0, "0 (no AC phase on the line: the default)"),
                ));
            }
        }
        // the parts of the source have fixed names, whatever the
        // deck's spelling (`DC 1`)
        for it in &mut items {
            for (name, sym) in [("dc", dc), ("ac", ac), ("acphase", acphase)] {
                if it.sym.is_some() && it.sym == sym {
                    name.clone_into(&mut it.name);
                }
            }
        }
        items
    }

    /// The R/C/L value with the line's `scale=`, which multiplies it:
    /// `.option list` `res eff`, `cap eff`, `ind eff` and the `.op` values
    /// (golden `src_delay_scale`, `elem_scale_cl`). The chain of the scale
    /// follows the value's.
    fn apply_line_scale(&self, v: &mut Values<'_>) {
        let Some(vi) = self.rcl_value(v) else { return };
        let Some(si) = v.at(self.syms.get("scale")) else {
            return;
        };
        let out = &mut *v.out;
        let Some(x) = out[vi].value else { return };
        match out[si].value {
            Some(s) if s != 1.0 => {
                out[vi].value = Some(x * s);
                out[vi].caveats.push(format!(
                    "the line's `scale={s}` multiplies the value as written ({}): HSPICE's effective value is {} (golden `src_delay_scale`, `elem_scale_cl`)",
                    fmt_num(x),
                    fmt_num(x * s)
                ));
                let more: Vec<ChainStep> = out[si].chain.clone();
                let room = MAX_LIMIT.saturating_sub(out[vi].chain.len());
                out[vi].chain.extend(more.into_iter().take(room));
            }
            Some(_) => {}
            None => {
                let why = out[si].unresolved.clone().unwrap_or_default();
                out[vi].value = None;
                out[vi].unresolved = Some(format!(
                    "HSPICE multiplies the value by the line's `scale=`, which has no value: {why}"
                ));
            }
        }
    }

    /// The index of the R/C/L value `r`, `c` or `l` among `v`.
    fn rcl_value(&self, v: &Values<'_>) -> Option<usize> {
        v.at(self.syms.get(rcl_key(v.kind)?))
    }

    /// The caveat on an R/C/L value with TC1/TC2 at a temperature other
    /// than TNOM: the temperature-adjusted value that `.op` uses, and the
    /// runs and sweeps that change the temperature.
    fn tc_caveats(&self, r: &mut Resolver<'_>, v: &mut Values<'_>) {
        let Some(vi) = self.rcl_value(v) else { return };
        let key = rcl_key(v.kind).expect("an R, C or L value");
        let tc = |name: &str| v.at(self.syms.get(name)).map(|i| &v.out[i]);
        let (tc1, tc2, dtemp) = (tc("tc1"), tc("tc2"), tc("dtemp"));
        let set = |t: Option<&Resolved>| t.is_some_and(|t| t.value != Some(0.0));
        if !set(tc1) && !set(tc2) {
            return;
        }
        let mut caveats = Vec::new();
        let temp = r.temperature().value;
        let tn = r.tnom();
        // `dtemp=` on the line: the element is that much warmer
        let (dtemp, shown) = match dtemp.map(|d| d.value) {
            None => (Some(0.0), String::new()),
            Some(Some(d)) => (Some(d), format!(" + DTEMP {d}")),
            Some(None) => (None, " + DTEMP (not resolved)".to_owned()),
        };
        if let Ok(t) = temp
            && dtemp.is_none_or(|d| t + d != tn)
        {
            let coef = |t: Option<&Resolved>| t.map_or(Some(0.0), |t| t.value);
            let adjusted = match (v.out[vi].value, coef(tc1), coef(tc2), dtemp) {
                (Some(x), Some(a), Some(b), Some(d)) => {
                    let dt = t + d - tn;
                    format!(" = {}", fmt_num(x * (1.0 + a * dt + b * dt * dt)))
                }
                _ => String::new(),
            };
            caveats.push(format!(
                "TC1/TC2 are set and the temperature is {t}{shown} (TNOM {tn}): HSPICE's `.op` uses {key}*(1 + TC1*dT + TC2*dT^2){adjusted} at that temperature; this value is the one at TNOM (golden `res_tc_positional`, `cl_tc_positional`, `rcl_param_tc`; TNOM from `.option tnom`, `dtemp=` and `scale=`: golden `tc_tnom_dtemp`)"
            ));
            caveats.extend(self.temp_alter_caveats());
            caveats.extend(self.option_alter_caveats("tnom"));
        }
        // a sweep of the temperature changes the value, also from TNOM
        caveats.extend(
            ["temp", "temper"]
                .iter()
                .filter_map(|t| self.syms.get(t))
                .flat_map(|t| self.swept_caveats(t)),
        );
        v.out[vi].caveats.extend(caveats);
    }

    /// The caveat on an `m` of zero or less of a device or an `X` line.
    fn m_caveat(&self, v: &mut Values<'_>) {
        if matches!(
            v.kind,
            ElemKind::Vsource | ElemKind::Isource | ElemKind::Other(_)
        ) {
            return;
        }
        if let Some(i) = v.at(self.syms.get("m"))
            && v.out[i].value.is_some_and(|m| m <= 0.0)
        {
            v.out[i].caveats.push(
                "HSPICE rejects a multiplier of zero or less on an instance path (golden `elem_m_zero`, `hier_m_zero`, `m_expr_zero`; diagnostic `m_not_positive`)"
                    .to_owned(),
            );
        }
    }

    /// The caveat of each geometric parameter of a device when `.option
    /// scale` is set: HSPICE multiplies it, and the value is as written.
    fn option_scale_caveats(&self, v: &mut Values<'_>) {
        let scale = self.syms.get("scale").and_then(|s| {
            self.options
                .iter()
                .rfind(|p| p.name == s && p.alter.is_none())
        });
        let Some(p) = scale else { return };
        if p.num == Some(1.0)
            || matches!(
                v.kind,
                ElemKind::Vsource | ElemKind::Isource | ElemKind::Instance | ElemKind::Other(_)
            )
        {
            return;
        }
        for name in GEOMETRIC {
            // an inductor's `l` is its inductance, not a length
            if v.kind == ElemKind::Inductor && name == "l" {
                continue;
            }
            if let Some(i) = v.at(self.syms.get(name)) {
                v.out[i].caveats.push(format!(
                    "`.option scale` is set ({}): HSPICE multiplies this geometric parameter by it; the value here is as written",
                    self.loc_string(p.loc)
                ));
                v.out[i].caveats.extend(self.option_alter_caveats("scale"));
            }
        }
    }
}

/// The name of the value of an R, C or L line.
fn rcl_key(kind: ElemKind) -> Option<&'static str> {
    match kind {
        ElemKind::Resistor => Some("r"),
        ElemKind::Capacitor => Some("c"),
        ElemKind::Inductor => Some("l"),
        _ => None,
    }
}

/// The answer for `item` at level `k` (see [`resolve_item`]), with the
/// caveat of an override that a definition above the new instance beats
/// (GLOBAL); the override text and the winning value can share a caveat
/// (an `.alter` or a sweep of a top-level `.param`).
fn resolve_with_shadow(
    r: &mut Resolver<'_>,
    item: Item<'_>,
    k: usize,
    last: LastLine,
    path: &str,
) -> Resolved {
    let shadow = match (&item.src, item.sym) {
        (Src::Param(p), Some(s)) if last == LastLine::Instance && Some(s) != r.m() => {
            shadowed(r, k + 1, s, p)
        }
        _ => Vec::new(),
    };
    let mut res = resolve_item(r, item, k, path);
    let known: HashSet<String> = res.caveats.iter().cloned().collect();
    res.caveats
        .extend(shadow.into_iter().filter(|c| !known.contains(c)));
    res
}

/// The caveat of the override `p` of `n` on the `X` line that makes
/// level `level`, when another definition wins there: under GLOBAL a
/// definition above the new instance beats the override (golden
/// `parhier_global`, `nested_global`), so the instance does not use
/// the override's value. The caveats of the value that the instance
/// uses follow (a sweep or an `.alter` change of the winning top-level
/// `.param`).
fn shadowed(r: &mut Resolver<'_>, level: usize, n: Sym, p: &ParamDef) -> Vec<String> {
    let Some(c) = r.find(level, n) else {
        return Vec::new();
    };
    if std::ptr::eq(c.p, p) {
        return Vec::new();
    }
    let net = r.net();
    let name = net.syms.name(n);
    let at = &r.scope(c.level).path;
    let what = match c.kind {
        StepKind::GlobalParam => "the top-level `.param`".to_owned(),
        StepKind::LocalParam => format!("the body `.param` of `{at}`"),
        StepKind::SubcktDefault => format!("the `.subckt` default of `{at}`"),
        _ => format!("the `X`-line override of `{at}`"),
    };
    let val = r.resolve(level, n);
    let used = reasons::shadow_used(name, val.value.as_ref().map_err(Fail::reason));
    let mut out = vec![reasons::override_shadowed(
        &what,
        name,
        &net.param_shown(c.p),
        &net.loc_string(c.p.loc),
        &used,
        &r.scope(level).path,
    )];
    out.extend(r.node_caveats(val.node));
    out
}

/// The answer for the element parameter `item`, at level `k` (the scope
/// of the element; an `X`-line override at `k + 1`, see [`Text`]), for
/// the element at `path`.
fn resolve_item(r: &mut Resolver<'_>, item: Item<'_>, k: usize, path: &str) -> Resolved {
    let net = r.net();
    let step = |text: String, value: &Result<f64, String>, loc: Option<LocIdx>| ChainStep {
        kind: StepKind::ElementParam,
        scope: path.to_owned(),
        name: item.name.clone(),
        text,
        value: value.as_ref().ok().copied(),
        loc: loc.map(|l| net.loc(l)),
    };
    let (value, root, mut frame) = match &item.src {
        Src::Param(p) => {
            let (level, text) = match (item.scope, item.sym) {
                (ItemScope::NewInstance, Some(s)) => (k + 1, Text::Override(s)),
                _ => (k, Text::Body),
            };
            let (value, frame) = r.eval_param(p, level, Statistical::Rejected, text);
            let value = value.map_err(Fail::into_reason);
            let root = step(net.param_shown(p), &value, Some(p.loc));
            (value, Some(root), frame)
        }
        Src::Word(text, loc) => {
            let (value, frame) = r.eval_text(text, k, &[], Statistical::Rejected, Text::Body);
            let value = value.map_err(Fail::into_reason);
            let root = step(text.clone(), &value, Some(*loc));
            (value, Some(root), frame)
        }
        Src::Fail(why, p) => {
            let value = Err(why.clone());
            let root = p.map(|p| step(net.param_shown(p), &value, Some(p.loc)));
            (value, root, Frame::default())
        }
        Src::Builtin(v, text) => {
            let value = Ok(*v);
            let root = ChainStep {
                kind: StepKind::Builtin,
                ..step((*text).to_owned(), &value, None)
            };
            (value, Some(root), Frame::default())
        }
        Src::SourceT0(func, td) => {
            let (value, mut frame) = r.collect(|r| source_t0(r, func, *td, k));
            let fname = net.syms.name(func.name);
            frame.caveats.push(reasons::source_t0(fname));
            let root = ChainStep {
                name: fname.to_owned(),
                ..step(net.param_shown(func), &value, Some(func.loc))
            };
            (value, Some(root), frame)
        }
    };
    frame.caveats.extend(item.caveats);
    r.answer(item.name, value, root, &frame)
}
