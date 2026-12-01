//! How HSPICE reads the tokens after the nodes of an R, C or L line: which
//! word is the value, which the model, which TC1 and TC2, and whether
//! HSPICE rejects the line. The reading does not depend on the instance
//! path. `resolve_element`, `element_info`, `resolve_model` and the load
//! checks of `crate::rejects` all read a line this way.
//!
//! A word after the nodes is a model only when a `.model` card of that
//! name is visible (golden `res_model`). With no such card, `R1 a 0 rval
//! 0.004` reads as the value `rval` and TC1 0.004 (golden
//! `res_tc_positional`, `rcl_param_tc`), and `L1 a b lval lmod` as the
//! value `lval` and the model `lmod` (golden `ind_value_model`), each with
//! a caveat; an `r=` after such a name is not used (golden
//! `rcl_kw_after_more`).

use crate::{
    Netlist,
    api::NameText,
    intern::Sym,
    lower::{after_eq, next_token, one_line},
    model::{DefId, ElemIdx, ElemKind, Element, LocIdx, ModelDef, ParamDef, ROOT},
    params::{loc_str, param_text},
};
use netlist_expr::Expr;
use std::borrow::Cow;

/// The words of a reason after which HSPICE stops.
const REJECTS: &str = "rejects the deck";

/// One parameter of an R, C or L line, as HSPICE reads it.
pub(crate) struct RclItem<'n> {
    pub(crate) name: String,
    pub(crate) sym: Option<Sym>,
    pub(crate) src: RclSrc<'n>,
    pub(crate) caveats: Vec<String>,
}

/// Where the value of an [`RclItem`] comes from.
pub(crate) enum RclSrc<'n> {
    /// A parameter of the line.
    Param(&'n ParamDef),
    /// A word of the line read as the value (a word that names no visible
    /// `.model`), on line `LocIdx`.
    Word(String, LocIdx),
    /// No value, for this reason (the parameter of the line, if any).
    Fail(String, Option<&'n ParamDef>),
}

/// An R, C or L line as HSPICE reads it.
pub(crate) struct RclReading<'n> {
    /// The parameters; the value is named `r`, `c` or `l`.
    pub(crate) items: Vec<RclItem<'n>>,
    /// The model.
    pub(crate) model: Option<Sym>,
    /// The caveats on the element.
    pub(crate) caveats: Vec<String>,
    /// HSPICE rejects the line, for this reason (also the reason of the
    /// value's item): `R1 1 0 rval rmod` (golden `res_name_model`).
    pub(crate) rejected: Option<String>,
}

/// The reason of a line with no value.
const NO_VALUE: &str = "the line has no value";

/// The caveat of a model word `m` that names no visible card.
fn no_card(m: &str) -> String {
    format!("no `.model {m}` card is visible from the line")
}

/// The reason of `R1 1 0 rval rmod`, `C1 1 0 cval cmod`: a value `mname`,
/// then the model name `w` (for an R line, HSPICE rejects it).
fn name_then_model(kind: ElemKind, mname: &str, w: &str) -> String {
    if kind == ElemKind::Resistor {
        format!(
            "`{mname}` is followed by the model name `{w}`: HSPICE reads `{mname}` as a third node and {REJECTS} (golden `res_value_model`, `res_name_model`)"
        )
    } else {
        format!(
            "`{mname}` is followed by the model name `{w}`: HSPICE does not read `{mname}` as the value; it uses a capacitance of 0 and warns (golden `cap_value_model`, `cap_name_model`)"
        )
    }
}

/// The parts of an R, C or L line that its reading looks at, found once.
struct RclLine<'n> {
    holder: DefId,
    e: &'n Element,
    params: &'n [ParamDef],
    /// The value's name: `r`, `c` or `l`.
    key: &'static str,
    /// The index of the value among `params`.
    vi: Option<usize>,
    /// The end of the second node token.
    nodes_end: Option<usize>,
    /// The end of the model token, when it is the first token after the
    /// nodes.
    model_end: Option<usize>,
}

