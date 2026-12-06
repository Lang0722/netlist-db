//! Load checks for forms that HSPICE rejects and that parameter resolution
//! otherwise finds only when a query reaches them, and a `.connect` of two
//! ports of one definition (which the HSPICE manual says HSPICE rejects;
//! not probed: see `crate::netkey`, module `connect`). They also give the
//! Warning of a `.connect` statement that names a node that its
//! definition does not use, which needs the whole definition. Each check
//! reads each line once, and only the lines of the first run. An `L` line looks
//! its model card up once for each definition and pair of words, so the
//! cost is linear in the input; only an R line whose value names a model
//! card (a form that HSPICE rejects) looks its cards up on each line.
//!
//! A line in a definition that no instance path from the root reaches gets
//! no diagnostic: HSPICE checks such lines only on instance paths where
//! this was probed (golden `elem_m_zero_unused`), and these forms were not
//! probed there. The forms that no linear check finds are listed in
//! `golden/NOTES.md`, "Known differences".

use crate::Netlist;
use crate::api::Level;
use crate::connect_notes::MANUAL;
use crate::intern::Sym;
use crate::model::{
    ConnectDef, Def, DefId, Diag, ElemKind, Element, LocIdx, ModelDef, ParamDef, ROOT,
};
use crate::names::{FxMap, FxSet};
use crate::netkey::{ConnectProblem, connect_problem};
use netlist_expr::{Expr, is_builtin, parse};
use std::borrow::Cow;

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

/// Names that an expression can use with no `.param`. Only `temper` was
/// probed. `hertz` and `time` are HSPICE names for frequency- and
/// time-dependent values: the checks do not report them.
const KNOWN: [&str; 3] = ["temper", "hertz", "time"];

impl Netlist {
    /// The text of the `m` of element `e` of `def` (`m` is the `Sym` of
    /// `m`), when it is a number <= 0 (with its sign, as written). An
    /// expression is not evaluated here. HSPICE rejects such an R or `X`
    /// line on an instance path (golden `elem_m_zero`, `hier_m_zero`); the
    /// other types the parser reads (C, L, M, Q, D) get the same check.
    pub(crate) fn m_not_positive(&self, def: &Def, e: &Element, m: Sym) -> Option<String> {
        self.m_not_positive_in(e, def.element_params(e), m)
    }

    /// [`Netlist::m_not_positive`] for element `e` with the parameters
    /// `params`.
    pub(crate) fn m_not_positive_in(
        &self,
        e: &Element,
        params: &[ParamDef],
        m: Sym,
    ) -> Option<String> {
        if matches!(
            e.kind,
            ElemKind::Vsource | ElemKind::Isource | ElemKind::Other(_)
        ) {
            return None;
        }
        let p = params.iter().find(|p| p.name == m)?;
        let text = self.param_text(p);
        let value = p.num.or_else(|| {
            let t = text.as_deref()?.trim();
            let (sign, rest) = match t.strip_prefix('-') {
                Some(rest) => (-1.0, rest),
                None => (1.0, t.strip_prefix('+').unwrap_or(t)),
            };
            netlist_expr::scan_number(rest)
                .filter(|&(_, n)| n == rest.len())
                .map(|(x, _)| sign * x)
        })?;
        (value <= 0.0).then(|| {
            text.map(Cow::into_owned)
                .unwrap_or_else(|| value.to_string())
        })
    }
}

/// The counts of the diagnostics of [`check`], for the note of the
/// expanded totals.
#[derive(Debug, Default, Clone, Copy, PartialEq, Eq)]
pub(crate) struct Counts {
    /// The lines of the forms of element lines and `.param` statements.
    pub(crate) forms: usize,
    /// The `.connect` statements of two ports (`connect_ports`).
    pub(crate) connect_ports: usize,
    /// The `.connect` statements that replace ground (`connect_ground`).
    pub(crate) connect_ground: usize,
}

