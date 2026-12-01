//! The resolution of the names of one path, for one call: which
//! definition of a name wins at a level, and the value of a name, a text
//! or a function call, with the nodes of the definitions that gave it.
//!
//! The scopes of a path are its levels: level 0 is the top level, level `j`
//! the instance at the `j`-th place of the path (see
//! [`super::scope::scopes`]). At level `j` a name can have three
//! definitions, tried in this order: the override on the `X` line that
//! makes the instance (`I`), a `.param` in the body of its definition
//! (`L`) and a default on its `.subckt` line (`D`), all evaluated at level
//! `j`; in the text of `I`, the overridden name itself is looked up at
//! level `j-1` (golden `ovr_scope_local`, `ovr_self_local`). At the top
//! level only `.param` lines count. GLOBAL (HSPICE's default) tries the
//! levels from the top level down, LOCAL from the instance up; the first
//! definition found wins (golden/NOTES.md: `parhier_*`, `nested_global`,
//! `nested_local`, `inherit`, `inherit_local`). In one scope the last
//! definition of a name wins, also one after the use (golden `dup_param`,
//! `func_redef`); a file or `.lib` section read twice counts at each place
//! it is read (`inc_once_param_only`, `inc_twice_param_only`,
//! `lib_*_param_only`), which the model keeps in document order. The names
//! in the winning text are resolved at the level it is evaluated in, not
//! where the name is used (golden `pe_scope_local`). Functions are looked
//! up by `super::funcs`.

use super::{
    budget::Budget,
    fail::{DefKey, Fail, Taint},
    fmt::{quote, short_numbers},
    funcs::{Ctx, Found, FuncLookup},
    graph::{Frame, Graph, Val},
    index::{DefAt, ListIndex},
    reasons::{
        self, BRACES, COMMENT_LINE, DOLLAR, NO_VALUE, TEMP_USES_TEMPER, TEMPER_DEFAULT,
        TEMPER_DEFAULT_STEP, TOO_DEEP, TOO_MUCH,
    },
    scope::{Scope, Text},
};
use crate::{
    Netlist,
    api::{ChainStep, Resolved, StepKind},
    intern::Sym,
    model::{FuncDef, ParamDef, Parhier, ROOT},
    names::suggest,
    rejects::statistical,
    text::{QuoteFault, quote_fault},
};
use netlist_expr::{Caveat, Env, EvalError, Expr};
use std::collections::HashMap;

/// Whether a text may call a statistical function directly: HSPICE
/// rejects one in an expression of an element line or of a `.model` card
/// (golden `stat_direct`, `stat_in_mos`, card kit deck `c_stat_direct`).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(super) enum Statistical {
    Allowed,
    Rejected,
}

/// The definition of a name that wins at some level.
#[derive(Clone, Copy)]
pub(super) struct Cand<'n> {
    pub(super) kind: StepKind,
    /// The level whose scope holds the definition, where its text is
    /// evaluated.
    pub(super) level: usize,
    /// Its place in its list.
    pub(super) at: DefAt,
    pub(super) p: &'n ParamDef,
}

impl Cand<'_> {
    /// The identity of its evaluation.
    fn key(&self) -> DefKey {
        DefKey {
            at: self.at,
            level: self.level,
        }
    }
}

/// The values computed in one call.
#[derive(Default)]
struct Memo {
    /// By (level, name).
    by_name: HashMap<(usize, Sym), Val>,
    /// By (definition, level of evaluation).
    by_def: HashMap<DefKey, Val>,
    /// By (level of the definition, function, the bits of the arguments).
    by_call: HashMap<(usize, Sym, Vec<u64>), Val>,
    /// The circuit temperature.
    temp: Option<Val>,
}

/// A definition being evaluated.
#[derive(Debug, Clone, Copy)]
struct Entered {
    key: DefKey,
    name: Sym,
    /// An `X`-line override.
    is_override: bool,
}

/// The evaluations in progress, outermost first: a definition met again
/// is a cycle, a function called again calls itself.
#[derive(Default)]
struct EvalStack {
    names: Vec<Entered>,
    /// The functions being called (level of the definition, name).
    calls: Vec<(usize, Sym)>,
}

impl EvalStack {
    /// The names and functions being evaluated.
    fn depth(&self) -> usize {
        self.names.len() + self.calls.len()
    }

    /// Where the definition `key` is being evaluated, if it is.
    fn position(&self, key: DefKey) -> Option<usize> {
        self.names.iter().position(|e| e.key == key)
    }

