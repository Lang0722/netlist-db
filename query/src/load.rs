//! The load pipeline of [`Netlist::load`]: parse the deck (the parser gets
//! each included DSPF without its parasitic lines, read as a stream by
//! [`crate::dspf::read_included`]), lower the parser's builders into the
//! model ([`crate::lower`]) and move its lines to the lines of the files
//! ([`map_model_lines`]), keep the file texts, attach the blocks of
//! the included DSPF files, analyse the hierarchy ([`crate::hier`]), and
//! attach the `.option sim_dspf` files.
//!
//! The order is fixed: [`crate::dspf::attach_included`] counts the
//! parasitics of each definition before [`crate::hier::analyze`] counts
//! the devices (it gets the definitions with an included DSPF in its
//! [`LoadFacts`]), and the diagnostics of the `.option sim_dspf` files
//! come last (see [`Netlist::diagnostics`]).

use crate::{
    LoadOptions, Netlist,
    api::{Level, LoadError},
    dspf::{IncludedFile, IncludedFiles, IncludedRead, is_dspf_file, read_included},
    hier::{self, LoadFacts},
    lower::{self, Lowered, run_parser},
    model::{Def, LineMap, LocIdx, ParamDef, SourceFile},
};
use netlist_db::parser::SupplyText;
use netlist_db::{FileId, Files, ParseErrorInner, ParseOptions, Parsed, parse_tree::Segment};
use std::{
    path::{Path, PathBuf},
    sync::{Arc, Mutex},
};

/// The included DSPF files that the parser got from
/// [`read_included`], by path.
type Reads = Arc<Mutex<Vec<(PathBuf, IncludedRead)>>>;

/// Parses and loads the deck of `opts`.
pub(crate) fn load(opts: &LoadOptions) -> Result<Netlist, LoadError> {
    let shown = opts.path.display();
    match std::fs::metadata(&opts.path) {
        Ok(meta) if meta.is_dir() => {
            return Err(LoadError::Io(format!(
                "\"{shown}\" is a directory, not a netlist file"
            )));
        }
        Ok(_) => {}
        Err(e) => return Err(LoadError::Io(format!("cannot read \"{shown}\": {e}"))),
    }
    let reads = Reads::default();
    let (parsed, files) = parse(opts, supply(reads.clone()))?;
    if let Some(e) = top_io_error(&parsed) {
        return Err(LoadError::Io(format!("cannot read \"{shown}\": {e}")));
    }
    let reads = std::mem::take(&mut *reads.lock().unwrap_or_else(|p| p.into_inner()));
    build_with(parsed, files, reads, opts)
}

/// What the parser reads of each included DSPF: [`read_included`] gives
/// the text without the parasitic lines, and keeps the rest in `reads`.
fn supply(reads: Reads) -> SupplyText {
    SupplyText(Arc::new(move |path: &Path| {
        if !is_dspf_file(path).unwrap_or(false) {
            return None;
        }
        Some(read_included(path).map(|(text, read)| {
            reads
                .lock()
                .unwrap_or_else(|p| p.into_inner())
                .push((path.to_path_buf(), read));
            text
        }))
    }))
}

/// Builds the netlist from the parser's output for the deck of `opts`.
#[cfg(test)]
pub(crate) fn build(
    parsed: Parsed,
    files: Files,
    opts: &LoadOptions,
) -> Result<Netlist, LoadError> {
    build_with(parsed, files, Vec::new(), opts)
}

/// [`build`], with the included DSPF files `reads` that the parser read
/// without their parasitic lines.
fn build_with(
    parsed: Parsed,
    files: Files,
    reads: Vec<(PathBuf, IncludedRead)>,
    opts: &LoadOptions,
) -> Result<Netlist, LoadError> {
    let Files { inner: texts } = files;
    if let Some(i) = texts.iter().position(|t| u32::try_from(t.len()).is_err()) {
        return Err(LoadError::Io(format!(
            "\"{}\" is larger than 4 GiB, which is not supported",
            parsed.inner[i].0.path().display()
        )));
    }
    let paths: Vec<String> = parsed
        .inner
        .iter()
        .map(|(id, _)| id.path().display().to_string())
        .collect();
    let (maps, reads) = line_maps(&parsed, reads);
    let Lowered {
        mut net,
        protected_regions,
        file_defs,
    } = lower::lower(&parsed, &texts, &paths, &maps, opts)?;
    map_model_lines(&mut net, &maps);
    net.distinct_files = distinct_files(&parsed);
    net.files = source_files(texts, paths, maps);
    // the parasitics of included DSPF files are not devices
    let dspf_diags = crate::dspf::attach_included(&mut net, IncludedFiles { reads, file_defs });
    net.diags.extend(dspf_diags);
    let facts = LoadFacts {
        errors: net.diags.iter().filter(|d| d.level == Level::Error).count(),
        protected_regions,
        dspf_defs: net.included_dspf_defs(),
    };
    let (analysis, diags) = hier::analyze(&net, facts);
    net.hier = analysis;
    append_diags(&mut net.diags, diags);
    let dspf_diags = crate::dspf::attach_sim_dspf(&mut net);
    net.diags.extend(dspf_diags);
    Ok(net)
}

