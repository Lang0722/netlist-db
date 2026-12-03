//! The diagnostics of the DSPF files: of an included file (devices in
//! blocks, blocks too large to hold), and of a back-annotated one (the
//! names that do not fit the netlist, [`fit_diags`]: one for each file and
//! reason, with the counts and the first few names, each with why it does
//! not resolve).

use super::{
    back_annotated::{LetterExample, Misses, NameFit, Reason},
    format::{BLOCK_LIMIT, DspfNet, ReadError},
    included::IncludedRead,
};
use crate::{
    Netlist,
    api::Level,
    model::{DefId, Diag, LocIdx},
    show::plural,
};
use std::path::Path;

/// The examples that a diagnostic or a caveat shows of a list of names.
pub(super) const EXAMPLES: usize = 5;

/// The first [`EXAMPLES`] of `shown` (names as answers show them) joined
/// by `, `, then `, …` when there are more (`total` in all).
pub(super) fn first_names(shown: impl Iterator<Item = String>, total: usize) -> String {
    let mut out: Vec<String> = shown.take(EXAMPLES).collect();
    if total > EXAMPLES {
        out.push("…".to_owned());
    }
    out.join(", ")
}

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
    if let Some(LetterExample { written, read }) = &fit.letter_example {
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
    Some(Diag {
        level: Level::Warning,
        code,
        message: format!(
            "{what} of `{}` {verb}: {}{after}",
            place.file,
            first_names(m.examples.iter().cloned(), total)
        ),
        loc: Some(place.loc),
    })
}

/// The warning of the R and C lines in the blocks of file `f` that are not
/// parasitics.
pub(super) fn stray_diag(f: usize, read: &IncludedRead) -> Option<Diag> {
    let line = read.stray.first_line?;
    let n = read.stray.count;
    Some(Diag {
        level: Level::Warning,
        code: "dspf_device_in_block",
        message: format!(
            "{n} R or C line{} after a `*|NET` block of this DSPF {} not connect to the nodes of the block: {} read as {} of the netlist, not as parasitics (an instance section with no `* Instance Section` line before it)",
            plural(n, "", "s"),
            plural(n, "does", "do"),
            plural(n, "it is", "they are"),
            plural(n, "a device", "devices"),
        ),
        loc: Some(LocIdx {
            file: f as u32,
            line,
        }),
    })
}

/// The warning of the blocks of file `f` that were too large to hold.
pub(super) fn too_large_diag(f: usize, read: &IncludedRead) -> Option<Diag> {
    let big: Vec<&DspfNet> = read
        .blocks
        .iter()
        .map(|b| &b.net)
        .filter(|n| n.unchecked)
        .collect();
    too_large(
        big.as_slice(),
        LocIdx {
            file: f as u32,
            line: big.first()?.at.line,
        },
    )
}

/// The warning of the blocks `big` (the first at `loc`), when there are
/// some.
pub(super) fn too_large(big: &[&DspfNet], loc: LocIdx) -> Option<Diag> {
    let n = big.len();
    if n == 0 {
        return None;
    }
    let shown = first_names(big.iter().map(|b| format!("`{}`", b.name)), n);
    Some(Diag {
        level: Level::Warning,
        code: "dspf_block_too_large",
        message: format!(
            "{n} `*|NET` block{} of this DSPF {} larger than the {} MiB that the loader holds for one block ({shown}): {} R and C lines were counted as parasitics without checking that they connect to the net, so a device line in {} counts as a parasitic, and {} lines are not listed by the physical view",
            plural(n, "", "s"),
            plural(n, "is", "are"),
            BLOCK_LIMIT >> 20,
            plural(n, "its", "their"),
            plural(n, "it", "them"),
            plural(n, "its", "their"),
        ),
        loc: Some(loc),
    })
}

/// The warning of the blocks `unmatched` among the `blocks` of `file`
/// (named by the `.option sim_dspf` at `loc`), when there is one.
pub(super) fn unmatched_diag(
    net: &Netlist,
    def: DefId,
    file: &str,
    loc: LocIdx,
    unmatched: &[&str],
    blocks: usize,
) -> Option<Diag> {
    if unmatched.is_empty() {
        return None;
    }
    let shown = first_names(unmatched.iter().map(|n| format!("`{n}`")), unmatched.len());
    Some(Diag {
        level: Level::Warning,
        code: "dspf_net_unmatched",
        message: format!(
            "{} of the {blocks} `*|NET` blocks of `{file}` name no net of `{}` ({shown}): they give no parasitics (HSPICE: \"no match for net\")",
            unmatched.len(),
            net.def_display(def),
        ),
        loc: Some(loc),
    })
}

/// The warning of a `.option sim_dspf` file that cannot be opened (looked
/// for at `path`).
pub(super) fn file_missing(file: &str, path: &Path, loc: LocIdx) -> Diag {
    Diag {
        level: Level::Warning,
        code: "dspf_file_missing",
        message: format!(
            "`.option sim_dspf` names `{file}`, which cannot be read (looked for `{}`): its parasitics are not given",
            path.display()
        ),
        loc: Some(loc),
    }
}

/// The warning of a `.option sim_dspf` file that failed to be read to its
/// end (`e`).
pub(super) fn read_failed(file: &str, e: &ReadError, loc: LocIdx) -> Diag {
    let again = match e {
        ReadError::Changed => "; load the deck again",
        ReadError::Io(_) => "",
    };
    Diag {
        level: Level::Warning,
        code: "dspf_read_failed",
        message: format!(
            "`.option sim_dspf` file `{file}` was not read to its end ({e}): its parasitics are not given{again}"
        ),
        loc: Some(loc),
    }
}

/// The warning of a `.option sim_dspf` whose scope names nothing.
pub(super) fn scope_unknown(scope: Option<&str>, file: &str, loc: LocIdx) -> Diag {
    Diag {
        level: Level::Warning,
        code: "dspf_scope_unknown",
        message: format!(
            "`.option sim_dspf` scope `{}` names no subckt and no instance (HSPICE: \"Wrong instance or subckt name\"): the parasitics of `{file}` are not given",
            scope.unwrap_or("")
        ),
        loc: Some(loc),
    }
}

#[cfg(test)]
mod tests {
    use super::{FitPlace, fit_diags};
    use crate::{
        dspf::back_annotated::{LetterExample, NameFit, Reason},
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
        fit.letter_example = Some(LetterExample {
            written: "MXB0/XI0/MN1".to_owned(),
            read: "XB0/XI0/MN1".to_owned(),
        });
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