    /// The cycle of the evaluations from `at` on: its names, and the
    /// override where it closes. src/eval.rs computes the values passed on
    /// a line in the order of the line, so the cycle closes at the first
    /// one on the line (the overrides at one level are of one `X` line):
    /// of the level of the outermost override of the cycle.
    fn cycle(&self, at: usize) -> (Vec<Sym>, Option<DefKey>) {
        let cycle = &self.names[at..];
        let closes_at = cycle.iter().find(|e| e.is_override).map(|outer| {
            let level = outer.key.level;
            cycle
                .iter()
                .filter(|e| e.is_override && e.key.level == level)
                .map(|e| e.key)
                .min_by_key(|k| k.at.pos)
                .expect("one override")
        });
        (cycle.iter().map(|e| e.name).collect(), closes_at)
    }
}

/// The resolution of the names of one path, for one call.
pub(super) struct Resolver<'n> {
    net: &'n Netlist,
    scopes: Vec<Scope>,
    /// The `Sym` of `m` (not a subckt parameter on an `X` line).
    m: Option<Sym>,
    budget: Budget,
    index: ListIndex<'n>,
    funcs: FuncLookup<'n>,
    memo: Memo,
    stack: EvalStack,
    graph: Graph,
}

impl<'n> Resolver<'n> {
    pub(super) fn new(net: &'n Netlist, scopes: Vec<Scope>) -> Self {
        Resolver {
            net,
            scopes,
            m: net.syms.get("m"),
            budget: Budget::default(),
            index: ListIndex::new(net),
            funcs: FuncLookup::default(),
            memo: Memo::default(),
            stack: EvalStack::default(),
            graph: Graph::default(),
        }
    }

