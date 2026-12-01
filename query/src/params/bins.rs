//! The rules of a MOSFET bin, as the model selector of `netlist-db`
//! applies them: they are its own, `netlist_db::models::bin_rules`. This
//! module adds what only the answers of this tool need: the ranges that a
//! bin compared, as [`BinRange`]s, and the bin-name test against a base
//! name. They depend on no resolver: `super::cards` evaluates the values
//! they compare.

use crate::api::BinRange;
use netlist_db::models::bin_rules::bin_base;
pub(super) use netlist_db::models::bin_rules::{
    Across, BadSize, Limits, Size, bad_multiplier, is_limit,
};

/// The ranges of `limits`, with the sizes of `size` that they compare
/// (the width as the bins compare it, `per_finger` being `.option
/// wnflag`), for an answer that says why the bin holds `size`.
pub(super) fn ranges(limits: &Limits, size: &Size, per_finger: bool) -> Vec<BinRange> {
    let range = |name: &str, value: f64, (min, max): (f64, f64)| BinRange {
        name: name.to_owned(),
        value,
        min,
        max,
    };
    let mut out = vec![range("l", size.l, (limits.lmin, limits.lmax))];
    if let Some(r) = limits.width {
        out.push(range("w", size.bin_width(per_finger), r));
    }
    if let Some(r) = limits.fins {
        out.push(range("nfin", size.nfin, r));
    }
    if let Some(r) = limits.sheet {
        out.push(range("wsheet", size.wsheet, r));
    }
    out
}

/// `card` is the name of a bin of `base` (any letter case): `base.suffix`,
/// with a suffix and no other `.` (`a.b.1` is a bin of nothing; see
/// `bin_rules::bin_base`).
pub(super) fn bin_of(card: &str, base: &str) -> bool {
    bin_base(card).is_some_and(|b| b.eq_ignore_ascii_case(base))
}