impl<'n> RclLine<'n> {
    fn new(net: &'n Netlist, holder: DefId, i: ElemIdx) -> Self {
        let d = &net.defs[holder.idx()];
        let e = &d.elements[i];
        let params = d.element_params(e);
        let key = match e.kind {
            ElemKind::Resistor => "r",
            ElemKind::Capacitor => "c",
            _ => "l",
        };
        let ksym = net.syms.get(key);
        let nodes_end = d.nodes_end(i);
        RclLine {
            holder,
            e,
            params,
            key,
            vi: params.iter().position(|p| Some(p.name) == ksym),
            nodes_end,
            model_end: net.model_end(e, nodes_end),
        }
    }

    /// The visible card `m`.
    fn card(&self, net: &'n Netlist, m: Sym) -> Option<&'n ModelDef> {
        net.visible_model(self.holder, m)
    }

    /// The visible card named by the word `w`.
    fn card_named(&self, net: &'n Netlist, w: &str) -> Option<&'n ModelDef> {
        net.syms.get(w).and_then(|m| self.card(net, m))
    }
}

/// How HSPICE reads the tokens after the nodes of an R, C or L line.
enum RclForm<'n> {
    /// `R1 a b 2k`, `R1 a b r=2k`: the parameters as they are.
    Plain,
    /// `R1 a b rmod 2k`: the model, with a visible card, and the value.
    ModelCard(&'n ModelDef),
    /// `R1 a b rmod`: one bare name that names a visible card is the model
    /// (golden `res_model`); the value is the card's.
    ModelOnly(&'n ModelDef),
    /// No value (with the model word of the line, if any).
    NoValue,
    /// `R1 a b 'rval' r=5k`: a quoted expression in the place of the
    /// value, then the words `rest`.
    QuotedValue {
        text: Cow<'n, str>,
        rest: Vec<&'n str>,
    },
    /// `r6 6 0 rval r=5k`: a name with no visible card before the `key=`
    /// value is the value, and the words `tcs` after it are TC1, TC2;
    /// `L1 a b lval lmod l=5n` also has a model word after it, with its
    /// visible card.
    NameBeforeKey {
        tcs: Vec<&'n str>,
        then_model: Option<(&'n str, Option<&'n ModelDef>)>,
    },
    /// `L1 a b 1n lmod`, `L1 a b 1n lmod l=5n`: a value, then a model
    /// word with no visible card.
    ValueThenModel,
    /// `R1 1 0 rval rmod`: a value, then the word of a visible card.
    NameModel { word: &'n str, card: &'n ModelDef },
    /// `L1 a b lval lmod`: a model word with no visible card is the value,
    /// and the word after it the model (golden `ind_value_model`).
    InductorValueModel { word: &'n str },
    /// `R1 a 0 rval 0.004`: a model word with no visible card is the
    /// value, and the numbers after it TC1, TC2.
    ShiftedTc,
}

/// What the value before a `key=` value is.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum ValueText {
    /// A name that names no visible `.model` card.
    Name,
    /// A quoted expression.
    Quoted,
}

impl<'n> RclItem<'n> {
    fn param(net: &Netlist, p: &'n ParamDef) -> Self {
        RclItem {
            name: net.syms.name(p.name).to_owned(),
            sym: Some(p.name),
            src: RclSrc::Param(p),
            caveats: Vec::new(),
        }
    }

    /// An item named by the built-in name `name` (lowercase).
    fn named(net: &Netlist, name: &str, src: RclSrc<'n>) -> Self {
        RclItem {
            name: name.to_owned(),
            sym: net.syms.get(name),
            src,
            caveats: Vec::new(),
        }
    }
}

impl Netlist {
    /// The parameter `p` of an element line is written as `key=value` (a
    /// `=` before its text, also before a quote), not as a bare token.
    pub(crate) fn after_eq(&self, p: &ParamDef) -> bool {
        p.text.is_some_and(|t| {
            after_eq(
                self.files[t.file as usize].text.as_bytes(),
                t.start as usize,
            )
        })
    }

    /// The token right after the text of `p` on its statement.
    fn word_after(&self, p: &ParamDef) -> Option<&str> {
        let t = p.text?;
        let text = &self.files[t.file as usize].text;
        let b = text.as_bytes();
        let mut at = t.end as usize;
        if b.get(at) == Some(&b'\'') {
            at += 1;
        }
        let start = next_token(b, at)?;
        let end = b[start..]
            .iter()
            .position(|&c| c.is_ascii_whitespace() || c == b'$')
            .map_or(b.len(), |n| start + n);
        text.get(start..end)
    }

    /// The token of the R, C or L line `e` that starts first at or after
    /// byte `at`, before the first `key=value`: its start and end. A quoted
    /// expression is one token.
    fn token_from(&self, e: &Element, at: usize) -> Option<(usize, usize)> {
        let b = self.files[e.loc.file as usize].text.as_bytes();
        let start = next_token(b, at)?;
        let end = if b[start] == b'\'' {
            b[start + 1..]
                .iter()
                .position(|&c| c == b'\'')
                .map_or(b.len(), |n| start + n + 2)
        } else {
            b[start..]
                .iter()
                .position(|&c| c.is_ascii_whitespace() || matches!(c, b'$' | b'='))
                .map_or(b.len(), |n| start + n)
        };
        // `r=5k`, `r = 5k`: the keywords start
        if end == start
            || b.get(end) == Some(&b'=')
            || next_token(b, end).is_some_and(|n| b[n] == b'=')
        {
            return None;
        }
        Some((start, end))
    }

    /// The tokens of the R, C or L line `e` from byte `at`, before the
    /// first `key=value`, at most 4 (`R1 a b rval 0.004 1e-5 r=5k` gives
    /// `0.004`, `1e-5` after `rval`).
    fn words_from(&self, e: &Element, mut at: usize) -> Vec<&str> {
        let text = &self.files[e.loc.file as usize].text;
        let mut out = Vec::new();
        while out.len() < 4
            && let Some((start, end)) = self.token_from(e, at)
        {
            out.push(&text[start..end]);
            at = end;
        }
        out
    }

    /// The end of the model token of the R, C or L line `e`, whose second
    /// node token ends at byte `nodes_end`, when it is the first token
    /// after the nodes (`R1 a b rval 0.004 r=5k`).
    fn model_end(&self, e: &Element, nodes_end: Option<usize>) -> Option<usize> {
        let m = self.syms.name(e.model?);
        let (start, end) = self.token_from(e, nodes_end?)?;
        let text = &self.files[e.loc.file as usize].text;
        text[start..end].eq_ignore_ascii_case(m).then_some(end)
    }

    /// The token of the R, C or L line `e` that starts first at or after
    /// byte `at` when it is a quoted expression (`R1 a b 'rval' r=5k`): its
    /// text inside the quotes, on one line (without the `+` markers of a
    /// text that goes on on a `+` line, as `param_text` gives it; a `$` and
    /// a `*` comment line inside the quotes are kept, see
    /// `crate::lower::one_line`), and the end of the token.
    fn quoted_at(&self, e: &Element, at: usize) -> Option<(Cow<'_, str>, usize)> {
        let (start, end) = self.token_from(e, at)?;
        let token = &self.files[e.loc.file as usize].text[start..end];
        let inner = token.strip_prefix('\'')?;
        let inner = inner.strip_suffix('\'').unwrap_or(inner);
        Some((one_line(inner, true), end))
    }

    /// The text of `p` when it is one bare name (not quoted, not a
    /// number).
    fn plain_word(&self, p: &ParamDef) -> Option<&str> {
        let t = p.text?;
        if p.num.is_some() {
            return None;
        }
        let text = &self.files[t.file as usize].text;
        if t.start > 0 && text.as_bytes()[t.start as usize - 1] == b'\'' {
            return None;
        }
        let word = text[t.start as usize..t.end as usize].trim();
        matches!(netlist_expr::parse(word), Ok(Expr::Ident(_))).then_some(word)
    }

    /// The `.model` card `m` of the first run that is visible from
    /// definition `def`: in it, in a definition it is written inside, or
    /// at the top level, the nearest one (the rule of the hierarchy
    /// analysis for `X` lines).
    pub(crate) fn visible_model(&self, def: DefId, m: Sym) -> Option<&ModelDef> {
        let mut at = Some(def);
        while let Some(d) = at {
            let found = self.defs[d.idx()]
                .models
                .iter()
                .find(|md| md.name == m && md.alter.is_none());
            if found.is_some() {
                return found;
            }
            at = (d != ROOT).then(|| self.defs[d.idx()].parent.unwrap_or(ROOT));
        }
        None
    }

    /// For R, C or L line `i` of `holder`, as `resolve_element` reads it:
    /// the reason HSPICE rejects the line (`R1 1 0 rval rmod`, golden
    /// `res_name_model`), and its visible model card (the load checks of
    /// `crate::rejects`).
    pub(crate) fn rcl_check(
        &self,
        holder: DefId,
        i: ElemIdx,
    ) -> (Option<String>, Option<&ModelDef>) {
        let reading = self.read_rcl(holder, i);
        let model = reading.model.and_then(|m| self.visible_model(holder, m));
        (reading.rejected, model)
    }

    /// The model of element `i` of `holder` as HSPICE reads the line: for
    /// an R, C or L line with a model word, the reading of
    /// [`Netlist::read_rcl`] (`R1 1 0 rval 0.004` has no model when no
    /// `.model rval` is visible: `rval` is the value, golden
    /// `rcl_param_tc`); else the model word of the line.
    pub(crate) fn elem_model(&self, holder: DefId, i: ElemIdx) -> Option<Sym> {
        let e = &self.defs[holder.idx()].elements[i];
        match e.kind {
            ElemKind::Resistor | ElemKind::Capacitor | ElemKind::Inductor if e.model.is_some() => {
                self.read_rcl(holder, i).model
            }
            _ => e.model,
        }
    }

    /// For R, C or L line `i` of `holder`: the model and the parameters
    /// (name, text) as HSPICE reads the tokens after the nodes, as
    /// `resolve_element` reads them (`R1 1 0 rval 0.004` is `r=rval`,
    /// `tc1=0.004` with no `.model rval`, golden `rcl_param_tc`), and the
    /// reasons the line has no value or HSPICE rejects it. `None` for
    /// another type.
    pub(crate) fn rcl_reading(
        &self,
        holder: DefId,
        i: ElemIdx,
    ) -> Option<(Option<Sym>, Vec<NameText>, Vec<String>)> {
        let e = &self.defs[holder.idx()].elements[i];
        if !matches!(
            e.kind,
            ElemKind::Resistor | ElemKind::Capacitor | ElemKind::Inductor
        ) {
            return None;
        }
        let reading = self.read_rcl(holder, i);
        let mut params = Vec::new();
        let mut why = Vec::new();
        for it in reading.items {
            let text = match it.src {
                RclSrc::Param(p) => Some(self.name_text(p).text),
                RclSrc::Word(w, _) => Some(w),
                RclSrc::Fail(reason, p) => {
                    why.push(reason);
                    p.map(|p| self.name_text(p).text)
                }
            };
            if let Some(text) = text {
                params.push(NameText {
                    name: it.name,
                    text,
                });
            }
        }
        Some((reading.model, params, why))
    }

    /// R, C or L line `i` of `holder`, read as HSPICE reads the tokens
    /// after the nodes: the line is classified into a form, and the items
    /// are built from it.
    pub(crate) fn read_rcl(&self, holder: DefId, i: ElemIdx) -> RclReading<'_> {
        let line = RclLine::new(self, holder, i);
        let form = self.classify(&line);
        self.build(&line, form)
    }

    /// The form of the R, C or L line `l`.
    fn classify<'n>(&'n self, l: &RclLine<'n>) -> RclForm<'n> {
        let e = l.e;
        let Some(vi) = l.vi else {
            return RclForm::NoValue;
        };
        let v = &l.params[vi];
        if let Some((text, end)) = self.quoted_value(l) {
            let mut rest = self.words_from(e, end);
            // `L1 a b 'lval' lmod l=5n`: the value, then the model (golden
            // `ind_value_model`)
            if let Some(m) = e.model
                && l.model_end.is_none()
                && rest
                    .first()
                    .is_some_and(|w| w.eq_ignore_ascii_case(self.syms.name(m)))
            {
                rest.remove(0);
            }
            return RclForm::QuotedValue { text, rest };
        }
        let Some(m) = e.model else {
            let card = (!self.after_eq(v))
                .then(|| self.plain_word(v))
                .flatten()
                .and_then(|w| l.card_named(self, w));
            return card.map_or(RclForm::Plain, RclForm::ModelOnly);
        };
        if let Some(md) = l.card(self, m) {
            return RclForm::ModelCard(md);
        }
        let mname = self.syms.name(m);
        if self.after_eq(v) {
            return match l.model_end {
                // `L1 a b 1n lmod l=5n`: the model comes after a number
                // value, which `l=` replaces (golden `elem_dup_kw`)
                None => RclForm::ValueThenModel,
                Some(at) => self.name_before_key_form(l, at),
            };
        }
        if self
            .word_after(v)
            .is_some_and(|w| w.eq_ignore_ascii_case(mname))
        {
            // `L1 a b 1n lmod`: the value, then the model
            return RclForm::ValueThenModel;
        }
        let word = self.plain_word(v);
        match word {
            Some(w) if e.kind != ElemKind::Inductor => match l.card_named(self, w) {
                Some(card) => RclForm::NameModel { word: w, card },
                None => RclForm::ShiftedTc,
            },
            Some(w) => RclForm::InductorValueModel { word: w },
            None => RclForm::ShiftedTc,
        }
    }

    /// `R1 a b 'rval' r=5k`: a quoted expression in the place of the
    /// value, which the `key=` value replaced in the parameters: right
    /// after the nodes, or after the name of a visible model card that
    /// comes first (`R1 a b rmod 'rval' r=5k`); an L line can also have its
    /// model after it. Its text and the end of its token.
    fn quoted_value<'n>(&'n self, l: &RclLine<'n>) -> Option<(Cow<'n, str>, usize)> {
        let e = l.e;
        if !self.after_eq(&l.params[l.vi?]) {
            return None;
        }
        match (e.model, l.model_end) {
            // a first name with no visible card is the value (golden
            // `rcl_kw_after_more`)
            (Some(m), Some(at)) => l.card(self, m).and_then(|_| self.quoted_at(e, at)),
            (Some(_), None) if e.kind != ElemKind::Inductor => None,
            _ => self.quoted_at(e, l.nodes_end?),
        }
    }

    /// `r6 6 0 rval r=5k`: a name that names no visible card before the
    /// `key=` value, whose token ends at byte `at`; HSPICE uses the name as
    /// the value and not the `r=` after it (golden `rcl_kw_after_more`,
    /// `rcl_tc_kw_after`).
    fn name_before_key_form<'n>(&'n self, l: &RclLine<'n>, at: usize) -> RclForm<'n> {
        let rest = self.words_from(l.e, at);
        let first = rest
            .first()
            .copied()
            .filter(|w| matches!(netlist_expr::parse(w), Ok(Expr::Ident(_))));
        let first_card = first.and_then(|w| l.card_named(self, w));
        match (first, first_card) {
            (Some(w), Some(card)) if l.e.kind != ElemKind::Inductor => {
                RclForm::NameModel { word: w, card }
            }
            // `L1 a b lval lmod l=5n`: the value, then the model (golden
            // `ind_value_model`)
            (Some(w), card) if l.e.kind == ElemKind::Inductor => RclForm::NameBeforeKey {
                tcs: rest[1..].to_vec(),
                then_model: Some((w, card)),
            },
            _ => RclForm::NameBeforeKey {
                tcs: rest,
                then_model: None,
            },
        }
    }

    /// The reading of the line `l` in the form `form`.
    fn build<'n>(&'n self, l: &RclLine<'n>, form: RclForm<'n>) -> RclReading<'n> {
        let e = l.e;
        let params = l.params;
        let mname = e.model.map_or("", |m| self.syms.name(m));
        let mut items: Vec<RclItem<'n>> = params.iter().map(|p| RclItem::param(self, p)).collect();
        let mut model = e.model;
        let mut caveats = Vec::new();
        let mut rejected = None;
        let vi = l.vi.unwrap_or_default();
        match form {
            RclForm::Plain => {}
            RclForm::ModelCard(md) => items[vi].caveats.push(self.model_caveat(md)),
            RclForm::ModelOnly(md) => {
                model = Some(md.name);
                items[vi].src = RclSrc::Fail(self.model_only(md), Some(&params[vi]));
            }
            RclForm::NoValue => {
                if e.model.is_some() {
                    caveats.push(no_card(mname));
                }
                let none = RclSrc::Fail(NO_VALUE.to_owned(), None);
                items.insert(0, RclItem::named(self, l.key, none));
            }
            RclForm::QuotedValue { text, rest } => {
                let (quoted, caveat) = self.quoted_items(l, &text, &rest);
                items = quoted;
                caveats.extend(caveat);
            }
            RclForm::NameBeforeKey { tcs, then_model } => {
                let v = &params[vi];
                let mut why = vec![self.before_key_why(v, mname, &tcs, e.kind, ValueText::Name)];
                model = None;
                if let Some((w, card)) = then_model {
                    model = card.map(|md| md.name);
                    why.push(format!(
                        "`{w}` after it is the model, as in `L1 1 2 1n lmod` (golden `ind_value_model`)"
                    ));
                    caveats.push(card.map_or_else(|| no_card(w), |md| self.model_caveat(md)));
                }
                items = self.name_before_key(params, vi, mname, &tcs, why);
            }
            RclForm::ValueThenModel => caveats.push(no_card(mname)),
            RclForm::NameModel { word, card } => {
                model = Some(card.name);
                let why = name_then_model(e.kind, mname, word);
                if e.kind == ElemKind::Resistor {
                    rejected = Some(why.clone());
                }
                items[vi].src = RclSrc::Fail(why, Some(&params[vi]));
            }
            RclForm::InductorValueModel { word } => {
                let v = &params[vi];
                items[vi] = RclItem {
                    src: RclSrc::Word(mname.to_owned(), v.loc),
                    caveats: vec![format!(
                        "`{mname}` names no visible `.model` card, so it is read as the value and `{word}` as the model, as in `L1 1 2 1n lmod` (golden `ind_value_model`; with a parameter name as the value, golden `ind_name_model`)"
                    )],
                    ..RclItem::param(self, v)
                };
                model = self.syms.get(word);
                match model.and_then(|m| l.card(self, m)) {
                    Some(md) => items[vi].caveats.push(self.model_caveat(md)),
                    None => caveats.push(no_card(word)),
                }
            }
            RclForm::ShiftedTc => {
                model = None;
                items = self.shifted_tc(params, vi, mname);
            }
        }
        // the value has a fixed name, whatever the deck's spelling of
        // `r=` or of a `.param R`
        let ksym = self.syms.get(l.key);
        for it in &mut items {
            if it.sym.is_some() && it.sym == ksym {
                l.key.clone_into(&mut it.name);
            }
        }
        RclReading {
            items,
            model,
            caveats,
            rejected,
        }
    }

    /// The items of `R1 a b 'rval' r=5k` (the form
    /// [`RclForm::QuotedValue`] with the quoted `text` and the words
    /// `rest`), and the caveat on the model of the line, if it has one.
    fn quoted_items<'n>(
        &'n self,
        l: &RclLine<'n>,
        text: &str,
        rest: &[&str],
    ) -> (Vec<RclItem<'n>>, Option<String>) {
        let e = l.e;
        let vi = l.vi.expect("a quoted value replaces the value");
        let v = &l.params[vi];
        let mut why = vec![self.before_key_why(v, text, rest, e.kind, ValueText::Quoted)];
        let mut caveat = None;
        if let Some(m) = e.model {
            let mname = self.syms.name(m);
            why.push(if l.model_end.is_some() {
                format!(
                    "`{mname}` before it is the model, as in `R1 1 0 rmod 2k` (golden `res_model`); a quoted value after a model name, then the `{}=`, was not probed",
                    l.key
                )
            } else {
                format!(
                    "`{mname}` after it is the model, as in `L1 1 2 1n lmod` (golden `ind_value_model`); with a quoted value this was not probed"
                )
            });
            caveat = Some(
                l.card(self, m)
                    .map_or_else(|| no_card(mname), |md| self.model_caveat(md)),
            );
        }
        (self.name_before_key(l.params, vi, text, rest, why), caveat)
    }

    /// The caveat on a value whose element has the visible model card
    /// `md`.
    fn model_caveat(&self, md: &ModelDef) -> String {
        let mut c = format!(
            "the element has the model `{}` (`.model` at {}): some parameters of the card (a scale, a TC) can change the effective value, and this value does not use them (resolve_model gives the card's parameters)",
            self.syms.name(md.name),
            loc_str(self, md.loc)
        );
        for o in self.defs[ROOT.idx()]
            .models
            .iter()
            .filter(|o| o.name == md.name)
        {
            if let Some(a) = o.alter {
                c.push_str(&format!(
                    ". `.alter #{a}` at {} defines the model again (this is the first run)",
                    loc_str(self, o.loc)
                ));
            }
        }
        c
    }

    /// Why the value of `R1 a b rmod`, whose one bare name names the
    /// visible model card `md`, is not known.
    fn model_only(&self, md: &ModelDef) -> String {
        let name = self.syms.name(md.name);
        format!(
            "`{name}` is a model (`.model {name} {}` at {}): the value comes from the model card, which this query does not read (resolve_model gives the card's parameters)",
            self.syms.name(md.kind),
            loc_str(self, md.loc)
        )
    }

    /// The caveat on the value `value` (a name that names no visible
    /// `.model` card, or the text of a quoted expression, see [`ValueText`])
    /// right after the nodes of an R, C or L line, before the `key=` value
    /// `v`, with the words `tcs` between them (see
    /// [`Netlist::name_before_key`]).
    fn before_key_why(
        &self,
        v: &ParamDef,
        value: &str,
        tcs: &[&str],
        kind: ElemKind,
        form: ValueText,
    ) -> String {
        let quoted = form == ValueText::Quoted;
        let kv = format!("{}={}", self.syms.name(v.name), param_text(self, v));
        let mut why = if quoted {
            format!(
                "the quoted expression `'{value}'` in the place of the value is the value: HSPICE uses it and not the `{kv}` after it, on R, C and L lines (golden `rcl_quoted_sticky_local`, `rcl_quoted_more`); a number there gives the `{kv}` value (golden `elem_dup_kw`)"
            )
        } else {
            format!(
                "`{value}` names no visible `.model` card, so it is read as the value: HSPICE uses it and not the `{kv}` after it (golden `rcl_kw_after_more`: `r6 6 0 rval r=5k` gives 2k; a number before `r=` gives the `r=` value, golden `elem_dup_kw`)"
            )
        };
        if !tcs.is_empty() {
            why.push_str(if quoted {
                ". The numbers after it are TC1 and TC2, as after a name (golden `rcl_tc_kw_after`; not probed after a quoted expression)"
            } else {
                ". The numbers after the name are TC1 and TC2 (golden `rcl_tc_kw_after`)"
            });
        }
        if let Some(w) = tcs.get(2) {
            why.push_str(&format!(
                ". The third number after the value (`{w}`) has no place and is not used"
            ));
        }
        if kind != ElemKind::Resistor && !quoted {
            // golden `rcl_name_first_cl`, `ind_name_model`: C and L with a
            // name, then TC1 and TC2, and no keyword
            why.push_str(&format!(
                ". A name before the `{}=` was probed for R only",
                self.syms.name(v.name)
            ));
        }
        why
    }

    /// The items of `R1 a b rval 0.004 1e-5 r=5k`, where `rval` names no
    /// visible `.model` card and the `key=` value `params[vi]` follows:
    /// HSPICE uses the name as the value and not the `key=` value (golden
    /// `rcl_kw_after_more`: `r6 6 0 rval r=5k` gives 2k, and `r8 8 0 rval
    /// 0.004 r=5k` 2k with TC1 0.004), and the words `tcs` after the name
    /// are TC1, TC2 (golden `rcl_tc_kw_after`). The same for a quoted
    /// expression `R1 a b 'rval' r=5k` (golden `rcl_quoted_sticky_local`,
    /// `rcl_quoted_more`). A keyword `tc1=` or `tc2=` wins over the word in
    /// its place, as in [`Netlist::shifted_tc`]. `value`: the text of the
    /// value; `caveats`: the caveats on it.
    fn name_before_key<'n>(
        &'n self,
        params: &'n [ParamDef],
        vi: usize,
        value: &str,
        tcs: &[&str],
        mut caveats: Vec<String>,
    ) -> Vec<RclItem<'n>> {
        let (tc1, tc2) = (self.syms.get("tc1"), self.syms.get("tc2"));
        let is_tc = |p: &ParamDef, s: Option<Sym>| s.is_some() && Some(p.name) == s;
        let kw = |s: Option<Sym>| params.iter().rfind(|p| is_tc(p, s) && self.after_eq(p));
        let v = &params[vi];
        let mut out: Vec<RclItem<'n>> = Vec::with_capacity(params.len() + 2);
        for (idx, p) in params.iter().enumerate() {
            if idx == vi {
                out.push(RclItem {
                    src: RclSrc::Word(value.to_owned(), v.loc),
                    caveats: std::mem::take(&mut caveats),
                    ..RclItem::param(self, v)
                });
                for (s, name, w) in [(tc1, "tc1", tcs.first()), (tc2, "tc2", tcs.get(1))] {
                    match (kw(s), w) {
                        (Some(k), _) => out.push(RclItem::param(self, k)),
                        (None, Some(w)) => {
                            // a quoted word can go on on a `+` line
                            let w = one_line(w, false).into_owned();
                            out.push(RclItem::named(self, name, RclSrc::Word(w, v.loc)));
                        }
                        (None, None) => {}
                    }
                }
            } else if !is_tc(p, tc1) && !is_tc(p, tc2) {
                out.push(RclItem::param(self, p));
            }
        }
        out
    }

    /// The items of `R1 a 0 rval 0.004 1e-5`, where `rval` names no visible
    /// `.model` card (stored as model `rval`, value `0.004`, `tc1` `1e-5`):
    /// the value `rval`, then TC1 and TC2 from the numbers after it (golden
    /// `res_tc_positional`, `rcl_param_tc`). A third number has no place.
    /// A keyword `tc1=` or `tc2=` wins over the number in its place (the
    /// last value wins, golden `elem_dup_kw`; the lowering keeps only the
    /// keyword when it replaced the stored `tc1`, so the number after the
    /// value is read again from the line).
    fn shifted_tc<'n>(
        &'n self,
        params: &'n [ParamDef],
        vi: usize,
        mname: &str,
    ) -> Vec<RclItem<'n>> {
        let (tc1, tc2) = (self.syms.get("tc1"), self.syms.get("tc2"));
        let v = &params[vi];
        let positional = |p: &ParamDef| !self.after_eq(p);
        let is_tc = |p: &ParamDef, s: Option<Sym>| s.is_some() && Some(p.name) == s;
        let kw = |s: Option<Sym>| params.iter().rfind(|p| is_tc(p, s) && !positional(p));
        let (kw1, kw2) = (kw(tc1), kw(tc2));
        // the number right after the value: the stored positional `tc1`,
        // else the token after the value on the line
        let second = params.iter().find(|p| is_tc(p, tc1) && positional(p));
        let second_word = match second {
            Some(_) => None,
            None => self
                .word_after(v)
                .filter(|w| {
                    let unsigned = w.strip_prefix(['-', '+']).unwrap_or(w);
                    matches!(netlist_expr::parse(unsigned), Ok(Expr::Num(_)))
                })
                .map(str::to_owned),
        };
        let third = params.iter().find(|p| is_tc(p, tc2) && positional(p));
        let vtext = param_text(self, v);
        let mut why = format!(
            "`{mname}` names no visible `.model` card, so it is read as the value and `{vtext}` as TC1, as in `R1 1 0 1k 0.004` (golden `res_tc_positional`, `cl_tc_positional`; with a parameter name as the value, golden `rcl_param_tc`, `rcl_name_first_cl`)"
        );
        if let Some(p) = third {
            why.push_str(&format!(
                ". The third number after the value (`{}`) has no place and is not used",
                param_text(self, p)
            ));
        }
        let mut out: Vec<RclItem<'n>> = Vec::with_capacity(params.len() + 1);
        for (idx, p) in params.iter().enumerate() {
            if idx == vi {
                out.push(RclItem {
                    src: RclSrc::Word(mname.to_owned(), v.loc),
                    caveats: vec![why.clone()],
                    ..RclItem::param(self, v)
                });
                out.push(match kw1 {
                    Some(k) => RclItem::param(self, k),
                    None => RclItem::named(self, "tc1", RclSrc::Param(v)),
                });
                match (kw2, second, &second_word) {
                    (Some(k), ..) => out.push(RclItem::param(self, k)),
                    (None, Some(p), _) => out.push(RclItem::named(self, "tc2", RclSrc::Param(p))),
                    (None, None, Some(w)) => {
                        out.push(RclItem::named(self, "tc2", RclSrc::Word(w.clone(), v.loc)));
                    }
                    (None, None, None) => {}
                }
            } else if !is_tc(p, tc1) && !is_tc(p, tc2) {
                out.push(RclItem::param(self, p));
            }
        }
        out
    }
}
