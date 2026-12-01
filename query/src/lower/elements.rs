//! The lowering of the element lines: the pins and parameters of each
//! type of element into the arenas of its definition, the MOSFET line read
//! again with the models of the deck, the last value of a repeated
//! parameter, and the checks of the value texts and PWL points.
//!
//! The names of a line are interned in the order pins, model, parameters,
//! and the element name last: the first appearance of a name gives its
//! spelling in answers, so this order is part of the answers.

use super::{Lower, kv_param, range32, tref, value_param};
use crate::{
    api::Level,
    intern::{Interner, Sym},
    model::{Def, DefId, ElemKind, Element, LocIdx, ParamDef, TextRef},
    text::{
        after_eq, keyword_before, keywords, line_at, num_token, one_line, pwl_values,
        statement_rest,
    },
};
use netlist_db::{
    ParseErrorInner, Pos, Span,
    ast::{KeyValueBuilder, ValueBuilder},
    instance::{
        ControlledKind, ControlledSourceBuilder, CurrentBuilder, InstanceBuilder,
        InstanceCtxBuilder, MOSFETBuilder, RclBuilder, SourceBuilder, VoltageBuilder,
        gives_no_value,
    },
};
use std::{collections::HashSet, iter::once, slice};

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

/// The byte right after the second node token of the R, C or L line `r`
/// (`load` checked that every file is shorter than 4 GiB).
fn nodes_end(r: &RclBuilder) -> u32 {
    r.n2.end() as u32
}

/// What the per-type lowering of an element line gives.
struct ElemParts {
    kind: ElemKind,
    /// The model name (R, C, L, M, Q, D).
    model: Option<Sym>,
    /// The subckt name of an `X` line.
    callee: Option<Sym>,
    /// R, C, L: the byte right after the second node token (see
    /// [`Def::rcl_ends`]).
    rcl_nodes_end: Option<u32>,
}

impl ElemParts {
    /// An element line of type `kind` with no model, callee or R/C/L end.
    fn of(kind: ElemKind) -> Self {
        ElemParts {
            kind,
            model: None,
            callee: None,
            rcl_nodes_end: None,
        }
    }
}

/// What one element line adds to its definition: pins and parameters in
/// the arenas of `def`.
struct ElemCx<'a> {
    syms: &'a mut Interner,
    def: &'a mut Def,
    text: &'a str,
    file: u32,
    /// The line of the element name.
    line: u32,
    alter: Option<u32>,
}

