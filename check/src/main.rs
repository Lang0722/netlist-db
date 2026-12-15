//! `netlist-check deck.sp [--top NAME] [--rules FILE] [--json]`: the
//! checks of the crate on one netlist.
use netlist_check::checks::{Rules, run};
use std::{path::Path, process::ExitCode};

const USAGE: &str = "netlist-check <deck> [--top <subckt>] [--rules <file.json>] [--json]";

fn check(args: &[String]) -> Result<String, String> {
    let (mut deck, mut top, mut rules, mut json) = (None, None, None, false);
    let mut args = args.iter();
    while let Some(arg) = args.next() {
        let mut value = || {
            args.next()
                .ok_or_else(|| format!("{arg} needs a value\n{USAGE}"))
        };
        match arg.as_str() {
            "--top" => top = Some(value()?.as_str()),
            "--rules" => rules = Some(value()?),
            "--json" => json = true,
            _ if deck.is_none() && !arg.starts_with("--") => deck = Some(arg),
            _ => return Err(format!("{arg}: not understood\n{USAGE}")),
        }
    }
    let deck = deck.ok_or_else(|| USAGE.to_owned())?;
    let rules: Rules = match rules {
        None => Rules::default(),
        Some(file) => {
            let text = std::fs::read_to_string(file).map_err(|e| format!("{file}: {e}"))?;
            serde_json::from_str(&text).map_err(|e| format!("{file}: {e}"))?
        }
    };
    let design = netlist_check::load(Path::new(deck), top)?;
    let report = run(&design, &rules);
    if json {
        return serde_json::to_string_pretty(&report).map_err(|e| e.to_string());
    }
    let mut out = String::new();
    for found in &report.findings {
        let cell = if found.cell.is_empty() {
            "(top level)"
        } else {
            &found.cell
        };
        let instances = if found.copies == 1 {
            "instance"
        } else {
            "instances"
        };
        out.push_str(&format!(
            "{} {} in {cell}, {} {instances}: {}\n",
            found.check, found.path, found.copies, found.what
        ));
    }
    for census in &report.structures {
        out.push_str(&format!(
            "structure {}: {}\n",
            census.structure, census.instances
        ));
    }
    for note in &report.notes {
        out.push_str(&format!("note: {note}\n"));
    }
    out.push_str(&format!(
        "{} findings; {} cells stand for the design\n",
        report.findings.len(),
        design.cells.len()
    ));
    Ok(out)
}

fn main() -> ExitCode {
    let args: Vec<String> = std::env::args().skip(1).collect();
    match check(&args) {
        Ok(out) => {
            print!("{out}");
            ExitCode::SUCCESS
        }
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
