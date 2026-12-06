//! The include lines of a netlist: where the file that an include line
//! names is found (also in the folders of `.option search`), and the start
//! of its parse. Reading and parsing a file, the text of a `.lib` section and
//! the limits on includes have their own modules.
mod lib_section;
mod limits;
mod read;

pub(super) use lib_section::LibFile;
pub use limits::{IncludeLimits, IncludeStep, MAX_INCLUDE_DEPTH};
pub(super) use read::read_include;

use super::levels::IncludeResult;
use super::manager::{Include, ParseManager};
use crate::{
    ast::ValueBuilder,
    parse_tree::{ASTBuilder, Segment},
    span::{FileStorage, ParsedId, Pos},
};
use alloc::sync::Arc;
use read::include;
use std::{
    collections::HashSet,
    path::{Path, PathBuf},
    sync::OnceLock,
};

/// Starts the parse of a file that `include` reads
fn spawn_include(manager: &Arc<ParseManager>, include_line: Include) {
    let manager_clone = manager.clone();
    manager.spawn_parse(async move {
        let Include {
            path,
            section,
            pos,
            res,
            ..
        } = include_line;
        include(manager_clone, path, section, pos, res).await;
    });
}

/// Starts the parse of the file that an include line in a file in `work_dir`
/// names: `file_name`, and its `.lib` section `section`, at `pos`. Gives the
/// cell of its result. A file that is not found waits for the folders of
/// `.option search` (see [`search_includes`]).
pub(super) fn start_include(
    manager: &Arc<ParseManager>,
    work_dir: &Path,
    file_name: &Path,
    section: Option<String>,
    pos: Option<Pos>,
) -> IncludeResult {
    // `lib_override` can choose another section
    let section = section.map(|section| manager.lib_section(file_name, section));
    let res = Arc::new(OnceLock::new());
    let include = Include {
        file_name: file_name.to_path_buf(),
        path: include_path(&manager.roots, work_dir, file_name),
        section,
        pos,
        res: res.clone(),
    };
    if include.path.exists() {
        spawn_include(manager, include);
    } else {
        manager.defer(include);
    }
    res
}

/// The path of an included file: in `work_dir`, the folder of the file that
/// includes it, else in the first of `roots` that has it, else in `work_dir`
/// (the error names that path). HSPICE looks in the folder of the file and then in
/// its working folder (decks `inc_nested_rel_cwd`, `cwd_probe`). Here the folders
/// of the top files stand first for that folder, so the result does not depend
/// on where this program runs. The name is read as written: as in HSPICE, a
/// `$name` in it is not an environment variable and `~` is not the home folder
/// (decks `pf_dollar_dir`, `pf_env_unset`, `pf_installdir`, `pf_tilde` of
/// `scripts/hspice_kit/path_forms`).
fn include_path(roots: &[PathBuf], work_dir: &Path, file_name: &Path) -> PathBuf {
    let path = path_in(work_dir, file_name);
    if path.exists() || file_name.is_absolute() {
        return path;
    }
    roots
        .iter()
        .map(|root| path_in(root, file_name))
        .find(|p| p.exists())
        .unwrap_or(path)
}

/// The folders of the `.option search` items of the files parsed so far, from
/// the files `tops` down, in the order of the deck. HSPICE takes them in that
/// order, the first one that has the file wins, and an item counts in any
/// file and in a subckt. They do not depend on the order in which the
/// files were read, because this list is made after the parse of all of them.
fn search_folders(storage: &FileStorage<ASTBuilder>, tops: &[ParsedId]) -> Vec<PathBuf> {
    let mut folders = Vec::new();
    let mut seen = HashSet::new();
    let of = |id: &ParsedId| {
        (
            storage.parsed[id.0].1.segments.iter(),
            storage.file[id.0].as_str(),
        )
    };
    let mut stack: Vec<_> = tops.iter().rev().map(of).collect();
    seen.extend(tops.iter().map(|id| id.0));
    while let Some((segments, text)) = stack.last_mut() {
        let text: &str = text;
        let Some(segment) = segments.next() else {
            stack.pop();
            continue;
        };
        match segment {
            Segment::Local(local) => {
                for (k, v) in &local.option {
                    if text[k].eq_ignore_ascii_case("search")
                        && let Some(ValueBuilder::Expr(folder)) = v
                    {
                        folders.push(PathBuf::from(&text[folder]));
                    }
                }
                for subckt in local.subckt.iter().rev() {
                    stack.push((subckt.ast.segments.iter(), text));
                }
            }
            Segment::Include { res, .. } => {
                if let Some(Ok(id)) = res.get()
                    && seen.insert(id.0)
                {
                    stack.push(of(id));
                }
            }
            Segment::Alter { .. } | Segment::Cond { .. } => {}
        }
    }
    folders
}

/// Reads the includes that were not found from the folders of [`include_path`],
/// in the folders of `.option search`. A file so found can set more of them, and
/// have such includes of its own. The others read as written, which gives their
/// errors.
pub(super) async fn search_includes(manager: &Arc<ParseManager>, tops: &[ParsedId]) {
    loop {
        let waiting = manager.take_deferred();
        if waiting.is_empty() {
            return;
        }
        let folders = search_folders(&*manager.file_storage.lock().await, tops);
        let guard = manager.task_guard();
        let done_rx = manager.rearm();
        let mut found = false;
        let mut others = Vec::new();
        for mut include in waiting {
            let path = folders.iter().find_map(|folder| {
                let in_root = |root: &PathBuf| path_in(&root.join(folder), &include.file_name);
                manager.roots.iter().map(in_root).find(|p| p.exists())
            });
            if let Some(path) = path {
                include.path = path;
                found = true;
                spawn_include(manager, include);
            } else {
                others.push(include);
            }
        }
        for include in others {
            if found {
                manager.defer(include);
            } else {
                spawn_include(manager, include);
            }
        }
        drop(guard);
        manager.wait(done_rx).await;
    }
}

/// The path of the file `file_name` in `work_dir`. A Windows path
/// (`.\\models\\nmos.sp`) that is not found as written is also tried with `/`.
fn path_in(work_dir: &Path, file_name: &Path) -> PathBuf {
    let join = |name: &Path| {
        if name.is_absolute() {
            name.to_path_buf()
        } else {
            work_dir.join(name)
        }
    };
    let path = join(file_name);
    if let Some(name) = file_name.to_str()
        && name.contains('\\')
        && !path.exists()
    {
        let unix = join(Path::new(&name.replace('\\', "/")));
        if unix.exists() {
            return unix;
        }
    }
    path
}
