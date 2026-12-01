//! Which `.model` card an element uses on its instance path: for an R,
//! C, L, diode or BJT line the nearest card of its model name
//! ([`Netlist::choose_card`]); for a MOSFET the nearest NMOS or PMOS card
//! of the name, else the first bin whose ranges hold its size
//! ([`Netlist::choose_bin`]), as the model selector of `netlist-db`
//! chooses it (`src/models/select.rs`, `Selector::choose`).

use crate::{
    Netlist,
    api::{BinChoice, BinRange},
    intern::Sym,
    model::{CardParam, Def, DefId, ElemIdx, ElemKind, ModelDef, ParamDef},
    params::{
        bins::{Across, BadSize, Limits, Size, bad_multiplier, bin_of, is_limit, ranges},
        fmt::fmt_num,
        reasons::OUT_OF_RANGE,
        resolver::{Resolver, Statistical},
        scope::Text,
    },
};

/// The reason of a bin without its limits (`SelectError::MissingLimits`).
fn missing_limits(card: &str) -> String {
    format!(
        "model `{card}` has a `.` in its name: it must set LMIN, LMAX, WMIN and WMAX (at level 72: LMIN, LMAX, and NFINMIN and NFINMAX, or WSHEETMIN and WSHEETMAX), and HSPICE stops at a bin without them"
    )
}

/// What [`Netlist::choose_bin`] and [`Netlist::choose_card`] found.
pub(super) struct Choice<'n> {
    /// The level of the path whose definition holds the card, and the
    /// card; or why there is none.
    pub(super) card: Result<(usize, &'n ModelDef), String>,
    /// For a MOSFET: its size and its bin.
    pub(super) selection: Option<BinChoice>,
    /// The caveats on the choice.
    pub(super) caveats: Vec<String>,
}

/// L, W and NF of a MOSFET, as far as they were computed (a value that
/// cannot be computed stops the others).
#[derive(Debug, Default)]
struct SizeSeen {
    l: Option<f64>,
    w: Option<f64>,
    nf: Option<f64>,
}

/// The card that [`Netlist::find_bin`] found.
struct CardFound<'n> {
    /// The level of the path whose definition holds the card.
    j: usize,
    md: &'n ModelDef,
    by: By,
    /// The bins of the model name before it, in the order looked at.
    passed: usize,
}

/// How a card was chosen.
enum By {
    /// The card of the model name.
    Exact,
    /// A bin whose ranges hold the MOSFET: the ranges.
    Bin(Vec<BinRange>),
}

/// Why no card was found, and the bins looked at before the search
/// stopped.
struct Stop {
    why: String,
    passed: usize,
}

