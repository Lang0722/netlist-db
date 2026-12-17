//! The values of a deck: what a parameter or an element evaluates to at a
//! place of the text. The values are those of `netlist-query`, which
//! follows HSPICE (`.option parhier`, the values that `X` lines pass, the
//! `.lib` sections that the deck loads); the engine gives the scopes to
//! ask it about (`netlist_query::language::scopes`): the top level, the
//! instances of the subckt that holds the place, or that subckt as the top
//! cell when nothing instantiates it.
use crate::deck::{Deck, Place};
use netlist_query::{ElementParams, Netlist, Resolved, language};
use serde_json::Value;
use std::path::{Path, PathBuf};

/// One evaluation of a deck: the document that is its top file, and the
/// subckt that is taken as its top cell (`None`: the deck as written),
/// rooted over the parse of the deck.
#[derive(Debug, Clone, PartialEq, Eq, Hash)]
pub struct EvalKey {
    pub root: PathBuf,
    pub top_cell: Option<String>,
}

impl EvalKey {
    /// The evaluation of the deck `root` as written
    pub fn of_deck(root: &Path) -> EvalKey {
        EvalKey {
            root: root.to_path_buf(),
            top_cell: None,
        }
    }
}

/// An evaluation as its holder has it
pub enum Evaluated<'a> {
    Ready(&'a Netlist),
    /// The deck could not be evaluated: why
    Failed(&'a str),
    /// It is not computed yet
    Pending,
}

/// The evaluations that are computed, by key
pub trait Evaluations {
    fn evaluated(&self, key: &EvalKey) -> Evaluated<'_>;
    /// Whether an answer waits for evaluations that are not computed
    fn waits(&self) -> bool;
}

/// How the scopes of a place were found
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum How {
    /// The place is at the top level of the deck.
    TopLevel,
    /// The place is in a subckt: its first instances, and whether the
    /// deck has more of them.
    Instances { more: bool },
    /// The place is in the subckt `subckt`, which no deck instantiates: it
    /// is taken as the top cell, with its defaults.
    AsTopCell { subckt: String },
}

/// The scopes of a place: the instance paths to evaluate in (`""` is the
/// top level), in the evaluation `net` of the deck `root`.
pub struct Scoped<'a> {
    pub net: &'a Netlist,
    pub root: &'a Path,
    pub how: How,
    pub paths: Vec<String>,
}

/// Why a place has no scopes
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Blocked {
    /// This evaluation is needed, and is not computed yet.
    Wait(EvalKey),
    /// The deck could not be evaluated: why.
    Failed(String),
    /// The place is in a subckt that no deck instantiates, and the caller
    /// did not ask for it as the top cell.
    NoInstance,
}

/// The scopes of a place. `candidates` are the decks that hold its
/// document, each with the place in it: the decks that read the document
/// from another one first (they have what the document does not define),
/// then the deck of the document itself. The first deck that instantiates
/// the subckt of the place gives its instances; when none does and
/// `as_top_cell` is set, the last deck is evaluated with that subckt as
/// its top cell.
pub fn scope_at<'a>(
    candidates: &[(&'a Deck, Place)],
    evaluations: &'a dyn Evaluations,
    as_top_cell: bool,
) -> Result<Scoped<'a>, Blocked> {
    let ready = |key: EvalKey| match evaluations.evaluated(&key) {
        Evaluated::Ready(net) => Ok(net),
        Evaluated::Failed(why) => Err(Blocked::Failed(why.to_owned())),
        Evaluated::Pending => Err(Blocked::Wait(key)),
    };
    let mut unused = None;
    let mut failed = None;
    for (deck, place) in candidates {
        let net = match ready(EvalKey::of_deck(&deck.root)) {
            Ok(net) => net,
            Err(Blocked::Failed(why)) => {
                failed = Some(why);
                continue;
            }
            Err(blocked) => return Err(blocked),
        };
        let scopes = language::scopes(&deck.language_place(*place), evaluations.waits());
        if scopes.get("waits").is_some() {
            return Err(Blocked::Wait(EvalKey::of_deck(&deck.root)));
        }
        if scopes["level"].is_null() {
            continue;
        }
        let paths: Vec<String> = scopes["paths"]
            .as_array()
            .map(|paths| paths.iter().filter_map(Value::as_str).map(str::to_owned))
            .into_iter()
            .flatten()
            .collect();
        let how = match scopes["how"].as_str() {
            Some("top") => How::TopLevel,
            Some("instances") => How::Instances {
                more: scopes["more"] == true,
            },
            _ => {
                let subckt = scopes["subckt"].as_str().unwrap_or_default().to_owned();
                unused = Some((*deck, subckt));
                continue;
            }
        };
        return Ok(Scoped {
            net,
            root: &deck.root,
            how,
            paths,
        });
    }
    match unused {
        Some(_) if !as_top_cell => Err(Blocked::NoInstance),
        Some((deck, subckt)) => {
            let net = ready(EvalKey {
                root: deck.root.clone(),
                top_cell: Some(subckt.clone()),
            })?;
            Ok(Scoped {
                net,
                root: &deck.root,
                how: How::AsTopCell { subckt },
                paths: vec![String::new()],
            })
        }
        None => Err(Blocked::Failed(failed.unwrap_or_else(|| {
            "the place is in no level of the deck".to_owned()
        }))),
    }
}

/// A value in one scope: the instance path, and the answer or why there
/// is none.
pub struct PathValue<T> {
    pub path: String,
    pub result: Result<T, String>,
}