/// Adds the diagnostics of the checks to `diags` (Errors, then the
/// Warnings `connect_unused`) and returns the counts of the Errors. The
/// `.connect` Errors are two ports (`connect_ports`) and ground replaced
/// (`connect_ground`). `on_path`: an instance path from the root reaches
/// the definition. `names`: the checks of undefined names are on. A load
/// Error can skip a statement that defines a name (golden
/// `brace_quoted_param`), and the loader does not read a `.prot` region
/// (Warning `protected_region`; PDK files define names there): then they
/// are off, so that they do not report a name that the deck defines. The
/// Errors come in this order: the top-level `.param` statements, then by
/// definition its element lines, then its `.connect` statements. A
/// Warning `connect_unused` is given in every definition, on an instance
/// path or not, as the Warnings of the forms of `.connect` are
/// (`crate::lower`).
pub(crate) fn check(
    net: &Netlist,
    active: &[bool],
    names: bool,
    on_path: impl Fn(DefId) -> bool,
    diags: &mut Vec<Diag>,
) -> Counts {
    let mut out = Vec::new();
    let sets = Sets::new(net, names);
    if names {
        top_params(net, &sets, &mut out);
    }
    let root = &net.defs[ROOT.idx()];
    let top_names: FxSet<Sym> = root.params.iter().map(|p| p.name).collect();
    let mut cards = Cards::default();
    let mut connect_ports = 0;
    let mut connect_ground = 0;
    let mut warnings = Vec::new();
    for (i, d) in net.defs.iter().enumerate() {
        let id = DefId(i as u32);
        if !active[i] {
            continue;
        }
        unused_connect_nodes(net, id, &mut warnings);
        if !on_path(id) {
            continue;
        }
        for (j, e) in d.elements.iter().enumerate() {
            if e.alter.is_some() {
                continue;
            }
            match e.kind {
                ElemKind::Instance => {
                    if id == ROOT && sets.names {
                        top_override_self(net, d, e, &top_names, &mut out);
                    }
                }
                ElemKind::Other(_) => {}
                _ => element(net, id, j, &sets, &mut cards, &mut out),
            }
        }
        for c in d
            .connects
            .iter()
            .filter(|c| c.alter.is_none() && net.maybe_taken(c))
        {
            if connect_problem(net, id, c) == Some(ConnectProblem::TwoPorts) {
                out.push(two_ports(net, id, c));
                connect_ports += 1;
            }
        }
        for &(i, kept) in net.connect_outcome(id).map_or(&[][..], |u| u.ground_lost()) {
            out.push(ground_lost(net, id, &d.connects[i as usize], kept));
            connect_ground += 1;
        }
    }
    let counts = Counts {
        forms: out.len() - connect_ports - connect_ground,
        connect_ports,
        connect_ground,
    };
    diags.append(&mut out);
    diags.append(&mut warnings);
    counts
}

/// The Warnings of the first-run `.connect` statements of definition `id`
/// that name a node that the definition does not use: HSPICE ignores them
/// (see `crate::netkey`, module `connect`). A statement with a name with
/// a `.` has its own Warning (`connect_hier_name`) and gets no other.
fn unused_connect_nodes(net: &Netlist, id: DefId, out: &mut Vec<Diag>) {
    let Some(union) = net.connect_outcome(id) else {
        return;
    };
    let d = &net.defs[id.idx()];
    for &(i, node) in union.unused() {
        let c = &d.connects[i as usize];
        if matches!(
            connect_problem(net, id, c),
            Some(ConnectProblem::Hierarchical { .. })
        ) {
            continue;
        }
        let node = net.syms.name(node);
        out.push(Diag {
            level: Level::Warning,
            code: "connect_unused",
            message: format!(
                "`.connect {} {}` {} names `{node}`, which no element line and no port of this level uses: HSPICE ignores the statement (\"Node {node} defined in .connect is invalid, the .connect ignored\", decks `connect_unused_node`, `connect2_unused_first`, `connect_global` of `scripts/hspice_kit/connect`). Answers join nothing",
                net.syms.name(c.node1),
                net.syms.name(c.node2),
                net.place(id)
            ),
            loc: Some(c.loc),
        });
    }
}

