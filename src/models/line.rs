//! A MOSFET line as the selector reads it: which word is the model name, the
//! values after it, and the size of the transistor.

use super::{
    bin_rules::{BadSize, Size, bad_multiplier},
    error::SelectError,
    options::Options,
};
use crate::{
    ast::{KeyValue, Value},
    eval::Scope,
    instance::{MOSFET, is_key_place, is_off, plain_word},
};
use std::{borrow::Cow, iter::once};

/// The parameters of an instance line that the size of a MOSFET is made of
pub(super) const SIZES: [&str; 7] = ["l", "w", "nf", "wnflag", "nfin", "wsheet", "m"];

/// The parameters that the first values after the model name give
const POSITIONAL: [&str; 2] = ["l", "w"];

/// The most nodes that HSPICE reads before the model name of a MOSFET
/// (decks `q_nodes_7`, `q_nodes_8`)
const MAX_MOSFET_NODES: usize = 7;

/// The words of the MOSFET line `m` that can be its model name, in the order of
/// the line: the fourth node, the other nodes, and the word that the parser
/// takes as the model name. The parser takes the last word that is not a
/// number, so in `M1 d g s b nch pl pw` it takes `pw`, with `nch` and `pl` in
/// the place of nodes.
fn words<'m, 's>(m: &'m MOSFET<'s>) -> impl Iterator<Item = &'m &'s str> {
    m.nb.iter().chain(&m.extra_nodes).chain(once(&m.mname))
}

/// A MOSFET line as the selector reads it. The model name is one of its
/// [`words`], and the words after it are values. HSPICE reads
/// `M1 d g s b nch pl pw` so, with the parameters `pl` and `pw` as L and W
/// (deck `q_positional_names`).
#[derive(Clone, Copy)]
pub(super) struct MosLine<'m, 's> {
    pub(super) m: &'m MOSFET<'s>,
    /// the place of the model name in [`words`]
    model: usize,
}

impl<'m, 's> MosLine<'m, 's> {
    /// How HSPICE reads the line `m`, with `names_model` saying whether a word
    /// names a model on the instance path. The model name is the first word after
    /// the fourth node that names a model, else the fourth word if it names one,
    /// else the last word (so the error names it). The rest of the line after it
    /// holds values: HSPICE reads `M1 d g 0 0 a b w=1u` with `b` as L, and
    /// `M1 d g 0 a b w=1u` with `a` as a node (decks `q_two_model_words*`).
    pub(super) fn read(m: &'m MOSFET<'s>, mut names_model: impl FnMut(&str) -> bool) -> Self {
        let fourth = usize::from(m.nb.is_some());
        let model = words(m)
            .skip(fourth)
            .position(|word| names_model(word))
            .map(|k| fourth + k)
            .or_else(|| m.nb.is_some_and(&mut names_model).then_some(0))
            .unwrap_or(fourth + m.extra_nodes.len());
        Self { m, model }
    }

    pub(super) fn name(self) -> &'m str {
        words(self.m).nth(self.model).expect("a word of the line")
    }

    /// The number of words before the model name
    fn nodes(self) -> usize {
        3 + self.model
    }

    /// The number of words after the model name, before the parameters
    fn words_after(self) -> usize {
        usize::from(self.m.nb.is_some()) + self.m.extra_nodes.len() - self.model
    }

    /// The error of a line that HSPICE stops at: too many nodes, or a fifth word
    /// that starts with a digit before the model name
    pub(super) fn check(self) -> Result<(), SelectError> {
        if self.nodes() > MAX_MOSFET_NODES {
            return Err(SelectError::TooManyNodes {
                name: self.name().to_owned(),
                nodes: self.nodes(),
            });
        }
        if self.nodes() > 4 && self.m.extra_nodes[0].starts_with(|c: char| c.is_ascii_digit()) {
            return Err(SelectError::DigitFifthWord {
                name: self.name().to_owned(),
                word: self.m.extra_nodes[0].to_string(),
            });
        }
        Ok(())
    }

    /// The value at the place `position` after the model name. A bare `OFF`
    /// takes a place and gives no value.
    fn value(self, position: usize) -> Option<Value<'s>> {
        let after = self.words_after();
        if position < after {
            words(self.m)
                .nth(self.model + 1 + position)
                .map(|w| match plain_word(w) {
                    Some(number) => Value::Num(number),
                    None => Value::Expr(*w),
                })
        } else {
            self.m
                .positional
                .get(position - after)
                .map(|(_, v)| v.clone())
        }
        .filter(|v| !is_off(v))
    }

    /// The values after the model name
    pub(super) fn values(self) -> impl Iterator<Item = Value<'s>> {
        (0..self.words_after() + self.m.positional.len()).filter_map(move |p| self.value(p))
    }

    /// The value of the parameter `key`, which the place `position` can also give.
    /// HSPICE assigns the plain numbers first and then the expressions, each in the
    /// order of the line, and the last one stays. `1u 2u w=5u` has W=5u, and
    /// `1u k w=5u` has W=k (decks `kx_*`, `ky_*`, `ma_*`, `mb_*`, `mc_*`).
    fn param(self, key: &str, position: Option<usize>) -> Option<Cow<'m, Value<'s>>> {
        let m = self.m;
        let keys_before = position.map_or(0, |p| {
            let places = m
                .positional
                .iter()
                .take(p.saturating_sub(self.words_after()));
            let keys = places.filter(|(_, v)| is_key_place(v)).count();
            keys.min(m.params.len())
        });
        let (before, after) = m.params.split_at(keys_before);
        let named = |kvs: &'m [KeyValue<'s>]| {
            let kvs = kvs.iter().filter(|kv| kv.k.eq_ignore_ascii_case(key));
            kvs.map(|kv| Cow::Borrowed(&kv.v))
        };
        let placed = position.and_then(|p| self.value(p)).map(Cow::Owned);
        let (mut number, mut expression) = (None, None);
        for v in named(before).chain(placed).chain(named(after)) {
            if matches!(*v, Value::Num(_)) {
                number = Some(v);
            } else {
                expression = Some(v);
            }
        }
        expression.or(number)
    }
}

/// The size of the MOSFET `line`, evaluated in `scope`
pub(super) fn size(
    line: MosLine<'_, '_>,
    scope: &Scope<'_>,
    opts: &Options,
) -> Result<Size, SelectError> {
    let value = |key: &str| {
        let position = POSITIONAL.iter().position(|k| *k == key);
        let position = position.map(|p| if opts.wl { 1 - p } else { p });
        match line.param(key, position) {
            Some(v) => scope.eval(&v).map(Some).map_err(|error| SelectError::Eval {
                what: key.to_ascii_uppercase(),
                error,
            }),
            None => Ok(None),
        }
    };
    let size = Size {
        l: value("l")?.unwrap_or(opts.defl) * opts.scale,
        w: value("w")?.unwrap_or(opts.defw) * opts.scale,
        nf: value("nf")?.unwrap_or(1.0),
        wnflag: value("wnflag")?.map(|flag| flag != 0.0),
        nfin: value("nfin")?.unwrap_or(1.0),
        wsheet: value("wsheet")?.unwrap_or(0.0) * opts.scale,
    };
    let stop = |BadSize { what, value }| Err(SelectError::BadSize { what, value });
    if let Some(bad) = size.bad() {
        return stop(bad);
    }
    match value("m")?.and_then(bad_multiplier) {
        Some(bad) => stop(bad),
        None => Ok(size),
    }
}