impl ElemCx<'_> {
    /// Adds the pins and parameters of the element line `ctx` (`reread`:
    /// a MOSFET line read again, see [`reread_mosfet`]; `wl`: `.option
    /// wl`), and interns its model or callee: the pins first, then the
    /// model, then the parameters.
    fn lower(
        &mut self,
        ctx: &InstanceCtxBuilder,
        reread: Option<&MOSFETBuilder>,
        wl: bool,
    ) -> ElemParts {
        match ctx {
            // the key of the value is `r=`, `c=` or `l=`
            InstanceCtxBuilder::Resistor(r) => self.rcl_parts(ElemKind::Resistor, "r", r),
            InstanceCtxBuilder::Capacitor(r) => self.rcl_parts(ElemKind::Capacitor, "c", r),
            InstanceCtxBuilder::Inductor(r) => self.rcl_parts(ElemKind::Inductor, "l", r),
            InstanceCtxBuilder::Voltage(v) => {
                self.source_parts(ElemKind::Vsource, [&v.n1, &v.n2], &v.source)
            }
            InstanceCtxBuilder::Current(i) => {
                self.source_parts(ElemKind::Isource, [&i.n1, &i.n2], &i.source)
            }
            InstanceCtxBuilder::MOSFET(m) => self.mosfet_parts(reread.unwrap_or(m), wl),
            InstanceCtxBuilder::BJT(b) => {
                let nodes = [&b.nc, &b.nb, &b.ne].into_iter().chain(&b.ns);
                self.device_parts(
                    ElemKind::Bjt,
                    nodes,
                    &b.mname,
                    b.positional_params(),
                    &b.params,
                )
            }
            InstanceCtxBuilder::Diode(dd) => {
                let nodes = [&dd.nplus, &dd.nminus].into_iter();
                let positional = dd.positional_params();
                self.device_parts(ElemKind::Diode, nodes, &dd.mname, positional, &dd.params)
            }
            InstanceCtxBuilder::Subckt(x) => {
                for n in &x.nodes {
                    self.pin(n);
                }
                let callee = Some(self.sym(&x.cktname));
                self.kvs(&x.params);
                ElemParts {
                    callee,
                    ..ElemParts::of(ElemKind::Instance)
                }
            }
            InstanceCtxBuilder::Unknown {
                r#type,
                nodes,
                params,
            } => {
                for n in nodes {
                    self.pin(n);
                }
                self.kvs(params);
                ElemParts::of(ElemKind::Other(*r#type))
            }
            InstanceCtxBuilder::ControlledSource(e) => self.controlled_parts(e),
            // (it names two inductors, which are elements, and no node)
            InstanceCtxBuilder::MutualInductor(k) => {
                self.kvs(&k.params);
                ElemParts::of(ElemKind::Other(b'k'))
            }
        }
    }

    /// An R, C or L line `r` of type `kind` whose value is named `key`.
    fn rcl_parts(&mut self, kind: ElemKind, key: &str, r: &RclBuilder) -> ElemParts {
        let rcl_nodes_end = Some(nodes_end(r));
        let model = self.rcl(key, r);
        ElemParts {
            model,
            rcl_nodes_end,
            ..ElemParts::of(kind)
        }
    }

    /// A V or I line of type `kind` with the nodes `nodes` and the source
    /// `source`.
    fn source_parts(
        &mut self,
        kind: ElemKind,
        nodes: [&Span; 2],
        source: &SourceBuilder,
    ) -> ElemParts {
        for n in nodes {
            self.pin(n);
        }
        self.source(source);
        ElemParts::of(kind)
    }

    /// A MOSFET line `m` (`wl`: `.option wl`).
    fn mosfet_parts(&mut self, m: &MOSFETBuilder, wl: bool) -> ElemParts {
        for n in [&m.nd, &m.ng, &m.ns].into_iter().chain(&m.nb) {
            self.pin(n);
        }
        for n in &m.extra_nodes {
            self.pin(n);
        }
        let model = Some(self.sym(&m.mname));
        self.mosfet_values(m, wl);
        ElemParts {
            model,
            ..ElemParts::of(ElemKind::Mosfet)
        }
    }

    /// A Q or D line of type `kind`: the nodes `nodes`, the model `mname`,
    /// the numbers after it `positional` and the parameters `params`.
    fn device_parts<'v>(
        &mut self,
        kind: ElemKind,
        nodes: impl Iterator<Item = &'v Span>,
        mname: &Span,
        positional: impl Iterator<Item = (&'static str, &'v Span, &'v ValueBuilder)>,
        params: &[KeyValueBuilder],
    ) -> ElemParts {
        for n in nodes {
            self.pin(n);
        }
        let model = Some(self.sym(mname));
        self.positional(positional);
        self.kvs(params);
        ElemParts {
            model,
            ..ElemParts::of(kind)
        }
    }

    /// An E, F, G or H line `e`: the nodes only. The gain is no node, and
    /// an `F` or `H` line names its controlling sources, which are
    /// elements.
    fn controlled_parts(&mut self, e: &ControlledSourceBuilder) -> ElemParts {
        self.pin(&e.n1);
        self.pin(&e.n2);
        for (p, n) in &e.ctrl_nodes {
            self.pin(p);
            self.pin(n);
        }
        self.kvs(&e.params);
        ElemParts::of(ElemKind::Other(match e.kind {
            ControlledKind::E => b'e',
            ControlledKind::F => b'f',
            ControlledKind::G => b'g',
            ControlledKind::H => b'h',
        }))
    }

    fn sym(&mut self, sp: &Span) -> Sym {
        self.syms.intern(&self.text[sp.start..sp.end()])
    }

    fn pin(&mut self, sp: &Span) {
        let sym = self.sym(sp);
        self.def.pins.push(sym);
    }

    fn kvs(&mut self, kvs: &[KeyValueBuilder]) {
        for kv in kvs {
            let p = kv_param(self.syms, self.text, self.file, kv, self.alter);
            self.def.elem_params.push(p);
        }
    }

    /// The `Sym` of the built-in name `key`. When the deck writes `key`
    /// right before the value token at byte `at` (`R=1k`, and also
    /// `DC 1` when `eq` is false), this spelling is the deck's spelling of
    /// the name (see [`Interner::with_builtins`]).
    fn key_sym(&mut self, key: &str, at: usize, eq: bool) -> Sym {
        match keyword_before(self.text, at, key, eq) {
            Some(word) => self.syms.intern(word),
            None => self.syms.builtin(key),
        }
    }

    /// Adds the parameter `name` whose value is the text `start..end`.
    fn raw(&mut self, name: Sym, start: usize, end: usize, line: u32) {
        self.def.elem_params.push(ParamDef {
            name,
            text: Some(tref(self.file, start, end)),
            num: None,
            loc: LocIdx {
                file: self.file,
                line,
            },
            alter: self.alter,
        });
    }

    /// The pins, the value (as `key`), the numbers after the value and the
    /// parameters of an R, C or L line. Returns the model.
    fn rcl(&mut self, key: &str, r: &RclBuilder) -> Option<Sym> {
        let nodes = [&r.n1, &r.n2];
        let model = r.model.as_ref();
        for n in nodes {
            self.pin(n);
        }
        let model_sym = model.map(|m| self.sym(m));
        if let Some(v) = &r.value {
            let from = model.map_or(nodes[1].end(), |m| m.end());
            // the `key=` parameters: the first spelling of `key`, and the
            // value of the last one (the parser keeps the winning value
            // only, and a keyword value wins over a value after the nodes)
            let mut keys = None;
            // The parser keeps the number, not its text. Find the text: the
            // winning `key=` (the last one), else the token after the nodes
            // (also before the model name of an L line), else the token
            // after the model name. Each can be on a `+` line.
            let found = match *v {
                ValueBuilder::Num(x) => {
                    keys = keywords(self.text, from, key);
                    keys.and_then(|(_, at)| num_token(self.text, at, x))
                        .or_else(|| num_token(self.text, nodes[1].end(), x))
                        .or_else(|| model.and_then(|m| num_token(self.text, m.end(), x)))
                        .map(|r| (r, x))
                }
                ValueBuilder::Expr(sp) => {
                    if keyword_before(self.text, sp.start, key, true).is_some() {
                        keys = keywords(self.text, from, key);
                    }
                    None
                }
            };
            // The name keeps the first spelling of `key=` on the line
            // (`R1 a b R=1k r=2k` gives `R`), else the deck's spelling right
            // before the value, else the built-in one.
            let first_key = keys.map(|((s, e), _)| self.syms.intern(&self.text[s..e]));
            match found {
                Some(((start, end), x)) => {
                    let lines = self.text.as_bytes()[nodes[1].end()..start]
                        .iter()
                        .filter(|&&c| c == b'\n')
                        .count();
                    let name = first_key.unwrap_or_else(|| self.key_sym(key, start, true));
                    self.def.elem_params.push(ParamDef {
                        name,
                        text: Some(tref(self.file, start, end)),
                        num: Some(x),
                        loc: LocIdx {
                            file: self.file,
                            line: nodes[1].line_num.get() + lines as u32,
                        },
                        alter: self.alter,
                    });
                }
                None => {
                    let name = match (first_key, *v) {
                        (Some(name), _) => name,
                        (None, ValueBuilder::Expr(sp)) => self.key_sym(key, sp.start, true),
                        (None, ValueBuilder::Num(_)) => self.syms.builtin(key),
                    };
                    let p = value_param(name, v, self.text, self.file, self.line, None, self.alter);
                    self.def.elem_params.push(p);
                }
            }
        }
        self.positional(r.positional_params());
        self.kvs(&r.params);
        model_sym
    }

    /// The numbers after a model name or a value, by their names, each with
    /// its token as written.
    fn positional<'v>(
        &mut self,
        values: impl Iterator<Item = (&'static str, &'v Span, &'v ValueBuilder)>,
    ) {
        for (name, sp, v) in values {
            // (`OFF` or a lone `+` on a MOSFET line takes a place and gives no value.
            // So does a parameter between the values: its place holds an empty span.)
            if sp.start == sp.end() || gives_no_value(&self.text[sp.start..sp.end()]) {
                continue;
            }
            let name = self.syms.builtin(name);
            self.token(name, sp, v);
        }
    }

    /// The values of a MOSFET line, in its order: an empty place stands for the
    /// next `key=value`. HSPICE assigns the plain numbers first and then the
    /// expressions, each in the order of the line, and the last one stays. So a
    /// plain number gives way to an expression of its name, and a later value of
    /// one name replaces an earlier one here. With `wl` (`.option wl`), the
    /// first value is W and the second L.
    fn mosfet_values(&mut self, m: &MOSFETBuilder, wl: bool) {
        let placed = || {
            m.positional_params().map(move |(n, sp, v)| match n {
                "l" if wl => ("w", sp, v),
                "w" if wl => ("l", sp, v),
                _ => (n, sp, v),
            })
        };
        let is_expr = |v: &ValueBuilder| matches!(v, ValueBuilder::Expr(_));
        let text = self.text;
        let key_text = |kv: &KeyValueBuilder| &text[kv.k.start..kv.k.end()];
        let has_expr = |name: &str| {
            let placed = placed().any(|(n, sp, v)| {
                n.eq_ignore_ascii_case(name)
                    && is_expr(v)
                    && sp.start != sp.end()
                    && !gives_no_value(&text[sp.start..sp.end()])
            });
            placed
                || m.params
                    .iter()
                    .any(|kv| is_expr(&kv.v) && key_text(kv).eq_ignore_ascii_case(name))
        };
        let mut keys = m.params.iter();
        for (name, sp, v) in placed() {
            if sp.start == sp.end() {
                if let Some(kv) = keys.next()
                    && (is_expr(&kv.v) || !has_expr(key_text(kv)))
                {
                    self.kvs(slice::from_ref(kv));
                }
            } else if is_expr(v) || !has_expr(name) {
                self.positional(once((name, sp, v)));
            }
        }
        for kv in keys {
            if is_expr(&kv.v) || !has_expr(key_text(kv)) {
                self.kvs(slice::from_ref(kv));
            }
        }
    }

    /// The source of a V or I line: the DC value as `dc`, the function by
    /// its name (as written) with its arguments as written, the AC
    /// magnitude and phase as `ac` and `acphase`, then the parameters.
    /// [`crate::Netlist::param_text`] gives the arguments on one line.
    fn source(&mut self, src: &SourceBuilder) {
        if let Some((sp, v)) = &src.dc {
            let name = self.key_sym("dc", sp.start, false);
            self.token(name, sp, v);
        }
        if let Some(f) = &src.func {
            let name = self.sym(&f.name);
            self.raw(name, f.args.start, f.args.end(), f.args.line_num.get());
        }
        if let Some((sp, v)) = &src.ac_mag {
            let name = self.key_sym("ac", sp.start, false);
            self.token(name, sp, v);
        }
        if let Some((sp, v)) = &src.ac_phase {
            let name = self.syms.builtin("acphase");
            self.token(name, sp, v);
        }
        self.kvs(&src.params);
    }

    /// Adds the parameter `name` = `v`, whose token is `sp` as written.
    fn token(&mut self, name: Sym, sp: &Span, v: &ValueBuilder) {
        let p = match *v {
            ValueBuilder::Num(x) => ParamDef {
                name,
                text: Some(tref(self.file, sp.start, sp.end())),
                num: Some(x),
                loc: LocIdx {
                    file: self.file,
                    line: sp.line_num.get(),
                },
                alter: self.alter,
            },
            ValueBuilder::Expr(_) => value_param(
                name,
                v,
                self.text,
                self.file,
                sp.line_num.get(),
                None,
                self.alter,
            ),
        };
        self.def.elem_params.push(p);
    }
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