/// `.connect` statement `c` of definition `id` joins two of its ports: the
/// HSPICE manual says that HSPICE rejects the definition. Answers still
/// join the two ports (see `crate::netkey`).
fn two_ports(net: &Netlist, id: DefId, c: &ConnectDef) -> Diag {
    error(
        "connect_ports",
        format!(
            "`.connect {} {}` joins two ports of subckt `{}`: the HSPICE manual says that it makes the definition repeat a port and that HSPICE rejects it (\"subcircuit definition duplicates node\"). Answers still join the two ports into one net ({MANUAL})",
            net.syms.name(c.node1),
            net.syms.name(c.node2),
            net.def_display(id)
        ),
        c.loc,
    )
}

/// `.connect` statement `c` of definition `id` makes ground part of a net
/// that keeps the node with key `kept`: HSPICE replaces ground, finds no
/// element on it, and rejects the deck. Answers read the net as ground
/// (see `crate::netkey`).
fn ground_lost(net: &Netlist, id: DefId, c: &ConnectDef, kept: u32) -> Diag {
    error(
        "connect_ground",
        format!(
            "`.connect {} {}` {} joins ground to a net that keeps the name `{}`: HSPICE replaces ground by that node (\"Node 0 is replaced by node n\") and rejects the deck (\"No connections on ground node\", decks `connect_ground_second`, `connect3_ground_joins_group` of `scripts/hspice_kit/connect`). Ground is kept only as the first node of the first statement of its net. Answers read the net as ground",
            net.syms.name(c.node1),
            net.syms.name(c.node2),
            net.place(id),
            net.syms.name(Sym(kept))
        ),
        c.loc,
    )
}

/// Names defined in the deck.
struct Sets {
    /// By a `.param`, a header default, an `X`-line override, a `.param`
    /// function, a `.model` card or a sweep (also of a `.data` block),
    /// anywhere, in any run.
    anywhere: FxSet<Sym>,
    /// By a `.model` card, anywhere, in any run.
    models: FxSet<Sym>,
    /// By a `.param` function, anywhere, in any run.
    funcs: FxSet<Sym>,
    /// The `l` cards, anywhere, in any run, with no `level=3` (a card of
    /// that name can be fine in another scope: `rcl_check` decides).
    odd_l: FxSet<Sym>,
    /// The checks of undefined names are on (no load Error, no `.prot`).
    names: bool,
}

impl Sets {
    /// The names defined in `net`; `names`: the checks of undefined names
    /// are on.
    fn new(net: &Netlist, names: bool) -> Sets {
        let mut anywhere: FxSet<Sym> = FxSet::default();
        let mut models: FxSet<Sym> = FxSet::default();
        let mut funcs: FxSet<Sym> = FxSet::default();
        let mut odd_l: FxSet<Sym> = FxSet::default();
        for d in &net.defs {
            anywhere.extend(d.defaults.iter().chain(&d.params).map(|p| p.name));
            funcs.extend(d.funcs.iter().map(|f| f.name));
            models.extend(d.models.iter().map(|m| m.name));
            odd_l.extend(
                d.models
                    .iter()
                    .filter(|m| {
                        net.syms.name(m.kind).eq_ignore_ascii_case("l")
                            && m.level != Some(Some(3.0))
                    })
                    .map(|m| m.name),
            );
            // an `X`-line override defines its name in the new instance,
            // also a name that the subckt does not declare (golden
            // `pe_scope_local`)
            for e in d.elements.iter().filter(|e| e.kind == ElemKind::Instance) {
                anywhere.extend(d.element_params(e).iter().map(|p| p.name));
            }
        }
        anywhere.extend(&models);
        anywhere.extend(&funcs);
        anywhere.extend(net.swept.iter().map(|s| s.name));
        Sets {
            anywhere,
            models,
            funcs,
            odd_l,
            names,
        }
    }
}