    pub(super) fn net(&self) -> &'n Netlist {
        self.net
    }

    /// The scope of level `j`.
    pub(super) fn scope(&self, j: usize) -> &Scope {
        &self.scopes[j]
    }

    /// The deepest level of the path.
    pub(super) fn last_level(&self) -> usize {
        self.scopes.len() - 1
    }

    /// The `Sym` of `m`, if the deck has the name.
    pub(super) fn m(&self) -> Option<Sym> {
        self.m
    }

    /// The work of the call so far (see `super::budget::Work`).
    pub(super) fn work(&self) -> u64 {
        self.budget.work.get()
    }

    /// The function lookup, and the view of the path it reads.
    fn lookup(&mut self) -> (&mut FuncLookup<'n>, Ctx<'_, 'n>) {
        let cx = Ctx {
            net: self.net,
            scopes: &self.scopes,
            index: &self.index,
            budget: &self.budget,
        };
        (&mut self.funcs, cx)
    }

    /// The answer for `name` (see [`Graph::answer`]).
    pub(super) fn answer(
        &self,
        name: String,
        value: Result<f64, String>,
        root: Option<ChainStep>,
        frame: &Frame,
    ) -> Resolved {
        self.graph.answer(name, value, root, frame)
    }

    /// Runs `f` in a frame of its own, and gives the frame.
    pub(super) fn collect<T>(&mut self, f: impl FnOnce(&mut Self) -> T) -> (T, Frame) {
        self.graph.open();
        let out = f(self);
        (out, self.graph.close())
    }

    /// The definition of `n` at level `j` alone: `I`, then `L`, then `D`;
    /// the last one of each kind.
    fn at_level(&self, j: usize, n: Sym) -> Option<Cand<'n>> {
        let work = &self.budget.work;
        let s = &self.scopes[j];
        let cand = |kind, (at, p)| Cand {
            kind,
            level: j,
            at,
            p,
        };
        if let Some((holder, i)) = s.x
            && Some(n) != self.m
            && let Some(found) = self.index.override_of(work, holder, i, n)
        {
            // evaluated in the new instance's scope (golden
            // `ovr_scope_local`, `ovr_scope_child_global`)
            return Some(cand(StepKind::InstanceOverride, found));
        }
        if let Some(found) = self.index.local_param(work, s.def, n) {
            let kind = if s.def == ROOT {
                StepKind::GlobalParam
            } else {
                StepKind::LocalParam
            };
            return Some(cand(kind, found));
        }
        self.index
            .default(work, s.def, n)
            .map(|found| cand(StepKind::SubcktDefault, found))
    }

    /// The definition of `n` that wins at level `k`: GLOBAL tries levels
    /// `0..=k`, LOCAL `k..=0`.
    pub(super) fn find(&self, k: usize, n: Sym) -> Option<Cand<'n>> {
        match self.net.parhier {
            Parhier::Global => (0..=k).find_map(|j| self.at_level(j, n)),
            Parhier::Local => (0..=k).rev().find_map(|j| self.at_level(j, n)),
        }
    }

    /// The value of `n` at level `k`: a memoized value, else the value of
    /// the definition that wins, evaluated, with the caveats of the
    /// definition, recorded as a node, and memoized when it does not
    /// depend on where the evaluation started (see [`Taint`]).
    pub(super) fn resolve(&mut self, k: usize, n: Sym) -> Val {
        self.budget.work.step(1);
        if let Some(v) = self.memo.by_name.get(&(k, n)) {
            return v.memoized();
        }
        let Some(c) = self.find(k, n) else {
            let why = reasons::undefined(self.net, self.net.syms.name(n));
            let v = Val::plain(Err(Fail::Reason(why)));
            self.memo.by_name.insert((k, n), v.clone());
            return v;
        };
        let key = c.key();
        if let Some(v) = self.memo.by_def.get(&key) {
            let v = v.memoized();
            self.memo.by_name.insert((k, n), v.clone());
            return v;
        }
        if let Some(at) = self.stack.position(key) {
            // not memoized: each name in the cycle gets this reason
            return self.cycle(at, n);
        }
        let (value, mut frame) = self.evaluate(c, n);
        frame.caveats.extend(self.definition_caveats(c, n));
        let v = self.record(c, n, value, frame);
        if v.taint.memoizable(v.value.is_ok()) {
            self.memo.by_def.insert(key, v.memoized());
            self.memo.by_name.insert((k, n), v.memoized());
        }
        v
    }

    /// The value of the cycle that `n` closes, met again at place `at` of
    /// the stack.
    fn cycle(&self, at: usize, n: Sym) -> Val {
        let (mut names, closes_at) = self.stack.cycle(at);
        names.push(n);
        let names: Vec<&str> = names.iter().map(|&s| self.net.syms.name(s)).collect();
        Val {
            taint: Taint::CYCLE,
            ..Val::plain(Err(Fail::Cycle {
                why: reasons::cycle(&names),
                closes_at,
            }))
        }
    }

    /// The value of the text of `c`, the definition of `n`. A value passed
    /// whose text leads back to it through other names (`a='c*k'` with
    /// `.param c='a*3'`), so that the cycle closes at it, is computed, as a
    /// whole, one level up. This is the measured rule (decks
    /// `q_cycle_pass_*`, `q_cycle_text_*`), as src/eval.rs reads it. The
    /// frame has what both evaluations met.
    fn evaluate(&mut self, c: Cand<'n>, n: Sym) -> (Result<f64, Fail>, Frame) {
        let key = c.key();
        let is_override = c.kind == StepKind::InstanceOverride;
        self.stack.names.push(Entered {
            key,
            name: n,
            is_override,
        });
        let stat = if is_override {
            Statistical::Rejected
        } else {
            Statistical::Allowed
        };
        let text = match c.kind {
            StepKind::InstanceOverride => Text::Override(n),
            StepKind::LocalParam | StepKind::SubcktDefault => Text::Default(n),
            _ => Text::Body,
        };
        let (mut value, mut frame) = self.eval_param(c.p, c.level, stat, text);
        if let Err(Fail::Cycle {
            closes_at: Some(at),
            ..
        }) = &value
            && *at == key
            && c.level > 0
        {
            let met = frame.taint;
            (value, frame) = self.eval_param(c.p, c.level - 1, stat, Text::Body);
            frame.taint.merge(met);
        }
        self.stack.names.pop();
        (value, frame)
    }

    /// The caveats of the definition `c` of `n` that do not come from its
    /// text: the `.alter` blocks and the sweeps that change it.
    fn definition_caveats(&self, c: Cand<'n>, n: Sym) -> Vec<String> {
        let net = self.net;
        let name = net.syms.name(n);
        // under LOCAL a definition below the top level wins in every run
        // over a top-level `.param` of an `.alter` block
        let alters = if net.parhier == Parhier::Local && c.level > 0 {
            Vec::new()
        } else {
            self.index.alter_params(n)
        };
        let mut out: Vec<String> = alters
            .into_iter()
            .map(|(a, at)| reasons::param_altered(name, a, &net.loc_string(at)))
            .collect();
        // a sweep changes the top-level `.param`
        if c.kind == StepKind::GlobalParam {
            out.extend(net.swept_caveats(n));
        }
        out
    }

    /// The node of the definition `c` of `n` with the value `value`, whose
    /// evaluation collected `frame`; the value keeps what the evaluation
    /// met.
    fn record(&mut self, c: Cand<'n>, n: Sym, value: Result<f64, Fail>, frame: Frame) -> Val {
        let net = self.net;
        let step = ChainStep {
            kind: c.kind,
            scope: self.scopes[c.level].path.clone(),
            name: net.syms.name(n).to_owned(),
            text: net.param_shown(c.p),
            value: value.as_ref().ok().copied(),
            loc: Some(net.loc(c.p.loc)),
        };
        let taint = frame.taint;
        Val {
            value,
            node: Some(self.graph.add(step, frame)),
            taint,
        }
    }

    /// The value of the parameter `p`, evaluated at level `level`. `stat`:
    /// see [`Statistical`]. `text`: see [`Text`].
    pub(super) fn eval_param(
        &mut self,
        p: &ParamDef,
        level: usize,
        stat: Statistical,
        text: Text,
    ) -> (Result<f64, Fail>, Frame) {
        if let Some(x) = p.num {
            // as `netlist_expr` does for a number in an expression
            let v = if x.is_finite() {
                Ok(x)
            } else {
                let why = reasons::number_out_of_range(&self.net.param_shown(p));
                Err(Fail::Reason(why))
            };
            return (v, Frame::default());
        }
        match self.net.param_text(p) {
            Some(s) => self.eval_text(&s, level, &[], stat, text),
            None => (Err(Fail::Reason(NO_VALUE.to_owned())), Frame::default()),
        }
    }

    /// The value of the word `w` of an element line at level `k`; the
    /// nodes it uses and its caveats go to the frame in progress.
    pub(super) fn eval_word(&mut self, w: &str, k: usize) -> Result<f64, String> {
        let (v, frame) = self.eval_text(w, k, &[], Statistical::Rejected, Text::Body);
        let top = self.graph.top();
        top.deps.extend(frame.deps);
        top.caveats.extend(frame.caveats);
        top.taint.merge(frame.taint);
        v.map_err(Fail::into_reason)
    }

    /// The value of the expression `s` at level `level`, with the
    /// arguments `args` of a function bound (lowercase names). `stat`: see
    /// [`Statistical`]. `text`: see [`Text`].
    pub(super) fn eval_text(
        &mut self,
        s: &str,
        level: usize,
        args: &[(String, f64)],
        stat: Statistical,
        text: Text,
    ) -> (Result<f64, Fail>, Frame) {
        let fail = |why: String| (Err(Fail::Reason(why)), Frame::default());
        let limit = |why: &'static str| {
            let frame = Frame {
                taint: Taint::LIMIT,
                ..Frame::default()
            };
            (Err(Fail::Limit(why)), frame)
        };
        if s.contains(['{', '}']) {
            return fail(BRACES.to_owned());
        }
        match quote_fault(s) {
            Some(QuoteFault::CommentLine | QuoteFault::ParenCommentLine) => {
                return fail(COMMENT_LINE.to_owned());
            }
            Some(QuoteFault::Dollar) => return fail(DOLLAR.to_owned()),
            None => {}
        }
        if !self.budget.take_eval() {
            return limit(TOO_MUCH);
        }
        let e = match netlist_expr::parse(s) {
            Ok(e) => e,
            Err(err) => return fail(reasons::unreadable(&quote(s), &err)),
        };
        if let Some(why) = self.check_calls(&e, level, stat, text) {
            return fail(why);
        }
        let h = height(&e);
        if !self.budget.fits(self.stack.depth(), h) {
            return limit(TOO_DEEP);
        }
        self.budget.push_height(h);
        self.graph.open();
        let r = netlist_expr::eval(
            &e,
            &mut Cx {
                r: self,
                level,
                args,
                text,
            },
        );
        let mut frame = self.graph.close();
        self.budget.pop_height(h);
        match r {
            Ok((v, cs)) => {
                for c in cs {
                    let text = self.caveat_text(&c, &mut frame);
                    frame.caveats.push(text);
                }
                (Ok(v), frame)
            }
            Err(err) => {
                let fail = match frame.failed.take() {
                    // the failure of a name or a call, which the evaluator
                    // passes on as its reason
                    Some(fail) if matches!(&err, EvalError::Unresolved(why) if why == fail.reason()) => {
                        fail
                    }
                    // `1e308 * 1e308`: the evaluator writes each number in
                    // full
                    _ => Fail::Reason(match err {
                        EvalError::Domain(msg) => short_numbers(&msg),
                        err => err.to_string(),
                    }),
                };
                (Err(fail), frame)
            }
        }
    }

    /// Why the calls of `e`, at level `level` in a text of kind `text`,
    /// give it no value: a statistical function where `stat` rejects it,
    /// or a call of a name that is neither a built-in nor a visible
    /// `.param` function.
    fn check_calls(
        &mut self,
        e: &Expr,
        level: usize,
        stat: Statistical,
        text: Text,
    ) -> Option<String> {
        let (funcs, cx) = self.lookup();
        // a `.param` function hides a built-in of its name (golden
        // `func_shadow_top`, `stat_user_func`)
        if stat == Statistical::Rejected
            && let Some(f) = statistical(e, &mut |n| funcs.is_user(&cx, level, n, text))
        {
            return Some(reasons::statistical_direct(f));
        }
        // the arguments of a call that is neither a built-in nor a `.param`
        // function are not parameters: `v(out)`, `i(v1)` (golden
        // `rcl_output_var`)
        funcs
            .unknown_call(&cx, e, level, text)
            .map(|name| reasons::not_visible(&name))
    }

    /// The caveat of an evaluator note, in the evaluation of `frame`.
    fn caveat_text(&mut self, c: &Caveat, frame: &mut Frame) -> String {
        match c {
            Caveat::StatisticalNominal(f) => reasons::statistical_nominal(f),
            Caveat::Temper => {
                let t = self.temperature();
                frame.taint.merge(t.taint);
                let net = self.net;
                let source = match (
                    net.temps.iter().find(|p| p.alter.is_none()),
                    self.tnom_option(),
                ) {
                    (Some(p), _) => reasons::temper_from_temp(&net.loc_string(p.loc)),
                    (None, Some(p)) => reasons::temper_from_tnom(&net.loc_string(p.loc)),
                    (None, None) => TEMPER_DEFAULT.to_owned(),
                };
                reasons::uses_temper(t.value.ok(), &source)
            }
        }
    }

    /// Calls the function `name` (visible from level `level` in a text of
    /// kind `text`, see `super::funcs::FuncLookup::find`) with `args`.
    /// `None`: the built-in function of the name. The names in the body of
    /// a `.param` function, other than its arguments, are resolved where it
    /// is defined, not where it is called, and so are the functions it
    /// calls (golden `func_free_local`, `func_nested_local`,
    /// `func_global_more`), with no creation-order rule ([`Text::Func`]). An
    /// argument hides a parameter of the same name (golden
    /// `sticky_lazy_local`: r11, x10.ry, x12.rz).
    fn call(
        &mut self,
        level: usize,
        name: &str,
        args: &[f64],
        text: Text,
    ) -> Option<Result<(f64, Vec<Caveat>), EvalError>> {
        let net = self.net;
        let Some(sym) = net.syms.get(name) else {
            return (!netlist_expr::is_builtin(name))
                .then(|| Err(EvalError::Unresolved(reasons::not_visible(name))));
        };
        let (funcs, cx) = self.lookup();
        let found = funcs.find(&cx, level, sym, text);
        if let Some(id) = found.note {
            let note = self.funcs.note_text(id).to_owned();
            let top = self.graph.top();
            if top.notes.insert(id) {
                top.caveats.push(note);
            }
        }
        let (j, f) = match found.found {
            Found::User(j, f) => (j, f),
            Found::Builtin => return None,
            Found::Nothing(why) => {
                let why = self.funcs.note_text(why).to_owned();
                return Some(Err(EvalError::Unresolved(why)));
            }
        };
        let shown = net.syms.name(f.name);
        if f.args.len() != args.len() {
            return Some(Err(EvalError::BadCall(reasons::arity(
                shown,
                f.args.len(),
                args.len(),
            ))));
        }
        let key = (
            j,
            sym,
            args.iter().map(|a| a.to_bits()).collect::<Vec<u64>>(),
        );
        self.budget.work.step(1 + args.len());
        let v = match self.memo.by_call.get(&key) {
            Some(v) => v.memoized(),
            None if self.stack.calls.contains(&(j, sym)) => {
                return Some(Err(EvalError::Unresolved(reasons::calls_itself(shown))));
            }
            None => {
                let v = self.call_body(j, sym, f, args);
                // only a limit makes the value of a call depend on where
                // the evaluation started
                if !v.taint.limit {
                    self.memo.by_call.insert(key, v.memoized());
                }
                v
            }
        };
        Some(
            self.graph
                .top()
                .read(v)
                .map(|x| (x, Vec::new()))
                .map_err(EvalError::Unresolved),
        )
    }

    /// The value of the body of the `.param` function `f` (`sym`) of level
    /// `j` with the arguments `args`, recorded as a node.
    fn call_body(&mut self, j: usize, sym: Sym, f: &'n FuncDef, args: &[f64]) -> Val {
        let net = self.net;
        let shown = net.syms.name(f.name);
        let arg_names: Vec<String> = f
            .args
            .iter()
            .map(|&a| net.syms.name(a).to_ascii_lowercase())
            .collect();
        let bound: Vec<(String, f64)> = arg_names
            .iter()
            .cloned()
            .zip(args.iter().copied())
            .collect();
        let body = net.span_text(f.body).into_owned();
        self.stack.calls.push((j, sym));
        let (value, mut frame) = self.eval_text(&body, j, &bound, Statistical::Allowed, Text::Func);
        self.stack.calls.pop();
        let def = self.scopes[j].def;
        for g in self.index.func_alters(&self.budget.work, def, sym) {
            if let Some(a) = g.alter {
                frame
                    .caveats
                    .push(reasons::func_altered(shown, a, &net.loc_string(g.loc)));
            }
        }
        let step = ChainStep {
            kind: StepKind::ParamFunction,
            scope: self.scopes[j].path.clone(),
            name: shown.to_owned(),
            text: format!("{shown}({}) = {body}", arg_names.join(",")),
            value: value.as_ref().ok().copied(),
            loc: Some(net.loc(f.loc)),
        };
        let taint = frame.taint;
        Val {
            value,
            node: Some(self.graph.add(step, frame)),
            taint,
        }
    }

    /// The circuit temperature: the first `.temp` value of the first run,
    /// else the last `.option tnom` number, else 25 (golden `temper`,
    /// `temper_default`).
    pub(super) fn temperature(&mut self) -> Val {
        if let Some(t) = &self.memo.temp {
            return t.memoized();
        }
        let net = self.net;
        // a `.temp` value that uses `temper` gets this
        let uses_temper = Fail::Reason(TEMP_USES_TEMPER.to_owned());
        self.memo.temp = Some(Val::plain(Err(uses_temper)));
        let temps: Vec<&ParamDef> = net.temps.iter().filter(|p| p.alter.is_none()).collect();
        let builtin = |text: String, value: Option<f64>, loc| ChainStep {
            kind: StepKind::Builtin,
            scope: String::new(),
            name: "temper".to_owned(),
            text,
            value,
            loc,
        };
        // a `.temp` line of an `.alter` block sets the temperature of the
        // later runs; a `.dc temp` sweeps it
        let mut altered = net.temp_alter_caveats();
        for t in ["temp", "temper"] {
            if let Some(sym) = net.syms.get(t) {
                altered.extend(net.swept_caveats(sym));
            }
        }
        let (value, step, frame) = match temps.first() {
            // As measured, with no `.temp` HSPICE runs at TNOM: `.option
            // tnom=27` gives temp=27 (decks `t_tnom_op`, `p_option_tnom`)
            None if let Some(p) = self.tnom_option() => {
                let step = builtin(net.param_shown(p), p.num, Some(net.loc(p.loc)));
                let value = Ok(p.num.expect("a number"));
                (value, step, Frame::with_caveats(altered))
            }
            None => {
                let step = builtin(TEMPER_DEFAULT_STEP.to_owned(), Some(25.0), None);
                (Ok(25.0), step, Frame::with_caveats(altered))
            }
            Some(&p) => {
                let (value, mut frame) = self.eval_param(p, 0, Statistical::Allowed, Text::Body);
                if temps.len() > 1 || more_on_line(net, p) {
                    frame
                        .caveats
                        .push(reasons::more_temperatures(&net.loc_string(p.loc)));
                }
                frame.caveats.extend(altered);
                let shown = value.as_ref().ok().copied();
                let step = builtin(net.param_shown(p), shown, Some(net.loc(p.loc)));
                (value, step, frame)
            }
        };
        let taint = frame.taint;
        let v = Val {
            value,
            node: Some(self.graph.add(step, frame)),
            taint,
        };
        self.memo.temp = Some(v.memoized());
        v
    }

    /// The `.option tnom` of TNOM (see `Netlist::tnom`): also the
    /// temperature when the first run has no `.temp` line.
    fn tnom_option(&self) -> Option<&'n ParamDef> {
        self.net.tnom.as_ref()
    }

    /// TNOM: the value of `tnom_option`, else 25.
    pub(super) fn tnom(&self) -> f64 {
        self.tnom_option().and_then(|p| p.num).unwrap_or(25.0)
    }

    /// The answer for `p`, a `key=value` of a `.model` card, evaluated at
    /// level `level`, the scope of the definition that holds the card, as
    /// a text that every instance of that definition evaluates. A statistical
    /// function directly in the card has no value: HSPICE rejects it, as in
    /// an element expression (card kit deck `c_stat_direct`). `caveats` go
    /// on the answer.
    pub(super) fn resolve_card_param(
        &mut self,
        p: &ParamDef,
        level: usize,
        caveats: Vec<String>,
    ) -> Resolved {
        let net = self.net;
        let name = net.syms.name(p.name).to_owned();
        let (value, mut frame) = self.eval_param(p, level, Statistical::Rejected, Text::Body);
        let root = ChainStep {
            kind: StepKind::ModelParam,
            scope: self.scopes[level].path.clone(),
            name: name.clone(),
            text: net.param_shown(p),
            value: value.as_ref().ok().copied(),
            loc: Some(net.loc(p.loc)),
        };
        frame.caveats.extend(caveats);
        self.answer(name, value.map_err(Fail::into_reason), Some(root), &frame)
    }

    /// The caveat of the override `p` of `n` on the `X` line that makes
    /// level `level`, when another definition wins there: under GLOBAL a
    /// definition above the new instance beats the override (golden
    /// `parhier_global`, `nested_global`), so the instance does not use
    /// the override's value. The caveats of the value that the instance
    /// uses follow (a sweep or an `.alter` change of the winning top-level
    /// `.param`).
    pub(super) fn shadowed(&mut self, level: usize, n: Sym, p: &ParamDef) -> Vec<String> {
        let Some(c) = self.find(level, n) else {
            return Vec::new();
        };
        if std::ptr::eq(c.p, p) {
            return Vec::new();
        }
        let net = self.net;
        let name = net.syms.name(n);
        let at = &self.scopes[c.level].path;
        let what = match c.kind {
            StepKind::GlobalParam => "the top-level `.param`".to_owned(),
            StepKind::LocalParam => format!("the body `.param` of `{at}`"),
            StepKind::SubcktDefault => format!("the `.subckt` default of `{at}`"),
            _ => format!("the `X`-line override of `{at}`"),
        };
        let val = self.resolve(level, n);
        let used = reasons::shadow_used(name, val.value.as_ref().map_err(Fail::reason));
        let mut out = vec![reasons::override_shadowed(
            &what,
            name,
            &net.param_shown(c.p),
            &net.loc_string(c.p.loc),
            &used,
            &self.scopes[level].path,
        )];
        out.extend(self.graph.node_caveats(val.node));
        out
    }

    /// The caveats of the `X` lines that make levels `1..=upto` and whose
    /// `m` is an expression with a value of zero or less: HSPICE rejects
    /// the deck (golden `m_expr_zero`). `m` is evaluated in the scope of
    /// the line, not in the new instance (golden `ovr_scope_more_local`).
    /// A number as written is checked by `path_caveats`.
    pub(super) fn path_m_caveats(&mut self, upto: usize) -> Vec<String> {
        let net = self.net;
        let mut out = Vec::new();
        let Some(m) = self.m else { return out };
        for j in 1..=upto {
            let Some((holder, i)) = self.scopes[j].x else {
                continue;
            };
            let d = &net.defs[holder.idx()];
            let e = &d.elements[i];
            let Some(p) = d.element_params(e).iter().rfind(|p| p.name == m) else {
                continue;
            };
            if p.num.is_some() || net.m_not_positive(d, e, m).is_some() {
                continue;
            }
            if let (Ok(v), _) = self.eval_param(p, j - 1, Statistical::Rejected, Text::Body)
                && v <= 0.0
            {
                out.push(reasons::m_not_positive(
                    &self.scopes[j].path,
                    &net.param_shown(p),
                    v,
                ));
            }
        }
        out
    }

    /// The parameter names defined on the path up to level `k` that are
    /// close to `wanted`.
    pub(super) fn visible_names(&self, k: usize, wanted: &str) -> Vec<String> {
        let net = self.net;
        let mut names: Vec<&str> = vec!["temper"];
        for s in &self.scopes[..=k] {
            if let Some((holder, i)) = s.x {
                let d = &net.defs[holder.idx()];
                names.extend(
                    d.element_params(&d.elements[i])
                        .iter()
                        .filter(|p| Some(p.name) != self.m)
                        .map(|p| net.syms.name(p.name)),
                );
            }
            let d = &net.defs[s.def.idx()];
            names.extend(
                d.params
                    .iter()
                    .filter(|p| p.alter.is_none())
                    .map(|p| net.syms.name(p.name)),
            );
            names.extend(d.defaults.iter().map(|p| net.syms.name(p.name)));
        }
        suggest(wanted, names.into_iter().map(|n| (n, n.to_owned())))
    }
}

