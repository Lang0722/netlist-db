//! The rules of a MOSFET bin, as the model selector of `netlist-db`
//! applies them (`src/models/bins.rs`, which these copy): the limits of a
//! bin, the edge tolerance, what a bin limits besides the length, whether
//! its ranges hold a size, and the bin-name rule. They depend on no
//! resolver: `super::cards` evaluates the values they compare.

use crate::{api::BinRange, model::BinOptions};

/// The keys of the limits of a bin (`src/models/bins.rs`, `LIMITS`).
const LIMITS: [&str; 8] = [
    "lmin",
    "lmax",
    "wmin",
    "wmax",
    "nfinmin",
    "nfinmax",
    "wsheetmin",
    "wsheetmax",
];

/// `key` (any letter case) is a limit of a bin.
pub(super) fn is_limit(key: &str) -> bool {
    LIMITS.iter().any(|l| l.eq_ignore_ascii_case(key))
}

/// How far below a limit (relative) a value counts as on it
/// (`src/models/bins.rs`: 1e-15 below does, 3e-15 below does not).
const EDGE_TOLERANCE: f64 = 2e-15;

/// `min <= x < max`, a value just below a limit counting as on it.
fn within(x: f64, (min, max): (f64, f64)) -> bool {
    let tol = |v: f64| v.abs() * EDGE_TOLERANCE;
    x >= min - tol(min) && x < max - tol(max)
}

/// The size of a MOSFET, as its bin is chosen (`src/models/bins.rs`,
/// `Size`).
#[derive(Debug, Clone, Copy)]
pub(super) struct Size {
    /// L and W, times `.option scale`.
    pub(super) l: f64,
    pub(super) w: f64,
    pub(super) nf: f64,
    /// `WNFLAG` on the line, if given.
    pub(super) wnflag: Option<bool>,
    /// The fin count, for a bin of level 72 (1 if not given).
    pub(super) nfin: f64,
    /// The sheet width, for a bin of level 72 (0 if not given: then no bin
    /// with sheet limits holds it, deck `w_sheet_w`).
    pub(super) wsheet: f64,
}

/// What a bin limits besides the length (`src/models/bins.rs`, `Across`).
#[derive(Debug, Clone, Copy)]
pub(super) struct Across {
    /// `wmin`, `wmax`.
    pub(super) width: bool,
    /// `nfinmin`, `nfinmax` (level 72).
    pub(super) fins: bool,
    /// `wsheetmin`, `wsheetmax` (level 72).
    pub(super) sheet: bool,
}

/// The ranges of a bin, after `.option scalm` (not the fin counts).
#[derive(Debug, Clone, Copy)]
pub(super) struct Limits {
    pub(super) l: (f64, f64),
    pub(super) width: Option<(f64, f64)>,
    pub(super) fins: Option<(f64, f64)>,
    pub(super) sheet: Option<(f64, f64)>,
}

impl Limits {
    /// The ranges, with the sizes that they compare, when all of them hold
    /// `size`; `None` when one does not. The width is W/NF unless `WNFLAG=0`
    /// (on the line, else `.option wnflag`), and the fin count and the sheet
    /// width must be above 0 (decks `hb_*`).
    pub(super) fn hold(&self, size: &Size, opts: &BinOptions) -> Option<Vec<BinRange>> {
        let per_finger = size.wnflag.unwrap_or(opts.wnflag);
        let w = if per_finger && size.nf > 0.0 {
            size.w / size.nf
        } else {
            size.w
        };
        let range = |name: &str, value: f64, (min, max): (f64, f64)| BinRange {
            name: name.to_owned(),
            value,
            min,
            max,
        };
        if !within(size.l, self.l) {
            return None;
        }
        let mut out = vec![range("l", size.l, self.l)];
        if let Some(r) = self.width {
            if !within(w, r) {
                return None;
            }
            out.push(range("w", w, r));
        }
        if let Some(r) = self.fins {
            if !(size.nfin > 0.0 && within(size.nfin, r)) {
                return None;
            }
            out.push(range("nfin", size.nfin, r));
        }
        if let Some(r) = self.sheet {
            if !(size.wsheet > 0.0 && within(size.wsheet, r)) {
                return None;
            }
            out.push(range("wsheet", size.wsheet, r));
        }
        Some(out)
    }
}

/// `card` is the name of a bin of `base`: `base.suffix`, with a suffix and
/// no other `.` (`a.b.1` is a bin of nothing; `src/models.rs`,
/// `ModelIndex::new`).
pub(super) fn bin_of(card: &str, base: &str) -> bool {
    card.split_once('.').is_some_and(|(b, suffix)| {
        !b.is_empty() && !suffix.is_empty() && !suffix.contains('.') && b.eq_ignore_ascii_case(base)
    })
}
