//! Which function a call of a name uses: a `.param` function of a scope
//! of the path, or the built-in function of the name, by the rules of
//! [`FuncLookup::find`]. Memoized for one call.

use super::{
    budget::Budget,
    creation_order::{First, Outcome, Reached, Until, first_instance},
    index::{BIG_SCOPE, ListIndex},
    reasons::{self, FuncKind, NOT_ANALYSED, TOO_LARGE},
    scope::{Scope, Text, Unit},
};
use crate::{
    Netlist,
    intern::Sym,
    model::{DefId, ElemIdx, FuncDef, Parhier, Root},
};
use netlist_expr::Expr;
use std::{collections::HashMap, rc::Rc};

/// The statistical functions of `netlist_expr`.
pub(crate) const STATISTICAL: [&str; 5] = ["agauss", "gauss", "aunif", "unif", "limit"];

/// The first statistical function that `e` calls (`user`: the name is a
/// visible `.param` function, which hides the built-in).
pub(crate) fn statistical<'e>(e: &'e Expr, user: &mut dyn FnMut(&str) -> bool) -> Option<&'e str> {
    match e {
        Expr::Num(_) | Expr::Ident(_) => None,
        Expr::Call { name, args } => {
            if STATISTICAL.contains(&name.as_str()) && !user(name) {
                return Some(name);
            }
            args.iter().find_map(|a| statistical(a, user))
        }
        Expr::Unary { e, .. } => statistical(e, user),
        Expr::Binary { l, r, .. } => statistical(l, user).or_else(|| statistical(r, user)),
        Expr::Ternary { c, t, f } => statistical(c, user)
            .or_else(|| statistical(t, user))
            .or_else(|| statistical(f, user)),
    }
}

/// What a call of a function name uses (see [`FuncLookup::find`]).
#[derive(Debug, Clone, Copy)]
pub(super) enum Found<'n> {
    /// The `.param` function defined at this level.
    User(usize, &'n FuncDef),
    /// The built-in function of the name.
    Builtin,
    /// No function: the reason (a note of [`FuncLookup::note_text`]).
    Nothing(u32),
}

/// What a call uses, and a caveat on the choice (a note, by id).
#[derive(Debug, Clone, Copy)]
pub(super) struct Lookup<'n> {
    pub(super) found: Found<'n>,
    pub(super) note: Option<u32>,
}

impl<'n> Lookup<'n> {
    fn plain(found: Found<'n>) -> Self {
        Lookup { found, note: None }
    }
}

/// Whether an instance that evaluates a text finds no definition of the
/// function above it (see [`FuncLookup::sticky`]).
#[derive(Debug, Clone)]
enum Sticky {
    /// There is no such instance.
    No,
    /// The first such instance.
    Instance(Rc<First>),
    /// Not known, for this reason.
    Unknown(&'static str),
}

impl Sticky {
    fn instance(&self) -> Option<Rc<First>> {
        match self {
            Sticky::Instance(f) => Some(Rc::clone(f)),
            _ => None,
        }
    }
}

/// The instances a creation-order check looks at, against the instance of
/// the level.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
enum When {
    /// Those that HSPICE creates before it.
    Before,
    /// All of them; asked when none before it qualifies, so the one found
    /// comes after it.
    After,
}

/// The view of the path that a lookup reads: the scopes, the lists of the
/// deck, and the budget of the call.
pub(super) struct Ctx<'a, 'n> {
    pub(super) net: &'n Netlist,
    pub(super) scopes: &'a [Scope],
    pub(super) index: &'a ListIndex<'n>,
    pub(super) budget: &'a Budget,
}

impl<'n> Ctx<'_, 'n> {
    /// The last first-run `.param` function `sym` of the definition of
    /// level `j`.
    fn func_at(&self, j: usize, sym: Sym) -> Option<&'n FuncDef> {
        self.index
            .func_of(&self.budget.work, self.scopes[j].def, sym)
    }

    /// The nearest `.param` function `sym` of the levels `0..=level` in
    /// the order of `.option parhier`, with its level.
    fn nearest(&self, level: usize, sym: Sym) -> Option<(usize, &'n FuncDef)> {
        let at = |j: usize| self.func_at(j, sym).map(|f| (j, f));
        match self.net.parhier {
            Parhier::Global => (0..=level).find_map(at),
            Parhier::Local => (0..=level).rev().find_map(at),
        }
    }

    /// The instances that evaluate a text of kind `text` at level `level`,
    /// for a caveat.
    fn what(&self, level: usize, text: Text) -> String {
        let net = self.net;
        let def = net.def_display(self.scopes[level].def);
        match (text, self.scopes[level].x) {
            (Text::Override(_), Some((holder, i))) => format!(
                "made by the same `X` line (`{}` in `{}`)",
                net.syms.name(net.defs[holder.idx()].elements[i].name),
                net.def_display(holder)
            ),
            (Text::Default(n), _) => format!(
                "of `{def}` whose `X` line does not override `{}`",
                net.syms.name(n)
            ),
            _ => format!("of `{def}`"),
        }
    }
}

