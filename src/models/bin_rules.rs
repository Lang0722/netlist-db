//! The rules of a bin on numbers alone: which limits a bin sets, whether its
//! ranges hold the size of a MOSFET, and which sizes HSPICE stops at. Nothing
//! here reads a netlist or evaluates an expression.

/// How far below a limit (relative) a value counts as on it
const EDGE_TOLERANCE: f64 = 2e-15;

/// `min <= x < max`, a value just below a limit counting as on it
fn within(x: f64, min: f64, max: f64) -> bool {
    let tol = |v: f64| v.abs() * EDGE_TOLERANCE;
    x >= min - tol(min) && x < max - tol(max)
}

/// What a bin limits, besides the length
#[derive(Debug, Clone, Copy)]
pub(super) struct Across {
    /// the width: `wmin`, `wmax`
    pub(super) width: bool,
    /// the fin count, at level 72: `nfinmin`, `nfinmax`
    pub(super) fins: bool,
    /// the sheet width, at level 72: `wsheetmin`, `wsheetmax`
    pub(super) sheet: bool,
}

impl Across {
    /// What a bin that sets the limits `sets` (a lowercase key) limits, or `None`
    /// if it does not set the limits of its level. A FinFET bin (`finfet`: level
    /// 72) reads no `wmin` and `wmax` (decks `k_lw`, `h_six_w_out`).
    pub(super) fn of(sets: impl Fn(&str) -> bool, finfet: bool) -> Option<Self> {
        if !sets("lmin") || !sets("lmax") {
            return None;
        }
        let across = Self {
            width: !finfet && sets("wmin") && sets("wmax"),
            fins: finfet && sets("nfinmin") && sets("nfinmax"),
            sheet: finfet && sets("wsheetmin") && sets("wsheetmax"),
        };
        (across.width || across.fins || across.sheet).then_some(across)
    }
}

/// The ranges of a bin
#[derive(Debug, Clone, Copy)]
pub(super) struct Limits {
    pub(super) lmin: f64,
    pub(super) lmax: f64,
    pub(super) width: Option<(f64, f64)>,
    pub(super) fins: Option<(f64, f64)>,
    pub(super) sheet: Option<(f64, f64)>,
}

impl Limits {
    /// Whether these ranges hold a transistor of size `size`. All the ranges of a
    /// bin count, and the fin count and the sheet width must be above 0 (decks
    /// `hb_*`). The width is per finger when the instance's `WNFLAG` says so,
    /// else when `per_finger` (`.option wnflag`) does.
    pub(super) fn hold(&self, size: &Size, per_finger: bool) -> bool {
        let inside = |range: (f64, f64), x: f64| within(x, range.0, range.1);
        let per_finger = size.wnflag.unwrap_or(per_finger);
        let w = if per_finger && size.nf > 0.0 {
            size.w / size.nf
        } else {
            size.w
        };
        within(size.l, self.lmin, self.lmax)
            && self.width.is_none_or(|range| inside(range, w))
            && self
                .fins
                .is_none_or(|range| size.nfin > 0.0 && inside(range, size.nfin))
            && self
                .sheet
                .is_none_or(|range| size.wsheet > 0.0 && inside(range, size.wsheet))
    }
}

/// The size of a MOSFET, as its bin is chosen
#[derive(Debug, Clone, Copy)]
pub(super) struct Size {
    /// L and W, times `.option scale`
    pub(super) l: f64,
    pub(super) w: f64,
    pub(super) nf: f64,
    /// `WNFLAG` on the instance line, if given
    pub(super) wnflag: Option<bool>,
    /// the fin count, for a bin of level 72 (1 if not given)
    pub(super) nfin: f64,
    /// the sheet width, for a bin of level 72 (if not given, no bin holds it:
    /// deck `w_sheet_w`)
    pub(super) wsheet: f64,
}

/// A size that HSPICE stops at: which one (`L`, `W`, `NF`, `M`) and its value
#[derive(Debug, Clone, Copy)]
pub(super) struct BadSize {
    pub(super) what: &'static str,
    pub(super) value: f64,
}

impl Size {
    /// The first size that HSPICE stops at, of L (not positive), W and NF
    /// (negative) (decks `m_l_neg`, `m_l_zero`, `m_w_neg`, `m_nf_neg`)
    pub(super) fn bad(&self) -> Option<BadSize> {
        let bad = |what, value| Some(BadSize { what, value });
        if self.l <= 0.0 {
            bad("L", self.l)
        } else if self.w < 0.0 {
            bad("W", self.w)
        } else if self.nf < 0.0 {
            bad("NF", self.nf)
        } else {
            None
        }
    }
}

/// The multiplier `m` of a MOSFET line if HSPICE stops at it: not positive
/// (deck `m_m_zero`)
pub(super) fn bad_multiplier(m: f64) -> Option<BadSize> {
    (m <= 0.0).then_some(BadSize {
        what: "M",
        value: m,
    })
}