/// The line map of each file of `parsed` that the parser read without its
/// parasitic lines, and the reads of those files, by `ParsedId`.
fn line_maps(
    parsed: &Parsed,
    reads: Vec<(PathBuf, IncludedRead)>,
) -> (Vec<Option<LineMap>>, Vec<IncludedFile>) {
    let mut maps = vec![None; parsed.inner.len()];
    let mut by_file = Vec::new();
    for (path, mut read) in reads {
        let Some(i) = parsed
            .inner
            .iter()
            .position(|(id, _)| matches!(id, FileId::Include { path: p } if *p == path))
        else {
            continue;
        };
        maps[i] = Some(std::mem::take(&mut read.lines));
        by_file.push(IncludedFile { file: i, read });
    }
    by_file.sort_by_key(|r| r.file);
    (maps, by_file)
}

/// The number of distinct files of `parsed`: `a/../b.sp` and `b.sp` are
/// one file.
fn distinct_files(parsed: &Parsed) -> usize {
    let mut canon: Vec<std::path::PathBuf> = parsed
        .inner
        .iter()
        .map(|(id, _)| std::fs::canonicalize(id.path()).unwrap_or_else(|_| id.path().to_owned()))
        .collect();
    canon.sort_unstable();
    canon.dedup();
    canon.len()
}

/// The loaded files, by the parser's `ParsedId`: their paths, texts, and
/// the line maps of the texts that left lines out.
fn source_files(
    texts: Vec<String>,
    paths: Vec<String>,
    maps: Vec<Option<LineMap>>,
) -> Vec<SourceFile> {
    texts
        .into_iter()
        .zip(paths)
        .zip(maps)
        .map(|((text, path), lines)| SourceFile { path, text, lines })
        .collect()
}

/// Moves every line of the lowered model `net` from the lines of the
/// texts that the parser read to the lines of the files: `maps` has the
/// map of each file (by `ParsedId`) whose text left lines out.
pub(crate) fn map_model_lines(net: &mut Netlist, maps: &[Option<LineMap>]) {
    if maps.iter().all(Option::is_none) {
        return;
    }
    let line = |loc: &mut LocIdx| {
        if let Some(Some(m)) = maps.get(loc.file as usize) {
            loc.line = m.file_line(loc.line);
        }
    };
    let param = |p: &mut ParamDef| line(&mut p.loc);
    for d in &mut net.defs {
        map_def(d, &line, &param, maps);
    }
    net.options.iter_mut().for_each(param);
    net.tnom.iter_mut().for_each(param);
    net.temps.iter_mut().for_each(param);
    net.alters.iter_mut().for_each(line);
    net.missing_ends.iter_mut().for_each(line);
    for d in &mut net.diags {
        d.loc.iter_mut().for_each(line);
    }
    for s in &mut net.swept {
        line(&mut s.loc);
        if let Some(b) = &mut s.data {
            line(&mut b.loc);
        }
    }
}

/// [`map_model_lines`] for the lines of definition `d`.
fn map_def(
    d: &mut Def,
    line: &impl Fn(&mut LocIdx),
    param: &impl Fn(&mut ParamDef),
    maps: &[Option<LineMap>],
) {
    line(&mut d.loc);
    if let Some(Some(m)) = maps.get(d.text.file as usize) {
        d.text_line = m.file_line(d.text_line);
    }
    d.first_dup.iter_mut().for_each(line);
    d.defaults.iter_mut().for_each(param);
    d.params.iter_mut().for_each(param);
    d.elem_params.iter_mut().for_each(param);
    for f in &mut d.funcs {
        line(&mut f.loc);
    }
    for e in &mut d.elements {
        line(&mut e.loc);
    }
    for c in &mut d.connects {
        line(&mut c.loc);
    }
    for md in &mut d.models {
        line(&mut md.loc);
        if let Some(Some(m)) = maps.get(md.loc.file as usize) {
            // (the card's lines are those of its file)
            for cp in &mut d.card_params[md.params.range()] {
                cp.line = m.file_line(cp.line);
            }
        }
    }
}

/// Appends `later` to `diags`. The longer list takes the other, so the two
/// are not both whole copies at once.
fn append_diags<T>(diags: &mut Vec<T>, mut later: Vec<T>) {
    if later.len() > diags.len() {
        later.splice(0..0, std::mem::take(diags));
        *diags = later;
    } else {
        diags.extend(later);
    }
}

/// Parses the deck of `opts`, the included DSPF files from `supply`.
fn parse(opts: &LoadOptions, supply: SupplyText) -> Result<(Parsed, Files), LoadError> {
    let popts = ParseOptions {
        title_line: opts.title_line,
        lib_override: opts.lib_override.clone(),
        // the loader reports a `.prot` region, and reads none of it
        skip_prot: true,
        supply: Some(supply),
    };
    let file_id = FileId::Include {
        path: opts.path.clone(),
    };
    run_parser(file_id, &popts)
}

/// The error of a top file that could not be read (the parser then gives a
/// single error without a position).
fn top_io_error(parsed: &Parsed) -> Option<&std::io::Error> {
    let top = parsed.top_ids.first()?;
    parsed.inner[top.0]
        .1
        .segments
        .iter()
        .find_map(|seg| match seg {
            Segment::Local(local) => local.errors.iter().find_map(|e| match (&e.err, e.pos) {
                (ParseErrorInner::IO(io), None) => Some(io),
                _ => None,
            }),
            _ => None,
        })
}