/// A call being looked up: the function name `sym` at level `level` in a
/// text of kind `text`, and the set of the definitions of the function
/// (see [`ListIndex::definers`]).
#[derive(Debug, Clone, Copy)]
struct Asked {
    level: usize,
    sym: Sym,
    set: u32,
    text: Text,
}

/// The outcome of the built-in-shadow rule, decided from what the
/// instance of the level finds and what the instances HSPICE creates
/// first found (see [`decide_shadow`]).
enum Shadow<'n> {
    /// The `.param` function the instance finds; whether a later instance
    /// finds none is still to be checked.
    Param(usize, &'n FuncDef),
    /// The built-in; with `hidden`, the level of the `.param` function it
    /// takes the place of, and the first instance, which used the built-in.
    Builtin { hidden: Option<(usize, Rc<First>)> },
    /// HSPICE rejects the deck: the first instance used a `.param`
    /// function, and `none`, created after it and before this one, found
    /// none.
    Rejects { first: Rc<First>, none: Rc<First> },
    /// HSPICE rejects the deck: this instance finds no `.param` function,
    /// and the first one used one.
    NoneHere { first: Rc<First> },
}

/// The built-in-shadow rule (see [`FuncLookup::find`]): `near` is the
/// `.param` function the instance of the level finds, `first_any` the
/// first instance created before it that evaluates the text, `first_none`
/// the first of those that finds no `.param` function (the instance that
/// HSPICE creates first used the built-in when they are the same).
fn decide_shadow<'n>(
    near: Option<(usize, &'n FuncDef)>,
    first_any: Option<Rc<First>>,
    first_none: Option<Rc<First>>,
) -> Shadow<'n> {
    let first_builtin = match (&first_any, &first_none) {
        (Some(a), Some(n)) => a.lines == n.lines,
        _ => false,
    };
    match (near, first_any) {
        // the instances up to this one use a `.param` function
        (Some((j, f)), _) if first_none.is_none() => Shadow::Param(j, f),
        (Some((j, _)), Some(first)) if first_builtin => Shadow::Builtin {
            hidden: Some((j, first)),
        },
        (Some(_), first) => Shadow::Rejects {
            first: first.expect("an instance with none comes after the first one"),
            none: first_none.expect("checked above"),
        },
        (None, Some(_)) if first_builtin => Shadow::Builtin { hidden: None },
        (None, first) => Shadow::NoneHere {
            first: first.expect("checked above"),
        },
    }
}

/// The function lookups of one call, memoized, with their notes.
#[derive(Default)]
pub(super) struct FuncLookup<'n> {
    /// By (level, function name, text).
    found: HashMap<(usize, Sym, Text), Lookup<'n>>,
    /// The caveats and reasons of the lookups, by id.
    notes: Vec<String>,
    /// By (level, the instances that evaluate the text, the set of
    /// definitions of the function, which instances): see
    /// [`FuncLookup::sticky`].
    sticky: HashMap<(usize, Unit, u32, When), Sticky>,
    reached: Reached,
}

