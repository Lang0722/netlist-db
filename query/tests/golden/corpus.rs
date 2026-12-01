//! Every case of the golden corpus: the R value of every resistor and the
//! values of every source equal HSPICE's.

use crate::common::{close_golden, expected_in, load, repo};
use netlist_query::{LoadOptions, Netlist};
use std::path::PathBuf;

/// Every case directory of the golden corpus, by name.
fn cases() -> Vec<(String, PathBuf)> {
    let mut out: Vec<(String, PathBuf)> = std::fs::read_dir(repo("golden/cases"))
        .unwrap()
        .map(|e| e.unwrap().path())
        .filter(|p| p.is_dir())
        .map(|p| (p.file_name().unwrap().to_string_lossy().into_owned(), p))
        .collect();
    out.sort();
    out
}

/// The R value of every resolved resistor of every golden case equals the
/// `.op` value (times the instance `m`: `.op` prints R/m). A case is
/// skipped only when HSPICE rejects it (`extra.rejected`, with a NOTES.md
/// line that says REJECTED), and a resistor
/// only when its `.op` value is temperature-adjusted
/// (`extra.skip_value_check`, with a NOTES.md line for the case).
#[test]
fn golden_all_resistors() {
    let notes = std::fs::read_to_string(repo("golden/NOTES.md")).unwrap();
    let mut failures: Vec<String> = Vec::new();
    let (mut loaded, mut rejected, mut checked, mut skipped) = (0, 0, 0, 0);
    let all = cases();
    for (case, dir) in &all {
        let exp = expected_in(dir);
        let extra = &exp["extra"];
        if !extra["rejected"].is_null() {
            assert!(
                notes
                    .lines()
                    .any(|l| l.contains(&format!("`{case}`")) && l.contains("REJECTED")),
                "{case}: `extra.rejected` with no NOTES.md line that says REJECTED"
            );
            rejected += 1;
            continue;
        }
        let resistors = exp["resistors"].as_array().unwrap();
        let skip: Vec<&str> = extra["skip_value_check"]
            .as_array()
            .map(|a| a.iter().map(|v| v.as_str().unwrap()).collect())
            .unwrap_or_default();
        if !skip.is_empty() {
            assert!(
                notes
                    .lines()
                    .any(|l| l.contains(&format!("`{case}`")) && l.contains("skip_value_check")),
                "{case}: `skip_value_check` with no NOTES.md line that gives the reason"
            );
        }
        for s in &skip {
            assert!(
                resistors.iter().any(|r| r["path"] == *s),
                "{case}: skipped path `{s}` is not a resistor of the case"
            );
        }
        let net = match Netlist::load(&LoadOptions::new(dir.join("deck.sp"))) {
            Ok(net) => net,
            Err(e) => {
                failures.push(format!("{case}: load: {e}"));
                continue;
            }
        };
        loaded += 1;
        for r in resistors {
            let path = r["path"].as_str().unwrap();
            if skip.contains(&path) {
                skipped += 1;
                continue;
            }
            let want = r["value"].as_f64().unwrap() * r["m"].as_f64().unwrap_or(1.0);
            let got = net.resolve_element(path).map(|ep| {
                ep.params
                    .iter()
                    .find(|p| p.name.eq_ignore_ascii_case("r"))
                    .map(|p| (p.value, p.unresolved.clone()))
            });
            match got {
                Ok(Some((Some(v), _))) if close_golden(v, want) => checked += 1,
                other => failures.push(format!("{case}: {path}: want {want}, got {other:?}")),
            }
        }
    }
    assert!(
        failures.is_empty(),
        "{} mismatches:\n{}",
        failures.len(),
        failures.join("\n")
    );
    assert_eq!(loaded + rejected, all.len(), "every case dir is covered");
    // 738 after the 8b-G probes; new cases only add to it
    assert!(checked >= 738, "only {checked} resistors checked");
    assert_eq!(
        skipped, 20,
        "only the temperature-adjusted res_tc_positional r1-r4, rcl_param_tc r1, r3, rcl_tc_kw_after r4, r5, rcl_kw_after_more r7-r9 and tc_tnom_dtemp r1-r5, the output variables of rcl_output_var r1, r2 and the `.prot` names of prot_param r1, r2 are skipped"
    );
}

/// The `dc`, `ac` and `acphase` of every source in `extra.sources` equal
/// HSPICE's (`op_value` where `.op` differs from `.option list`): with no
/// DC value, a function gives its value at t=0 (golden `src_fn_nodc`,
/// `src_sin_t0`, `pwl_*`), and an AC magnitude with no phase gives phase 0
/// (`src_ac_default_phase`).
#[test]
fn golden_sources() {
    let mut failures: Vec<String> = Vec::new();
    let mut checked = 0;
    for (case, dir) in cases() {
        let exp = expected_in(&dir);
        let extra = &exp["extra"];
        let Some(sources) = extra["sources"].as_object() else {
            continue;
        };
        if !extra["rejected"].is_null() {
            continue;
        }
        let net = load(dir.join("deck.sp"));
        for (name, s) in sources {
            let ep = match net.resolve_element(name) {
                Ok(ep) => ep,
                Err(e) => {
                    failures.push(format!("{case}: {name}: {e}"));
                    continue;
                }
            };
            let want_dc = s["op_value"].as_f64().or(s["dc"].as_f64()).unwrap();
            let mut check = |key: &str, want: f64| {
                let got = ep
                    .params
                    .iter()
                    .find(|p| p.name.eq_ignore_ascii_case(key))
                    .and_then(|p| p.value);
                match got {
                    Some(v) if close_golden(v, want) || v == want => checked += 1,
                    _ => failures.push(format!("{case}: {name}.{key}: want {want}, got {got:?}")),
                }
            };
            check("dc", want_dc);
            if let Some(m) = s["ac_mag"].as_f64() {
                check("ac", m);
            }
            if let Some(p) = s["ac_phase"].as_f64() {
                check("acphase", p);
            }
        }
    }
    assert!(failures.is_empty(), "{}", failures.join("\n"));
    assert!(checked >= 40, "only {checked} source values checked");
}