fn error(code: &'static str, message: String, e_loc: LocIdx) -> Diag {
    Diag {
        level: Level::Error,
        code,
        message,
        loc: Some(e_loc),
    }
}

/// The first name that `text` uses and that `defined` does not accept, if
/// `text` is an expression. The arguments of a call that is neither a
/// built-in function nor a `.param` function are not names: `v(out)` and
/// `i(v1)` name a node and an element (an output variable).
fn undefined(
    net: &Netlist,
    sets: &Sets,
    text: &str,
    defined: impl Fn(Sym) -> bool,
) -> Option<String> {
    fn walk<'a>(
        e: &'a Expr,
        f: &mut impl FnMut(&'a str) -> bool,
        net: &Netlist,
        sets: &Sets,
    ) -> bool {
        match e {
            Expr::Num(_) => false,
            Expr::Ident(n) => f(n),
            Expr::Call { name, args } => {
                (is_builtin(name) || net.syms.get(name).is_some_and(|s| sets.funcs.contains(&s)))
                    && args.iter().any(|a| walk(a, f, net, sets))
            }
            Expr::Unary { e, .. } => walk(e, f, net, sets),
            Expr::Binary { l, r, .. } => walk(l, f, net, sets) || walk(r, f, net, sets),
            Expr::Ternary { c, t, f: g } => {
                walk(c, f, net, sets) || walk(t, f, net, sets) || walk(g, f, net, sets)
            }
        }
    }
    let e = parse(text).ok()?;
    let mut found = None;
    walk(
        &e,
        &mut |n| {
            let bad = !KNOWN.iter().any(|k| k.eq_ignore_ascii_case(n))
                && !net.syms.get(n).is_some_and(&defined);
            if bad {
                found = Some(n.to_owned());
            }
            bad
        },
        net,
        sets,
    );
    found
}

/// `text` has `word` in it, in any letter case.
fn has(text: &str, word: &str) -> bool {
    text.as_bytes()
        .windows(word.len())
        .any(|w| w.eq_ignore_ascii_case(word.as_bytes()))
}

/// Top-level `.param` statements of the first run whose text names a
/// parameter that no top-level statement defines. HSPICE evaluates each
/// top-level `.param` at the top level, used or not, and rejects the deck
/// (golden `pe_scope_global`, `param_undef_unused`). A definition of an
/// `.alter` block counts, so that the check never reports a name that some
/// run defines. A function body is not checked: HSPICE runs a deck with an
/// unused function whose body names an undefined parameter (golden
/// `func_body_unused`).
fn top_params(net: &Netlist, sets: &Sets, out: &mut Vec<Diag>) {
    let root = &net.defs[ROOT.idx()];
    let mut top: FxSet<Sym> = root.params.iter().map(|p| p.name).collect();
    top.extend(root.funcs.iter().map(|f| f.name));
    top.extend(net.swept.iter().map(|s| s.name));
    // the last definition of each name in the first run wins (golden
    // `dup_param`): only its text is checked
    let mut last: FxMap<Sym, usize> = FxMap::default();
    for (i, p) in root.params.iter().enumerate() {
        if p.alter.is_none() {
            last.insert(p.name, i);
        }
    }
    let rule = "HSPICE evaluates a top-level `.param` at the top level, used or not, and rejects the deck (\"Undefined parameter or function definition\", golden `pe_scope_global`, `param_undef_unused`)";
    for (i, p) in root.params.iter().enumerate() {
        if p.alter.is_some() || p.num.is_some() || last.get(&p.name) != Some(&i) {
            continue;
        }
        let Some(text) = net.param_text(p) else {
            continue;
        };
        if let Some(name) = undefined(net, sets, &text, |s| top.contains(&s)) {
            out.push(error(
                "undefined_param",
                format!(
                    "top-level `.param {}` uses `{name}`, which no top-level `.param` defines: {rule}",
                    net.syms.name(p.name)
                ),
                p.loc,
            ));
        }
    }
}