impl<'n> FuncLookup<'n> {
    /// The note `id`.
    pub(super) fn note_text(&self, id: u32) -> &str {
        &self.notes[id as usize]
    }

    /// The note `text`: its id.
    fn note(&mut self, text: String) -> u32 {
        let id = u32::try_from(self.notes.len()).expect("fewer than 2^32 notes");
        self.notes.push(text);
        id
    }

    /// A `.param` function `name` is visible at `level` for `text`.
    pub(super) fn is_user(
        &mut self,
        cx: &Ctx<'_, 'n>,
        level: usize,
        name: &str,
        text: Text,
    ) -> bool {
        cx.net
            .syms
            .get(name)
            .is_some_and(|s| matches!(self.find(cx, level, s, text).found, Found::User(..)))
    }

    /// The first call in `e` of a name that is neither a built-in nor a
    /// `.param` function visible at `level`.
    pub(super) fn unknown_call(
        &mut self,
        cx: &Ctx<'_, 'n>,
        e: &Expr,
        level: usize,
        text: Text,
    ) -> Option<String> {
        match e {
            Expr::Num(_) | Expr::Ident(_) => None,
            Expr::Call { name, args } => {
                if !netlist_expr::is_builtin(name) && !self.is_user(cx, level, name, text) {
                    return Some(name.clone());
                }
                args.iter()
                    .find_map(|a| self.unknown_call(cx, a, level, text))
            }
            Expr::Unary { e, .. } => self.unknown_call(cx, e, level, text),
            Expr::Binary { l, r, .. } => self
                .unknown_call(cx, l, level, text)
                .or_else(|| self.unknown_call(cx, r, level, text)),
            Expr::Ternary { c, t, f } => self
                .unknown_call(cx, c, level, text)
                .or_else(|| self.unknown_call(cx, t, level, text))
                .or_else(|| self.unknown_call(cx, f, level, text)),
        }
    }