impl Netlist {
    /// The card `model` of an element (not a MOSFET) of kind `kind` in
    /// `holder`, at level `k` of the path of `r`: the nearest level, from
    /// the element's own up, whose definition holds a first-run card of
    /// that name.
    pub(super) fn choose_card<'n>(
        &'n self,
        r: &Resolver<'n>,
        k: usize,
        holder: DefId,
        model: Sym,
        kind: ElemKind,
    ) -> Choice<'n> {
        let found = (0..=k).rev().find_map(|j| {
            let def = r.scope(j).def;
            self.defs[def.idx()]
                .models
                .iter()
                .find(|md| md.name == model && md.alter.is_none())
                .map(|md| (j, md))
        });
        let name = self.syms.name(model);
        let mut caveats = Vec::new();
        let card = match found {
            Some((j, md)) => {
                // the card that the definition of the line sees; for an R
                // line HSPICE takes the one on the instance path (card kit
                // deck `c_r_dynamic`)
                if kind != ElemKind::Resistor
                    && let Some(seen) = self.visible_model(holder, model)
                    && !std::ptr::eq(seen, md)
                {
                    caveats.push(format!(
                        "the card is looked up along the instance path, as HSPICE looks up the card of a MOSFET (deck `q_model_dynamic` of `scripts/hspice_kit`); for a {} this was not probed, and the card `{name}` that the definition of the line sees is the one at {}",
                        kind.name(),
                        self.loc_string(seen.loc)
                    ));
                }
                Ok((j, md))
            }
            None => Err(format!(
                "no `.model {name}` card is on the instance path of the element"
            )),
        };
        Choice {
            card,
            selection: None,
            caveats,
        }
    }

    /// The card of MOSFET `i` of `holder`, whose model name is `model`, at
    /// level `k` of the path of `r`, as the model selector chooses it
    /// (`src/models/select.rs`, `Selector::choose`): at each level of the path, from
    /// the MOSFET's own up, an NMOS or PMOS card of that name, else the
    /// first bin `model.N` (netlist order) whose ranges, evaluated at that
    /// level, hold the MOSFET. A bin of the name without its limits, or a
    /// range with no value, stops the search, as it stops HSPICE.
    pub(super) fn choose_bin<'n>(
        &'n self,
        r: &mut Resolver<'n>,
        k: usize,
        holder: DefId,
        i: ElemIdx,
        model: Sym,
    ) -> Choice<'n> {
        let mut seen = SizeSeen::default();
        let mut caveats = Vec::new();
        let found = self
            .mos_size(r, k, holder, i, &mut seen)
            .map_err(|why| Stop { why, passed: 0 })
            .and_then(|size| self.find_bin(r, k, model, &size, &mut caveats));
        let (card, by, ranges, bins_passed) = match found {
            Ok(f) => {
                let (by, ranges) = match f.by {
                    By::Exact => ("exact", Vec::new()),
                    By::Bin(ranges) => ("bin", ranges),
                };
                (Ok((f.j, f.md)), by, ranges, f.passed)
            }
            Err(stop) => (Err(stop.why), "", Vec::new(), stop.passed),
        };
        let selection = BinChoice {
            by: by.to_owned(),
            l: seen.l,
            w: seen.w,
            nf: seen.nf,
            ranges,
            bins_passed,
        };
        Choice {
            card,
            selection: Some(selection),
            caveats,
        }
    }

    /// The card of a MOSFET of size `size` whose model name is `model`, at
    /// level `k` of the path of `r` (see [`Netlist::choose_bin`]); the
    /// caveats of the known gap go to `caveats`.
    fn find_bin<'n>(
        &'n self,
        r: &mut Resolver<'n>,
        k: usize,
        model: Sym,
        size: &Size,
        caveats: &mut Vec<String>,
    ) -> Result<CardFound<'n>, Stop> {
        let opts = self.bin_opts;
        let name = self.syms.name(model);
        if name.contains('.') {
            return Err(Stop {
                why: format!(
                    "`{name}` has a `.`: a MOSFET line cannot name a bin, so HSPICE finds no model of that name (deck `q_bin_direct_in` of `scripts/hspice_kit`)"
                ),
                passed: 0,
            });
        }
        let is_mos = |md: &ModelDef| {
            let t = self.syms.name(md.kind);
            md.alter.is_none() && (t.eq_ignore_ascii_case("nmos") || t.eq_ignore_ascii_case("pmos"))
        };
        let mut seen = 0;
        for j in (0..=k).rev() {
            let def = r.scope(j).def;
            let d = &self.defs[def.idx()];
            // only an NMOS or PMOS card serves an M line, and a card of
            // another type hides nothing (decks `mt_*`, `mdl_diode_on_m`)
            if let Some(md) = d.models.iter().find(|md| is_mos(md) && md.name == model) {
                return Ok(CardFound {
                    j,
                    md,
                    by: By::Exact,
                    passed: seen,
                });
            }
            let bins: Vec<&ModelDef> = d
                .models
                .iter()
                .filter(|md| is_mos(md) && bin_of(self.syms.name(md.name), name))
                .collect();
            let acrosses: Vec<Option<Across>> = bins.iter().map(|md| self.across(d, md)).collect();
            if let Some(bad) = acrosses.iter().position(Option::is_none) {
                return Err(Stop {
                    why: missing_limits(self.syms.name(bins[bad].name)),
                    passed: seen,
                });
            }
            for (n, (&md, across)) in bins.iter().zip(acrosses).enumerate() {
                let across = across.expect("checked above");
                let limits = self.bin_limits(r, j, d, md, across).map_err(|why| Stop {
                    why,
                    passed: seen + n,
                })?;
                if limits.hold(size, opts.wnflag) {
                    caveats.extend(self.limits_below(r, j, k, d, &bins[..=n]));
                    return Ok(CardFound {
                        j,
                        md,
                        by: By::Bin(ranges(&limits, size, opts.wnflag)),
                        passed: seen + n,
                    });
                }
            }
            caveats.extend(self.limits_below(r, j, k, d, &bins));
            seen += bins.len();
        }
        Err(Stop {
            why: self.no_card(name, seen, size),
            passed: seen,
        })
    }

    /// Why no card of the model name `name` holds a MOSFET of size `size`,
    /// after `seen` bins.
    fn no_card(&self, name: &str, seen: usize, size: &Size) -> String {
        if seen == 0 {
            return format!(
                "no NMOS or PMOS card `{name}`, nor bins `{name}.N`, on the instance path of the MOSFET"
            );
        }
        let mut why = format!(
            "none of the {seen} bins `{name}.N` holds L={}, W={}",
            fmt_num(size.l),
            fmt_num(size.w)
        );
        if size.per_finger(self.bin_opts.wnflag) && size.nf > 0.0 && size.nf != 1.0 {
            why.push_str(&format!(
                " (the bins compare W/NF = {})",
                fmt_num(size.w / size.nf)
            ));
        }
        why
    }

    /// The size of MOSFET `i` of `holder`, evaluated at its level `k`, as
    /// the model selector reads it (`src/models/line.rs`, `size`): `L` and
    /// `W` (else `.option defl`, `defw`) times `.option scale`, `NF`,
    /// `WNFLAG`, `NFIN`, `WSHEET`; `seen` gets L, W and NF as they are
    /// computed. A value that
    /// cannot be computed, and a size at which HSPICE stops (L <= 0, W < 0,
    /// NF < 0, M <= 0: decks `m_l_neg`, `m_l_zero`, `m_w_neg`, `m_nf_neg`,
    /// `m_m_zero`), give the reason.
    fn mos_size(
        &self,
        r: &mut Resolver<'_>,
        k: usize,
        holder: DefId,
        i: ElemIdx,
        seen: &mut SizeSeen,
    ) -> Result<Size, String> {
        let opts = self.bin_opts;
        let d = &self.defs[holder.idx()];
        let params = d.element_params(&d.elements[i]);
        let mut value = |key: &str| -> Result<Option<f64>, String> {
            let Some(sym) = self.syms.get(key) else {
                return Ok(None);
            };
            let Some(p) = params.iter().rfind(|p| p.name == sym) else {
                return Ok(None);
            };
            let what = key.to_ascii_uppercase();
            match r.eval_param(p, k, Statistical::Rejected, Text::Body).0 {
                Ok(v) if v.is_finite() => Ok(Some(v)),
                Ok(_) => Err(format!("{what}: {OUT_OF_RANGE}")),
                Err(why) => Err(format!("{what}: {why}")),
            }
        };
        let l = value("l")?.unwrap_or(opts.defl) * opts.scale;
        seen.l = Some(l);
        let w = value("w")?.unwrap_or(opts.defw) * opts.scale;
        seen.w = Some(w);
        let nf = value("nf")?.unwrap_or(1.0);
        seen.nf = Some(nf);
        let size = Size {
            l,
            w,
            nf,
            wnflag: value("wnflag")?.map(|flag| flag != 0.0),
            nfin: value("nfin")?.unwrap_or(1.0),
            wsheet: value("wsheet")?.unwrap_or(0.0) * opts.scale,
        };
        let stop = |BadSize { what, value }| -> Result<Size, String> {
            Err(format!(
                "{what}={}: HSPICE stops at this size",
                fmt_num(value)
            ))
        };
        if let Some(bad) = size.bad() {
            return stop(bad);
        }
        match value("m")?.and_then(bad_multiplier) {
            Some(bad) => stop(bad),
            None => Ok(size),
        }
    }

    /// The first item `key` of card `md` of `d`.
    fn card_key<'d>(&self, d: &'d Def, md: &ModelDef, key: &str) -> Option<&'d CardParam> {
        let sym = self.syms.get(key)?;
        d.card_params(md).iter().find(|cp| cp.name == sym)
    }

    /// The value of `cp`, an item of card `md`, when it is a plain number
    /// (the parser's number, not one in quotes).
    fn plain_number(&self, md: &ModelDef, cp: &CardParam) -> Option<f64> {
        if cp.num.is_nan() {
            return None;
        }
        let text = self.files[md.loc.file as usize].text.as_bytes();
        let quoted =
            cp.start < cp.end && cp.start > 0 && text.get(cp.start as usize - 1) == Some(&b'\'');
        (!quoted).then_some(cp.num)
    }

    /// What the bin `md` of `d` limits besides the length, or `None` when
    /// it does not set the limits of its level (`src/models/bins.rs`,
    /// `bin_across`): level 72 (the first `level` of the card, a plain
    /// number) reads `nfin*` and `wsheet*`, not `wmin` and `wmax` (decks
    /// `k_lw`, `h_six_w_out`).
    fn across(&self, d: &Def, md: &ModelDef) -> Option<Across> {
        let finfet = self
            .card_key(d, md, "level")
            .is_some_and(|cp| self.plain_number(md, cp) == Some(72.0));
        Across::of(|key| self.card_key(d, md, key).is_some(), finfet)
    }

    /// The ranges of the bin `md` of `d`, evaluated at level `j`: each
    /// limit is the first item of its key (deck `mdl_dup_keys`), times
    /// `.option scalm` but for the fin counts (`src/models/bins.rs`,
    /// `limits`).
    fn bin_limits(
        &self,
        r: &mut Resolver<'_>,
        j: usize,
        d: &Def,
        md: &ModelDef,
        across: Across,
    ) -> Result<Limits, String> {
        let scalm = self.bin_opts.scalm;
        let card = self.syms.name(md.name);
        let mut param = |key: &str, factor: f64| -> Result<f64, String> {
            let cp = self
                .card_key(d, md, key)
                .ok_or_else(|| missing_limits(card))?;
            let what = key.to_ascii_uppercase();
            match r
                .eval_param(&cp.param(md), j, Statistical::Allowed, Text::Body)
                .0
            {
                Ok(v) if v.is_finite() => Ok(v * factor),
                Ok(_) => Err(format!("{what} of model `{card}`: {OUT_OF_RANGE}")),
                Err(why) => Err(format!("{what} of model `{card}`: {why}")),
            }
        };
        let lmin = param("lmin", scalm)?;
        let lmax = param("lmax", scalm)?;
        let width = if across.width {
            Some((param("wmin", scalm)?, param("wmax", scalm)?))
        } else {
            None
        };
        let fins = if across.fins {
            Some((param("nfinmin", 1.0)?, param("nfinmax", 1.0)?))
        } else {
            None
        };
        let sheet = if across.sheet {
            Some((param("wsheetmin", scalm)?, param("wsheetmax", scalm)?))
        } else {
            None
        };
        Ok(Limits {
            lmin,
            lmax,
            width,
            fins,
            sheet,
        })
    }

    /// The names that the text of `p`, evaluated at level `j`, reads and
    /// that level `k` (`j < k`) sees otherwise (another definition, or one
    /// where level `j` has none), each with the scope of the level that
    /// binds it for `k`.
    pub(super) fn bound_below(
        &self,
        r: &Resolver<'_>,
        p: &ParamDef,
        j: usize,
        k: usize,
    ) -> Vec<(String, String)> {
        if j >= k || p.num.is_some() {
            return Vec::new();
        }
        let Some(text) = self.param_text(p) else {
            return Vec::new();
        };
        let Ok(e) = netlist_expr::parse(&text) else {
            return Vec::new();
        };
        netlist_expr::free_names(&e)
            .into_iter()
            .filter_map(|name| {
                let sym = self.syms.get(&name)?;
                let below = r.find(k, sym)?;
                let differs = r.find(j, sym).is_none_or(|at| !std::ptr::eq(at.p, below.p));
                differs.then(|| {
                    (
                        self.syms.name(sym).to_owned(),
                        r.scope(below.level).path.clone(),
                    )
                })
            })
            .collect()
    }

    /// The caveat of the known gap, when the limits of the bins `bins` of
    /// `d`, at level `j` below the MOSFET's level `k`, read a name that the
    /// MOSFET's level sees otherwise.
    fn limits_below(
        &self,
        r: &Resolver<'_>,
        j: usize,
        k: usize,
        d: &Def,
        bins: &[&ModelDef],
    ) -> Option<String> {
        if j >= k {
            return None;
        }
        let mut names: Vec<(String, String)> = Vec::new();
        for &md in bins {
            for cp in d.card_params(md) {
                let key = self.syms.name(cp.name);
                if !is_limit(key) {
                    continue;
                }
                for found in self.bound_below(r, &cp.param(md), j, k) {
                    if !names.iter().any(|(n, _)| *n == found.0) {
                        names.push(found);
                    }
                }
            }
        }
        let (first, at) = names.first()?;
        let more = match names.len() {
            1 => String::new(),
            n => format!(" (and {} more names)", n - 1),
        };
        Some(format!(
            "the limits of the bins read `{first}`{more}, which a level below the bins also defines (`{at}` on this path): HSPICE evaluates the limits of a bin in the instance of the first MOSFET that looks at the bin (breadth-first), so for that MOSFET its choice can differ (known gap, `scripts/hspice_kit/README.md`); this choice uses the limits where the bins are defined, as the model selector does"
        ))
    }
}
