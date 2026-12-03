//! The diagnostics of the names of a back-annotated DSPF that do not fit
//! the netlist ([`fit_diags`]): one for each file and reason, with the
//! counts and the first few names, each with why it does not resolve.

use super::below::{EXAMPLES, Misses, NameFit, Reason};
use crate::{
    api::Level,
    model::{Diag, LocIdx},
    show::plural,
};

/// The file and the `.option sim_dspf` line that the diagnostics are for.
pub(super) struct FitPlace<'a> {
    pub(super) file: &'a str,
    pub(super) loc: LocIdx,
    /// The definition of the scope, as answers show it.
    pub(super) scope: &'a str,
}

/// The diagnostics of `fit` (after `dspf_net_unmatched`), in the order of
/// [`Reason::ALL`], then the note of the records read without their
/// letter.
pub(super) fn fit_diags(fit: &NameFit, place: &FitPlace<'_>) -> Vec<Diag> {
    let mut out: Vec<Diag> = Reason::ALL
        .iter()
        .filter_map(|&r| reason_diag(r, &fit.misses[r as usize], place))
        .collect();
    if let Some((written, read)) = &fit.letter_example {
        let n = fit.pins.by_letter;
        out.push(Diag {
            level: Level::Info,
            code: "dspf_device_letter",
            message: format!(
                "{n} `*|I` record{} of `{}` {} a device with its element letter in front of the instance path (`{written}`, read as `{read}`), as an instance section writes a device below an `X` path: {} read without the letter (a StarRC convention, not checked against its manual)",
                plural(n, "", "s"),
                place.file,
                plural(n, "names", "name"),
                plural(n, "it is", "they are"),
            ),
            loc: Some(place.loc),
        });
    }
    out
}

/// The diagnostic of the names `m` that do not resolve for reason `r`.
fn reason_diag(r: Reason, m: &Misses, place: &FitPlace<'_>) -> Option<Diag> {
    let total = m.blocks + m.records;
    if total == 0 {
        return None;
    }
    let what = match (m.blocks, m.records) {
        (b, 0) => format!("{b} `*|NET` block{}", plural(b, "", "s")),
        (0, i) => format!("{i} `*|I` record{}", plural(i, "", "s")),
        (b, i) => format!(
            "{b} `*|NET` block{} and {i} `*|I` record{}",
            plural(b, "", "s"),
            plural(i, "", "s")
        ),
    };
    let (code, verb, after) = match r {
        Reason::InstanceMissing => (
            "dspf_path_instance_missing",
            format!(
                "name{} a path through an instance that `{}` does not have below it",
                plural(total, "s", ""),
                place.scope
            ),
            match (m.blocks, m.records) {
                (_, 0) => ": they give no parasitics",
                (0, _) => ": the pins are not matched",
                _ => ": the blocks give no parasitics, and the pins of the records are not matched",
            },
        ),
        Reason::NetMissing => (
            "dspf_path_net_missing",
            format!(
                "name{} a net that the instance at the end of the path does not have",
                plural(total, "s", "")
            ),
            ": they give no parasitics",
        ),
        Reason::DeviceMissing => (
            "dspf_device_missing",
            format!(
                "name{} an element that is not in the instance of the path",
                plural(total, "s", "")
            ),
            ": the pins are not matched",
        ),
        Reason::PinUnknown => (
            "dspf_pin_unknown",
            format!(
                "name{} a pin that is no terminal of the element (HSPICE's default terminal names of `.option BA_TERMINAL`, or a port of an `X` line)",
                plural(total, "s", "")
            ),
            ": the pins are not matched",
        ),
    };
    let more = if total > EXAMPLES { ", …" } else { "" };
    Some(Diag {
        level: Level::Warning,
        code,
        message: format!(
            "{what} of `{}` {verb}: {}{more}{after}",
            place.file,
            m.examples.join(", ")
        ),
        loc: Some(place.loc),
    })
}

#[cfg(test)]
mod tests {
    use super::{FitPlace, fit_diags};
    use crate::{
        dspf::below::{NameFit, Reason},
        model::LocIdx,
    };

    #[test]
    fn one_diagnostic_per_reason() {
        let mut fit = NameFit::default();
        let m = &mut fit.misses[Reason::InstanceMissing as usize];
        m.blocks = 1;
        m.records = 2;
        m.examples = vec!["`XB9/mid` (no `XB9` in `top`)".to_owned()];
        let p = &mut fit.misses[Reason::PinUnknown as usize];
        p.records = 1;
        p.examples = vec!["`XB0/XI0/MN1:Q` (a mosfet)".to_owned()];
        fit.pins.by_letter = 3;
        fit.letter_example = Some(("MXB0/XI0/MN1".to_owned(), "XB0/XI0/MN1".to_owned()));
        let place = FitPlace {
            file: "top.dspf",
            loc: LocIdx { file: 0, line: 2 },
            scope: "top",
        };
        let d = fit_diags(&fit, &place);
        let codes: Vec<&str> = d.iter().map(|d| d.code).collect();
        assert_eq!(
            codes,
            [
                "dspf_path_instance_missing",
                "dspf_pin_unknown",
                "dspf_device_letter"
            ]
        );
        assert_eq!(
            d[0].message,
            "1 `*|NET` block and 2 `*|I` records of `top.dspf` name a path through an instance that `top` does not have below it: `XB9/mid` (no `XB9` in `top`): the blocks give no parasitics, and the pins of the records are not matched"
        );
        assert!(
            d[2].message
                .starts_with("3 `*|I` records of `top.dspf` name a device")
        );
    }
}