/// The height of the tree `e`.
fn height(e: &Expr) -> usize {
    match e {
        Expr::Num(_) | Expr::Ident(_) => 1,
        Expr::Call { args, .. } => 1 + args.iter().map(height).max().unwrap_or(0),
        Expr::Unary { e, .. } => 1 + height(e),
        Expr::Binary { l, r, .. } => 1 + height(l).max(height(r)),
        Expr::Ternary { c, t, f } => 1 + height(c).max(height(t)).max(height(f)),
    }
}

/// The `.temp` line of `p` has more text after its first value (a list of
/// temperatures).
fn more_on_line(net: &Netlist, p: &ParamDef) -> bool {
    let Some(t) = p.text else { return false };
    let text = &net.files[t.file as usize].text;
    let rest = &text[t.end as usize..];
    let line = rest.split('\n').next().unwrap_or("");
    let line = line.split('$').next().unwrap_or("");
    // a comma at the end gives no second value (deck `t_comma_end`)
    let line = line.trim().trim_start_matches('\'').trim();
    !line.trim_start_matches(',').trim().is_empty()
}

/// The evaluator's view of the names at one level.
struct Cx<'a, 'n> {
    r: &'a mut Resolver<'n>,
    level: usize,
    args: &'a [(String, f64)],
    text: Text,
}

