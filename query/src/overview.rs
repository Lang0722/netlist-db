//! The overview of a loaded deck ([`Netlist::summary`]) and the pages of
//! its diagnostics ([`Netlist::diagnostics`]).

use crate::{
    Netlist,
    api::{self, Diagnostic, Level, Page, Paged, QueryError, Summary},
    model::{Diag, ElemKind, ROOT, Root},
};

/// [`Netlist::summary`].
pub(crate) fn summary(net: &Netlist) -> Summary {
    let root = &net.defs[ROOT.idx()];
    let top_level_instances = root
        .elements
        .iter()
        .filter(|e| e.alter.is_none() && e.kind == ElemKind::Instance)
        .count();
    let alter_definitions = net.defs[1..].iter().filter(|d| d.alter.is_some()).count();
    Summary {
        files: net.distinct_files,
        definitions: net.defs.len() - 1 - alter_definitions,
        alter_definitions,
        root: match net.root {
            Root::TopLevel => "top-level".to_owned(),
            Root::Subckt(id) => format!("subckt:{}", net.def_display(id)),
            Root::None => "none".to_owned(),
        },
        top_level_instances,
        expanded_devices: net.hier.expanded_devices.clone(),
        expanded_instances: net.hier.expanded_instances,
        expanded_note: net.hier.expanded_note.clone(),
        parhier: net.parhier.as_str().to_owned(),
        diagnostics_count: net.diags.len(),
        errors: net.diags.iter().filter(|d| d.level == Level::Error).count(),
        alter_runs: net.alters.len(),
        expanded_parasitics: net.hier.expanded_parasitics.clone(),
        dspf: net.dspf_files(),
        top_level_connects: net.connect_stmts(ROOT),
        top_level_connects_total: root.connects.len(),
    }
}

/// [`Netlist::diagnostics`].
pub(crate) fn diagnostics(
    net: &Netlist,
    level: Option<Level>,
    page: &Page,
) -> Result<Paged<Diagnostic>, QueryError> {
    let picked: Vec<&Diag> = net
        .diags
        .iter()
        .filter(|d| level.is_none_or(|l| d.level == l))
        .collect();
    Ok(api::page(picked.into_iter(), page)?.map(|d| Diagnostic {
        level: d.level,
        code: d.code,
        message: d.message.clone(),
        loc: d.loc.map(|l| net.loc(l)),
    }))
}