/// A top-level `X` line with an override whose text names the overridden
/// parameter, when no top-level `.param` defines it: HSPICE looks the name
/// up above the new instance, where nothing defines it (golden
/// `ovr_self_global`). Parameter resolution gives the same reason.
fn top_override_self(
    net: &Netlist,
    root: &Def,
    e: &Element,
    top_names: &FxSet<Sym>,
    out: &mut Vec<Diag>,
) {
    for p in root.element_params(e) {
        if p.num.is_some() || top_names.contains(&p.name) {
            continue;
        }
        let name = net.syms.name(p.name);
        let Some(text) = net.param_text(p) else {
            continue;
        };
        if !has(&text, name) {
            continue;
        }
        let Ok(expr) = parse(&text) else {
            continue;
        };
        if netlist_expr::free_names(&expr)
            .iter()
            .any(|n| n.eq_ignore_ascii_case(name))
        {
            out.push(error(
                "override_self",
                format!(
                    "`{}` at the top level overrides `{name}` with `{text}`, which uses `{name}` itself, and no top-level `.param` defines `{name}`: HSPICE rejects the deck (\"cannot redefine parameter to itself\", golden `ovr_self_global`)",
                    net.syms.name(e.name)
                ),
                e.loc,
            ));
        }
    }
}

/// The card of an `L` line by its definition, model word and value word
/// (the card does not depend on the other words of the line).
type Cards<'n> = FxMap<(DefId, Option<Sym>, Option<Sym>), Option<&'n ModelDef>>;

/// Element line `j` of definition `id`, as its checks read it.
struct Line<'n> {
    net: &'n Netlist,
    id: DefId,
    j: usize,
    d: &'n Def,
    e: &'n Element,
    /// The element name.
    x: &'n str,
}

impl Line<'_> {
    /// Where the line is, in a message (see [`Netlist::place`]).
    fn place(&self) -> String {
        self.net.place(self.id)
    }
}

/// The checks of element line `j` of definition `id` (not an `X` line).
fn element<'n>(
    net: &'n Netlist,
    id: DefId,
    j: usize,
    sets: &Sets,
    cards: &mut Cards<'n>,
    out: &mut Vec<Diag>,
) {
    let d = &net.defs[id.idx()];
    let e = &d.elements[j];
    let line = Line {
        net,
        id,
        j,
        d,
        e,
        x: net.syms.name(e.name),
    };
    let value_word = expression_checks(&line, sets, out);
    if e.model.is_none() {
        return;
    }
    match e.kind {
        ElemKind::Resistor => value_then_model(&line, value_word, out),
        ElemKind::Inductor => inductor_level(&line, value_word, sets, cards, out),
        _ => {}
    }
}

