//! How the answers write numbers, texts and places, and the cap on the
//! caveats of one answer.

use crate::{
    Netlist,
    api::DEFAULT_LIMIT,
    model::{LocIdx, ParamDef},
};
use std::borrow::Cow;

/// The longest expression text quoted in a reason, in characters.
const QUOTE_MAX: usize = 120;

/// The most caveats of one answer (of one `Resolved`, and of the whole
/// `ElementParams`); a last caveat counts the others.
const MAX_CAVEATS: usize = DEFAULT_LIMIT;

/// Keeps the first `MAX_CAVEATS - 1` caveats of `c` and a count of the
/// others, when `c` has more than [`MAX_CAVEATS`].
pub(super) fn cap_caveats(c: &mut Vec<String>) {
    if c.len() > MAX_CAVEATS {
        let more = c.len() - (MAX_CAVEATS - 1);
        c.truncate(MAX_CAVEATS - 1);
        c.push(format!(
            "{more} more caveats are not listed (an answer lists at most {MAX_CAVEATS})"
        ));
    }
}

/// The text of `p` for answers.
pub(crate) fn param_text(net: &Netlist, p: &ParamDef) -> String {
    net.param_text(p)
        .map(Cow::into_owned)
        .or_else(|| p.num.map(|n| n.to_string()))
        .unwrap_or_default()
}

/// The place `loc` as `file:line`.
pub(crate) fn loc_str(net: &Netlist, loc: LocIdx) -> String {
    let l = net.loc(loc);
    format!("{}:{}", l.file, l.line)
}

/// `msg` with each word that is a number of more than 12 characters
/// written as [`fmt_num`] does (`1000…0` with 309 digits gives `1e308`).
pub(super) fn short_numbers(msg: &str) -> String {
    msg.split(' ')
        .map(|w| match w.parse::<f64>() {
            Ok(x) if w.len() > 12 => Cow::Owned(fmt_num(x)),
            _ => Cow::Borrowed(w),
        })
        .collect::<Vec<_>>()
        .join(" ")
}

/// `text` for a reason: at most [`QUOTE_MAX`] characters, then `…`.
pub(super) fn quote(text: &str) -> Cow<'_, str> {
    match text.char_indices().nth(QUOTE_MAX) {
        Some((at, _)) => Cow::Owned(format!("{}…", &text[..at])),
        None => Cow::Borrowed(text),
    }
}

/// A number for a caveat: 7 significant digits at most, in plain form from
/// 0.001 to below 1e7 (`2`, `1500`, `0.0015`), else with an exponent
/// (`1.4e-12`, `1e-6`).
pub(super) fn fmt_num(x: f64) -> String {
    let trim = |s: &str| -> String {
        if s.contains('.') {
            s.trim_end_matches('0').trim_end_matches('.').to_owned()
        } else {
            s.to_owned()
        }
    };
    if x == 0.0 {
        return "0".to_owned();
    }
    if !x.is_finite() {
        return x.to_string();
    }
    let s = format!("{x:.6e}");
    let Some((m, e)) = s.split_once('e') else {
        return s;
    };
    match e.parse::<i32>() {
        // 7 significant digits: 6 - e after the point
        Ok(e) if (-3..=6).contains(&e) => {
            let rounded: f64 = s.parse().unwrap_or(x);
            trim(&format!("{rounded:.*}", (6 - e) as usize))
        }
        _ => format!("{}e{e}", trim(m)),
    }
}