/// The value of the parameter `name` in each scope of `scoped`
pub fn param_values(scoped: &Scoped, name: &str) -> Vec<PathValue<Resolved>> {
    scoped
        .paths
        .iter()
        .map(|path| PathValue {
            path: path.clone(),
            result: scoped
                .net
                .resolve_param(path, name)
                .map_err(|e| e.to_string()),
        })
        .collect()
}

/// The path of the element `element` of the instance `path`
pub fn element_path(path: &str, element: &str) -> String {
    let element = element.to_lowercase();
    if path.is_empty() {
        element
    } else {
        format!("{path}.{element}")
    }
}

/// The multipliers of the `X` lines of an instance path: their product,
/// and each one as written (`x5 m=2`).
#[derive(Debug, Clone, PartialEq)]
pub struct Multiplier {
    pub product: f64,
    pub from: Vec<String>,
}

/// The `m` of the `X` lines of the instance path `path` of `net`, when
/// their product is not 1: HSPICE uses that many of each element of the
/// instance in parallel, and the values of `netlist-query` are those of
/// one, as written.
pub fn path_multiplier(net: &Netlist, path: &str) -> Option<Multiplier> {
    let mut multiplier = Multiplier {
        product: 1.0,
        from: Vec::new(),
    };
    let mut end = 0;
    while end < path.len() {
        end = path[end + 1..]
            .find('.')
            .map_or(path.len(), |dot| end + 1 + dot);
        let instance = &path[..end];
        let m = net.resolve_element(instance).ok().and_then(|line| {
            let m = line
                .params
                .iter()
                .find(|p| p.name.eq_ignore_ascii_case("m"))?;
            m.value
        });
        if let Some(m) = m {
            multiplier.product *= m;
            multiplier
                .from
                .push(format!("{instance} m={}", engineering(m)));
        }
    }
    (multiplier.product != 1.0).then_some(multiplier)
}

/// The parameters of an element in one scope: the instance path, the
/// answer or why there is none, and the multiplier of the path.
pub struct ElementValue {
    pub path: String,
    pub result: Result<ElementParams, String>,
    pub multiplier: Option<Multiplier>,
}

/// The parameters of the element `element` in each scope of `scoped`
pub fn element_values(scoped: &Scoped, element: &str) -> Vec<ElementValue> {
    scoped
        .paths
        .iter()
        .map(|path| ElementValue {
            path: path.clone(),
            result: scoped
                .net
                .resolve_element(&element_path(path, element))
                .map_err(|e| e.to_string()),
            multiplier: path_multiplier(scoped.net, path),
        })
        .collect()
}

/// `value` as a netlist writes it: with a scale letter (`2u`, `1.5meg`),
/// at most six digits; a value outside the scale letters in exponent
/// form.
pub fn engineering(value: f64) -> String {
    const SCALES: [(f64, &str); 11] = [
        (1e12, "t"),
        (1e9, "g"),
        (1e6, "meg"),
        (1e3, "k"),
        (1.0, ""),
        (1e-3, "m"),
        (1e-6, "u"),
        (1e-9, "n"),
        (1e-12, "p"),
        (1e-15, "f"),
        (1e-18, "a"),
    ];
    let size = value.abs();
    if value == 0.0 || !value.is_finite() {
        return format!("{value}");
    }
    let Some((scale, letter)) = SCALES
        .iter()
        .find(|(scale, _)| size >= *scale * 0.999_999_5)
    else {
        return format!("{value:e}");
    };
    let mantissa = value / scale;
    if mantissa.abs() >= 1000.0 {
        return format!("{value:e}");
    }
    // six digits in all
    let whole = mantissa.abs().log10().floor().max(0.0) as usize + 1;
    let text = format!("{mantissa:.*}", 6_usize.saturating_sub(whole));
    let text = if text.contains('.') {
        text.trim_end_matches('0').trim_end_matches('.')
    } else {
        &text
    };
    format!("{text}{letter}")
}

/// `value` for a reader: as a netlist writes it, and, when that is not the
/// plain number, the number too (`2u (2e-6)`).
pub fn shown(value: f64) -> String {
    let short = engineering(value);
    let size = value.abs();
    let plain = if size != 0.0 && !(1e-3..1e6).contains(&size) {
        format!("{value:e}")
    } else {
        format!("{value}")
    };
    if short == plain {
        short
    } else {
        format!("{short} ({plain})")
    }
}

#[cfg(test)]
mod tests {
    use super::{engineering, shown};

    #[test]
    fn a_value_is_written_with_its_scale_letter() {
        let cases = [
            (2e-6, "2u"),
            (0.9, "900m"),
            (900.0, "900"),
            (1800.0, "1.8k"),
            (1_234_567.0, "1.23457meg"),
            (-4.7e-12, "-4.7p"),
            (1e-6, "1u"),
            (0.1 + 0.2, "300m"),
            (999.9999999, "1k"),
            (0.0, "0"),
            (1e-21, "1e-21"),
            (5e15, "5e15"),
        ];
        for (value, text) in cases {
            assert_eq!(engineering(value), text, "{value}");
        }
        assert_eq!(shown(2e-6), "2u (2e-6)");
        assert_eq!(shown(900.0), "900");
        assert_eq!(shown(0.9), "900m (0.9)");
        assert_eq!(shown(1800.0), "1.8k (1800)");
    }
}
