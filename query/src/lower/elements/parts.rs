//! What one element line adds to the arenas of its definition: its pins
//! and parameters, read by type of element, and the interned names of its
//! model or callee, in the order of the module doc of `super` (pins,
//! model, parameters).

use super::super::{kv_param, tref, value_param};
use crate::{
    intern::{Interner, Sym},
    model::{Def, ElemKind, LocIdx, ParamDef},
    text::{keyword_before, keywords, num_token},
};
use netlist_db::{
    Span,
    ast::{KeyValueBuilder, ValueBuilder},
    instance::{
        ControlledKind, ControlledSourceBuilder, InstanceCtxBuilder, MOSFETBuilder, RclBuilder,
        SourceBuilder, gives_no_value,
    },
};
use std::{iter::once, slice};

/// The byte right after the second node token of the R, C or L line `r`
/// (`load` checked that every file is shorter than 4 GiB).
fn nodes_end(r: &RclBuilder) -> u32 {
    r.n2.end() as u32
}

/// What the per-type lowering of an element line gives.
pub(super) struct ElemParts {
    pub(super) kind: ElemKind,
    /// The model name (R, C, L, M, Q, D).
    pub(super) model: Option<Sym>,
    /// The subckt name of an `X` line.
    pub(super) callee: Option<Sym>,
    /// R, C, L: the byte right after the second node token (see
    /// [`Def::rcl_ends`]).
    pub(super) rcl_nodes_end: Option<u32>,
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
pub(super) struct ElemCx<'a> {
    pub(super) syms: &'a mut Interner,
    pub(super) def: &'a mut Def,
    pub(super) text: &'a str,
    pub(super) file: u32,
    /// The line of the element name.
    pub(super) line: u32,
    pub(super) alter: Option<u32>,
}

impl ElemCx<'_> {
    /// Adds the pins and parameters of the element line `ctx` (`reread`:
    /// a MOSFET line read again, see `reread_mosfet`; `wl`: `.option
    /// wl`), and interns its model or callee: the pins first, then the
    /// model, then the parameters.
    pub(super) fn lower(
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

    pub(super) fn sym(&mut self, sp: &Span) -> Sym {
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