impl Env for Cx<'_, '_> {
    fn var(&mut self, name: &str) -> Result<(f64, Vec<Caveat>), EvalError> {
        if let Some(&(_, v)) = self.args.iter().find(|(a, _)| a == name) {
            return Ok((v, Vec::new()));
        }
        let net = self.r.net;
        let syms = &net.syms;
        // `time` and `hertz` with no `.param` of the name read 0 in a value,
        // as measured (decks `p_time_in_expr`, `sv_hertz*`)
        if matches!(name, "time" | "hertz")
            && syms
                .get(name)
                .is_none_or(|s| self.r.find(self.level, s).is_none())
        {
            self.r.graph.top().caveats.push(reasons::reads_zero(name));
            return Ok((0.0, Vec::new()));
        }
        let v: Val = if name == "temper" {
            self.r.temperature()
        } else {
            let Some(sym) = syms.get(name) else {
                return Err(EvalError::Unresolved(reasons::undefined(net, name)));
            };
            match self.text {
                // `x1 a b cell w='w*3'`: `w` from the parent's scope
                // (golden `ovr_self_local`); with none there, HSPICE
                // rejects the deck (golden `ovr_self_global`)
                Text::Override(own) if own == sym => {
                    let up = self.level - 1;
                    if self.r.find(up, sym).is_none() {
                        return Err(EvalError::Unresolved(reasons::override_self(name)));
                    }
                    self.r.resolve(up, sym)
                }
                // A body `.param` or a default `c='c*2'` reads `c` from
                // above, as an override does. This is the measured rule
                // (decks `q_cycle_*_self*`), as src/eval.rs reads it. With
                // no `c` above, it is a cycle.
                Text::Default(own)
                    if own == sym
                        && self.level > 0
                        && self.r.find(self.level - 1, sym).is_some() =>
                {
                    self.r.resolve(self.level - 1, sym)
                }
                _ => self.r.resolve(self.level, sym),
            }
        };
        self.r
            .graph
            .top()
            .read(v)
            .map(|x| (x, Vec::new()))
            .map_err(EvalError::Unresolved)
    }

    /// `None`: the built-in function of the name (see
    /// `super::funcs::FuncLookup::find`).
    fn user_fn(
        &mut self,
        name: &str,
        args: &[f64],
    ) -> Option<Result<(f64, Vec<Caveat>), EvalError>> {
        self.r.call(self.level, name, args, self.text)
    }
}
