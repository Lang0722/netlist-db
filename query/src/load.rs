//! The load pipeline of [`Netlist::load`]: parse the deck, lower the
//! parser's builders into the model ([`crate::lower`]), keep the file
//! texts, attach the included DSPF files, analyse the hierarchy
//! ([`crate::hier`]), and attach the `.option sim_dspf` files.
//!
//! The order is fixed: [`crate::dspf::attach_included`] marks the
//! parasitic lines before [`crate::hier::analyze`] counts the devices (it
//! gets the definitions with an included DSPF in its [`LoadFacts`]), and
//! the diagnostics of the `.option sim_dspf` files come last (see
//! [`Netlist::diagnostics`]).

use crate::{
    LoadOptions, Netlist,
    api::{Level, LoadError},
    hier::{self, LoadFacts},
    lower::{self, Lowered},
    model::SourceFile,
};
use netlist_db::parser::parse_top_multi_with;
use netlist_db::{FileId, Files, ParseErrorInner, ParseOptions, Parsed, parse_tree::Segment};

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
    let (parsed, files) = parse(opts)?;
    if let Some(e) = top_io_error(&parsed) {
        return Err(LoadError::Io(format!("cannot read \"{shown}\": {e}")));
    }
    build(parsed, files, opts)
}

/// Builds the netlist from the parser's output for the deck of `opts`.
pub(crate) fn build(
    parsed: Parsed,
    files: Files,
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
    let Lowered {
        mut net,
        protected_regions,
    } = lower::lower(&parsed, &texts, &paths, opts)?;
    net.distinct_files = distinct_files(&parsed);
    net.files = source_files(&parsed, texts, paths);
    // the parasitics of included DSPF files are not devices
    let dspf_diags = crate::dspf::attach_included(&mut net);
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

/// The loaded files, by the parser's `ParsedId`: their paths, `.lib`
/// sections and texts.
fn source_files(parsed: &Parsed, texts: Vec<String>, paths: Vec<String>) -> Vec<SourceFile> {
    texts
        .into_iter()
        .zip(&parsed.inner)
        .zip(paths)
        .map(|((text, (id, _)), path)| SourceFile {
            path,
            section: match id {
                FileId::Section { section, .. } => Some(section.clone()),
                FileId::Include { .. } => None,
            },
            text,
        })
        .collect()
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

/// Runs the parser on a tokio current-thread runtime. Inside a runtime
/// (where `block_on` panics) it runs on a thread of its own.
fn parse(opts: &LoadOptions) -> Result<(Parsed, Files), LoadError> {
    let popts = ParseOptions {
        title_line: opts.title_line,
        lib_override: opts.lib_override.clone(),
        // the loader reports a `.prot` region, and reads none of it
        skip_prot: true,
        supply: None,
    };
    let file_id = FileId::Include {
        path: opts.path.clone(),
    };
    let run = move || {
        let rt = tokio::runtime::Builder::new_current_thread()
            .enable_all()
            .build()
            .map_err(|e| LoadError::Io(format!("cannot start the parser: {e}")))?;
        Ok(rt.block_on(parse_top_multi_with(std::iter::once(file_id), &popts)))
    };
    if tokio::runtime::Handle::try_current().is_ok() {
        std::thread::scope(|s| s.spawn(run).join())
            .unwrap_or_else(|panic| std::panic::resume_unwind(panic))
    } else {
        run()
    }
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