    /// What a call of the function `sym` at level `level`, in a text of
    /// kind `text`, uses, and a caveat on the choice (a note). Memoized
    /// for the call by (level, name, text).
    ///
    /// GLOBAL: the top level first, then the instances down the path, as
    /// for a parameter (golden `func_scope`: a subckt's own `f` loses to the
    /// top-level `f`; `func_two_levels_global`: the outer of two instances
    /// wins). LOCAL: the nearest definition up the instance path (the level
    /// of the call first), then the top level (golden `ovr_self_combo`,
    /// `func_three_local`, `func_levels_local`, `func_first_inst_local`). A
    /// function defined only in an instance above is visible below it in
    /// both modes. In one scope the last definition wins (golden
    /// `func_redef`).
    ///
    /// The creation-order rule: under LOCAL, HSPICE keeps the top-level `f`
    /// for a text once an instance that it creates before this one
    /// evaluated the same text and found no `f` above it (golden
    /// `func_scope_local`, where the top-level `xt` of `leaf` comes before
    /// `x1.xl`, `func_sticky_local`, `func_sticky_more_local`,
    /// `func_sticky_ovr_local`; see [`FuncLookup::sticky`]).
    ///
    /// A name of a built-in function (`max`, `sgn`, ...): a visible
    /// `.param` function of that name hides the built-in, and the built-in
    /// is used where none is visible (golden `func_shadow_top`,
    /// `func_shadow_sub`, `func_shadow_scope`). With no top-level `.param`
    /// function of the name, the instance that HSPICE creates first among
    /// those that evaluate the text decides for the later ones, in both
    /// modes: when it finds no `.param` function above it, the later ones
    /// use the built-in too (golden `func_shadow_scope`: x2.xk.rk = 1k);
    /// when it finds one, a later one that finds none makes HSPICE reject
    /// the deck (golden `func_shadow_more`, `func_shadow_more_local`).
    ///
    /// A call in a function body ([`Text::Func`]) takes the nearest
    /// definition (the GLOBAL order under GLOBAL), or the built-in, with no
    /// creation-order rule (golden `sticky_lazy_local`: x5.xc.rh = 3k,
    /// x7.xc.rk = 3k, where the first instance of the subckt that defines
    /// the function found the top-level `f`).
    pub(super) fn find(
        &mut self,
        cx: &Ctx<'_, 'n>,
        level: usize,
        sym: Sym,
        text: Text,
    ) -> Lookup<'n> {
        cx.budget.work.step(1);
        if let Some(&found) = self.found.get(&(level, sym, text)) {
            return found;
        }
        let name = cx.net.syms.name(sym);
        let builtin = netlist_expr::is_builtin(name);
        let near = cx.nearest(level, sym);
        let top = cx.func_at(0, sym);
        let found = if text == Text::Func || !builtin || top.is_some() {
            self.declared_name(cx, level, sym, text, near, top)
        } else {
            self.builtin_name(cx, level, sym, text, near)
        };
        self.found.insert((level, sym, text), found);
        found
    }

    /// [`FuncLookup::find`] for a name with a top-level `.param` function
    /// or no built-in, or in a function body: the nearest one, or under
    /// LOCAL the top-level one by the creation-order rule. `near` is the
    /// nearest `.param` function (with its level), `top` the top-level
    /// one.
    fn declared_name(
        &mut self,
        cx: &Ctx<'_, 'n>,
        level: usize,
        sym: Sym,
        text: Text,
        near: Option<(usize, &'n FuncDef)>,
        top: Option<&'n FuncDef>,
    ) -> Lookup<'n> {
        let name = cx.net.syms.name(sym);
        let Some((j, f)) = near else {
            if netlist_expr::is_builtin(name) {
                return Lookup::plain(Found::Builtin);
            }
            let why = self.note(reasons::not_visible(name));
            return Lookup::plain(Found::Nothing(why));
        };
        let nearest = Lookup::plain(Found::User(j, f));
        if text == Text::Func || cx.net.parhier == Parhier::Global || j == 0 || j == level {
            return nearest;
        }
        let Some(top) = top else {
            return nearest;
        };
        let near_path = &cx.scopes[j].path;
        let what = cx.what(level, text);
        let set = cx.index.definers(&cx.budget.work, sym);
        match self.sticky(cx, level, set, text, When::Before) {
            Sticky::No => nearest,
            Sticky::Instance(first) => Lookup {
                found: Found::User(0, top),
                note: Some(self.note(reasons::sticky_top(name, near_path, &what, &first.path))),
            },
            Sticky::Unknown(why) => Lookup {
                note: Some(self.note(reasons::sticky_unchecked(name, near_path, &what, why))),
                ..nearest
            },
        }
    }

    /// [`FuncLookup::find`] for the name `sym` of a built-in function
    /// with no top-level `.param` function, in a text other than a function
    /// body, where `near` is the `.param` function that the instance of
    /// `level` finds (with its level).
    fn builtin_name(
        &mut self,
        cx: &Ctx<'_, 'n>,
        level: usize,
        sym: Sym,
        text: Text,
        near: Option<(usize, &'n FuncDef)>,
    ) -> Lookup<'n> {
        let name = cx.net.syms.name(sym);
        let set = cx.index.definers(&cx.budget.work, sym);
        if set == 0 {
            // no `.param` function of the name anywhere
            return Lookup::plain(Found::Builtin);
        }
        if let Some((j, f)) = near
            && j == level
        {
            // every instance of the definition of the level finds it
            return Lookup::plain(Found::User(j, f));
        }
        let what = cx.what(level, text);
        let near_found = near.map_or(Found::Builtin, |(j, f)| Found::User(j, f));
        // the first instance created before this one that evaluates the
        // text, and the first one with no `.param` function above it
        let any = self.sticky(cx, level, 0, text, When::Before);
        let none = match (&any, near) {
            (Sticky::No, None) => return Lookup::plain(Found::Builtin),
            (Sticky::Unknown(why), _) => {
                let kind = match near {
                    Some(_) => FuncKind::Param,
                    None => FuncKind::Builtin,
                };
                let note = self.note(reasons::shadow_unchecked(name, &what, kind, why));
                return Lookup {
                    found: near_found,
                    note: Some(note),
                };
            }
            _ => self.sticky(cx, level, set, text, When::Before),
        };
        if let Sticky::Unknown(why) = none {
            let note = self.note(reasons::shadow_order_unchecked(name, &what, why));
            return Lookup {
                found: near_found,
                note: Some(note),
            };
        }
        let shadow = decide_shadow(near, any.instance(), none.instance());
        let asked = Asked {
            level,
            sym,
            set,
            text,
        };
        self.shadow_lookup(cx, asked, &what, shadow)
    }

    /// The lookup of the outcome `shadow` of the built-in-shadow rule for
    /// the call `asked` (the instances `what`), with its note.
    fn shadow_lookup(
        &mut self,
        cx: &Ctx<'_, 'n>,
        asked: Asked,
        what: &str,
        shadow: Shadow<'n>,
    ) -> Lookup<'n> {
        let Asked {
            level,
            sym,
            set,
            text,
        } = asked;
        let name = cx.net.syms.name(sym);
        match shadow {
            Shadow::Param(j, f) => {
                // a later instance that finds none makes HSPICE reject the
                // deck (golden `func_shadow_more`: x8.xk.rk2 after x7.xk.rk2)
                let note = match self.sticky(cx, level, set, text, When::After) {
                    Sticky::No => None,
                    Sticky::Instance(later) => {
                        Some(self.note(reasons::shadow_later_rejects(name, what, &later.path)))
                    }
                    Sticky::Unknown(why) => {
                        Some(self.note(reasons::shadow_later_unchecked(name, what, why)))
                    }
                };
                Lookup {
                    found: Found::User(j, f),
                    note,
                }
            }
            Shadow::Builtin { hidden: None } => Lookup::plain(Found::Builtin),
            Shadow::Builtin {
                hidden: Some((j, first)),
            } => {
                let near_path = &cx.scopes[j].path;
                let note = self.note(reasons::shadow_first_builtin(
                    name,
                    near_path,
                    what,
                    &first.path,
                ));
                Lookup {
                    found: Found::Builtin,
                    note: Some(note),
                }
            }
            Shadow::Rejects { first, none } => {
                let why = self.note(reasons::shadow_rejects(name, what, &first.path, &none.path));
                Lookup::plain(Found::Nothing(why))
            }
            Shadow::NoneHere { first } => {
                let why = self.note(reasons::shadow_none_here(name, what, &first.path));
                Lookup::plain(Found::Nothing(why))
            }
        }
    }

    /// With [`When::Before`]: whether an instance that HSPICE creates
    /// before the instance of level `level` evaluates the same text (of
    /// kind `text`) and finds no definition of the function on its
    /// instance path (none of the definitions of set `set`, see
    /// [`ListIndex::definers`]; any instance for the empty set 0), so that
    /// it uses the top-level one (or the built-in), with that instance.
    /// With [`When::After`], the same for all the instances that evaluate
    /// the text, in creation order.
    ///
    /// The instances that evaluate the text: for [`Text::Body`] each
    /// instance of the definition of the level, for [`Text::Default`] each
    /// one whose `X` line does not override the name, for
    /// [`Text::Override`] each instance that the `X` line of the level
    /// makes (golden `func_sticky_ovr_local`: a `.subckt` default that the
    /// `X` line of the first instance overrides does not count, and two
    /// `X` lines with the same override text count separately; golden
    /// `sticky_lazy_local`: x1.xl.rp, a body `.param` that the `X` line of
    /// the first instance overrides does not count either, and x9.xl.ru, a
    /// body `.param` that no element of the earlier instance uses still
    /// counts). Any such earlier instance counts, not only the first one
    /// (golden `func_sticky_ovr_local`: cf6, then w6, then cf6); the walk
    /// gives the first one (`crate::params::creation_order`). Memoized for
    /// the call by (level, the instances that evaluate the text, set,
    /// which instances).
    fn sticky(
        &mut self,
        cx: &Ctx<'_, 'n>,
        level: usize,
        set: u32,
        text: Text,
        when: When,
    ) -> Sticky {
        let key = (level, text.unit(), set, when);
        cx.budget.work.step(1);
        if let Some(s) = self.sticky.get(&key) {
            return s.clone();
        }
        let s = match (when, text) {
            // the instances that evaluate a default are some of those of
            // `Text::Body`, in the same order: the first of those is the
            // first of these when its `X` line does not override the name
            (When::Before, Text::Default(n)) => {
                match self.sticky(cx, level, set, Text::Body, When::Before) {
                    Sticky::Instance(first) if overrides(cx, first.line(), n) => {
                        self.walk(cx, level, set, text, when)
                    }
                    s => s,
                }
            }
            _ => self.walk(cx, level, set, text, when),
        };
        self.sticky.insert(key, s.clone());
        s
    }

    /// The walk of [`FuncLookup::sticky`], not memoized.
    fn walk(&mut self, cx: &Ctx<'_, 'n>, level: usize, set: u32, text: Text, when: When) -> Sticky {
        let net = cx.net;
        let defs = cx.index.definer_set(set);
        let defines = |d: DefId| defs.binary_search(&d).is_ok();
        let target = cx.scopes[level].def;
        let above = &cx.scopes[1..=level];
        let Some(line) = cx.scopes[level].x else {
            return Sticky::No;
        };
        // a scope above every instance (`top=`) that defines the function
        // hides the top-level one from all of them
        if defines(target) || above.iter().any(|s| s.x.is_none() && defines(s.def)) {
            return Sticky::No;
        }
        if net.root == Root::None {
            return Sticky::No;
        }
        if net.hier.too_large || net.hier.nodes.is_empty() {
            return Sticky::Unknown(NOT_ANALYSED);
        }
        // the `X`-line indices of the instance of `level` from the root
        let seq: Vec<u32> = above
            .iter()
            .filter_map(|s| s.x.map(|(_, i)| i as u32))
            .collect();
        let until = match when {
            When::Before => Until::Before(&seq),
            When::After => Until::End,
        };
        // the instance that `X` line `i` of `holder` makes, of definition
        // `d`, evaluates the text (`None`: over the budget)
        let mut evaluates = |holder: DefId, i: ElemIdx, d: DefId| match text {
            Text::Body | Text::Func => Some(d == target),
            Text::Override(_) => Some((holder, i) == line),
            Text::Default(n) => {
                if d != target {
                    return Some(false);
                }
                let h = &net.defs[holder.idx()];
                let len = h.element_params(&h.elements[i]).len();
                if cx.budget.sticky_over(len.min(BIG_SCOPE)) {
                    return None;
                }
                Some(!overrides(cx, (holder, i), n))
            }
        };
        match first_instance(
            net,
            until,
            &defines,
            &mut evaluates,
            cx.budget,
            &mut self.reached,
        ) {
            Outcome::None => Sticky::No,
            Outcome::First(first) => Sticky::Instance(Rc::new(first)),
            Outcome::TooLarge => Sticky::Unknown(TOO_LARGE),
        }
    }
}

/// Whether `X` line `line` (the definition that holds it, its index there)
/// overrides the name `n`.
fn overrides(cx: &Ctx<'_, '_>, (holder, i): (DefId, ElemIdx), n: Sym) -> bool {
    cx.index
        .override_of(&cx.budget.work, holder, i, n)
        .is_some()
}
