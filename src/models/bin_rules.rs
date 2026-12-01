//! The rules of a bin on numbers alone: which names are bins, which limits a
//! bin sets, whether its ranges hold the size of a MOSFET, and which sizes
//! HSPICE stops at. Nothing here reads a netlist or evaluates an expression.
//!
//! The model selector of this crate and the query tool of `netlist-query`
//! (`resolve_model`) both choose bins with these rules; each reads the
//! values from its own model of the deck and words its own errors.

/// The parameters of a bin that its ranges are made of
pub const LIMITS: [&str; 8] = [
    "lmin",
    "lmax",
    "wmin",
    "wmax",
    "nfinmin",
    "nfinmax",
    "wsheetmin",
    "wsheetmax",
];

/// Whether `key` (any letter case) is one of the [`LIMITS`] of a bin
#[inline]
pub fn is_limit(key: &str) -> bool {
    LIMITS.iter().any(|k| key.eq_ignore_ascii_case(k))
}

/// The base name of a bin: `nch` for the model name `nch.1`, `None` for a
/// name that is not a bin. A bin has a base and a suffix, and no other `.`
/// (`a.b.1` is a bin of nothing).
#[inline]
pub fn bin_base(name: &str) -> Option<&str> {
    let (base, suffix) = name.split_once('.')?;
    (!base.is_empty() && !suffix.is_empty() && !suffix.contains('.')).then_some(base)
}

/// How far below a limit (relative) a value counts as on it: 1e-15 below
/// does, 3e-15 below does not
const EDGE_TOLERANCE: f64 = 2e-15;

/// `min <= x < max`, a value just below a limit counting as on it
#[inline]
pub fn within(x: f64, min: f64, max: f64) -> bool {
    let tol = |v: f64| v.abs() * EDGE_TOLERANCE;
    x >= min - tol(min) && x < max - tol(max)
}

/// What a bin limits, besides the length
#[derive(Debug, Clone, Copy)]
pub struct Across {
    /// the width: `wmin`, `wmax`
    pub width: bool,
    /// the fin count, at level 72: `nfinmin`, `nfinmax`
    pub fins: bool,
    /// the sheet width, at level 72: `wsheetmin`, `wsheetmax`
    pub sheet: bool,
}

impl Across {
    /// What a bin that sets the limits `sets` (a lowercase key) limits, or `None`
    /// if it does not set the limits of its level. A FinFET bin (`finfet`: level
    /// 72) reads no `wmin` and `wmax` (decks `k_lw`, `h_six_w_out`).
    pub fn of(sets: impl Fn(&str) -> bool, finfet: bool) -> Option<Self> {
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
pub struct Limits {
    pub lmin: f64,
    pub lmax: f64,
    pub width: Option<(f64, f64)>,
    pub fins: Option<(f64, f64)>,
    pub sheet: Option<(f64, f64)>,
}

impl Limits {
    /// Whether these ranges hold a transistor of size `size`. All the ranges of a
    /// bin count: the width as [`Size::bin_width`] gives it, and the fin count
    /// and the sheet width must be above 0 (decks `hb_*`). `per_finger` is
    /// `.option wnflag`.
    #[inline]
    pub fn hold(&self, size: &Size, per_finger: bool) -> bool {
        let inside = |range: (f64, f64), x: f64| within(x, range.0, range.1);
        let w = size.bin_width(per_finger);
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
pub struct Size {
    /// L and W, times `.option scale`
    pub l: f64,
    pub w: f64,
    pub nf: f64,
    /// `WNFLAG` on the instance line, if given
    pub wnflag: Option<bool>,
    /// the fin count, for a bin of level 72 (1 if not given)
    pub nfin: f64,
    /// the sheet width, for a bin of level 72 (if not given, 0: no bin holds
    /// it, deck `w_sheet_w`)
    pub wsheet: f64,
}

/// A size that HSPICE stops at: which one (`L`, `W`, `NF`, `M`) and its value
#[derive(Debug, Clone, Copy)]
pub struct BadSize {
    pub what: &'static str,
    pub value: f64,
}

impl Size {
    /// Whether the bins compare the width per finger: the instance's `WNFLAG`
    /// says so, else `per_finger` (`.option wnflag`) does
    #[inline]
    pub fn per_finger(&self, per_finger: bool) -> bool {
        self.wnflag.unwrap_or(per_finger)
    }

    /// The width that the bins compare: W/NF when [`Size::per_finger`] (and NF
    /// is above 0), else W
    #[inline]
    pub fn bin_width(&self, per_finger: bool) -> f64 {
        if self.per_finger(per_finger) && self.nf > 0.0 {
            self.w / self.nf
        } else {
            self.w
        }
    }

    /// The first size that HSPICE stops at, of L (not positive), W and NF
    /// (negative) (decks `m_l_neg`, `m_l_zero`, `m_w_neg`, `m_nf_neg`)
    pub fn bad(&self) -> Option<BadSize> {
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
pub fn bad_multiplier(m: f64) -> Option<BadSize> {
    (m <= 0.0).then_some(BadSize {
        what: "M",
        value: m,
    })
}