/// The checks of the expressions of the parameters of `line`: a
/// statistical function called directly, and (on a simple R, C or L line)
/// an undefined name. Returns the value of R or L, as written, when it is
/// one word that names a `.model` card (`R1 1 0 rval rmod`, `L1 1 2 lval
/// lmod`).
fn expression_checks(line: &Line<'_>, sets: &Sets, out: &mut Vec<Diag>) -> Option<Sym> {
    let Line { net, d, e, x, .. } = *line;
    let rcl = matches!(
        e.kind,
        ElemKind::Resistor | ElemKind::Capacitor | ElemKind::Inductor
    );
    // an R, C or L line with only nodes, a value and TC numbers: its
    // parameters are expressions (a line with a model word or `key=` is
    // read again by parameter resolution)
    let simple = rcl && e.model.is_none() && d.nodes_end(line.j).is_none();
    // the name of the value of R or L
    let key = match e.kind {
        ElemKind::Resistor => "r",
        ElemKind::Inductor => "l",
        _ => "",
    };
    let mut value_word: Option<Sym> = None;
    for p in d.element_params(e).iter().filter(|p| p.num.is_none()) {
        let Some(text) = net.param_text(p) else {
            continue;
        };
        if !key.is_empty() && net.syms.name(p.name).eq_ignore_ascii_case(key) {
            value_word = net
                .syms
                .get(text.trim())
                .filter(|s| sets.models.contains(s));
        }
        // a `.param` function hides a built-in function of its name
        // (golden `func_shadow_top`, `stat_user_func`)
        if STATISTICAL.iter().any(|f| has(&text, f))
            && let Ok(expr) = parse(&text)
            && let Some(f) = statistical(&expr, &mut |n| {
                net.syms.get(n).is_some_and(|s| sets.funcs.contains(&s))
            })
        {
            out.push(error(
                "statistical_in_element",
                format!(
                    "`{x}` {} calls `{f}()` in `{}` = `{text}`: HSPICE rejects a statistical function directly in an element expression (\"cannot be defined in expressions directly\", golden `stat_direct`, `stat_in_mos`); it belongs in a `.param`",
                    line.place(),
                    net.syms.name(p.name).to_ascii_lowercase(),
                ),
                e.loc,
            ));
        } else if simple
            && sets.names
            && let Some(name) = undefined(net, sets, &text, |s| sets.anywhere.contains(&s))
        {
            out.push(error(
                "undefined_param",
                format!(
                    "`{x}` {} uses `{name}`, which no `.param`, subckt default, `X`-line override or `.model` card of the deck defines: HSPICE rejects the deck (\"Undefined parameter or function definition\", golden `unquoted_space`)",
                    line.place()
                ),
                e.loc,
            ));
        }
    }
    value_word
}

/// An R line with a model word whose value `value_word` names a model
/// card too (`res_name_model`). `rcl_check` looks the cards up: only for a
/// line that can fail.
fn value_then_model(line: &Line<'_>, value_word: Option<Sym>, out: &mut Vec<Diag>) {
    if value_word.is_some()
        && let (Some(why), _) = line
            .net
            .rcl_check(line.id, crate::model::ElemRef::Line(line.j))
    {
        out.push(error(
            "name_then_model",
            format!("`{}` {}: {why}", line.x, line.place()),
            line.e.loc,
        ));
    }
}

/// `L1 1 2 1n lmod` with `.model lmod l` and no `level=3` (a `level` that
/// is an expression is not checked). HSPICE reads a name, then a model
/// name, on an L line as a value and a model (`ind_name_model`), so the
/// line has no other reason to fail. `value_word`: see
/// [`expression_checks`].
fn inductor_level<'n>(
    line: &Line<'n>,
    value_word: Option<Sym>,
    sets: &Sets,
    cards: &mut Cards<'n>,
    out: &mut Vec<Diag>,
) {
    let Line { net, id, e, .. } = *line;
    let odd = |s: Option<Sym>| s.is_some_and(|s| sets.odd_l.contains(&s));
    if (odd(e.model) || odd(value_word))
        && let Some(md) = *cards
            .entry((id, e.model, value_word))
            .or_insert_with(|| net.rcl_check(id, crate::model::ElemRef::Line(line.j)).1)
        && net.syms.name(md.kind).eq_ignore_ascii_case("l")
        && md.level.is_none_or(|l| l.is_some_and(|l| l != 3.0))
    {
        out.push(error(
            "inductor_model_level",
            format!(
                "`{}` {} uses the model `{}`, an `l` card whose `level` is not 3 (the last `level` key counts): HSPICE rejects the deck (\"is not for L_element, its level must be 3\", golden `ind_model_nolevel`, `ind_level_twice`)",
                line.x,
                line.place(),
                net.syms.name(md.name)
            ),
            e.loc,
        ));
    }
}
