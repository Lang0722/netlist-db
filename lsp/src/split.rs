//! The command `netlist-lsp split`: a copy of a long file in parts, for an
//! editor that does not take the whole file (VS Code gives its extensions
//! no file of more than 50 MB).
//!
//! `big.sp` gives, beside it, the parts `big.split.001.sp`,
//! `big.split.002.sp`, ... and the file `big.split.sp`, which includes them
//! in their order. `big.sp` itself is only read. The engine plans the copy
//! by the parser's rules (`netlist_query::editor::Split`), so that it is the
//! same deck; here its files are written.
use netlist_query::editor::{Split, split_names};
use std::fs;
use std::io::{self, BufWriter, Write};
use std::path::{Path, PathBuf};

/// An amount of text. As a limit: the most that one part holds of the
/// original (the lines that the split writes itself are not counted).
pub use netlist_query::editor::SplitSize as Size;

/// A piece of the original that is longer than the limit and stays whole
#[derive(Debug, PartialEq, Eq)]
pub struct Long {
    /// The file of the copy that holds it
    pub file: String,
    /// Its first line in the original (from 1)
    pub line: usize,
    pub size: Size,
}

/// What [`split_file`] did
#[derive(Debug)]
pub struct Done {
    /// The file that includes the parts
    pub top: PathBuf,
    pub parts: usize,
    pub long: Vec<Long>,
}

/// The files of the folder `folder` that a split of the original `name`
/// wrote
fn old_copy(folder: &Path, name: &str) -> io::Result<Vec<PathBuf>> {
    let mut found = Vec::new();
    for entry in fs::read_dir(folder)? {
        let entry = entry?;
        if entry
            .file_name()
            .to_str()
            .is_some_and(|file| split_names(name, file))
        {
            found.push(entry.path());
        }
    }
    Ok(found)
}

/// Writes the copy of the file `path` in parts, beside it (so that a
/// relative `.include` of the file finds the same file from a part), and
/// leaves `path` as it is. A copy that is there is an error, unless
/// `replace`: then its files are removed first.
pub fn split_file(path: &Path, limit: Size, replace: bool) -> Result<Done, String> {
    let shown = path.display().to_string();
    let name = path
        .file_name()
        .and_then(|name| name.to_str())
        .ok_or_else(|| format!("{shown}: not the name of a file"))?;
    let folder = match path.parent() {
        Some(folder) if !folder.as_os_str().is_empty() => folder,
        _ => Path::new("."),
    };
    let text = fs::read(path).map_err(|error| format!("{shown}: {error}"))?;
    let split = Split::plan(&shown, name, &text, limit);
    if let Some(error) = split.error() {
        return Err(error);
    }
    let files: Vec<_> = split.files().collect();
    let top = folder.join(files[0].name);
    let in_folder = |error: io::Error| format!("{}: {error}", folder.display());
    let old = old_copy(folder, name).map_err(in_folder)?;
    if !old.is_empty() && !replace {
        return Err(format!(
            "{} is there already (`--replace` writes it again)",
            top.display()
        ));
    }
    for file in old {
        fs::remove_file(&file).map_err(|error| format!("{}: {error}", file.display()))?;
    }
    // the file that includes the parts is written when they are all there
    for file in files.iter().rev() {
        let to = folder.join(file.name);
        let written = fs::File::create(&to).and_then(|created| {
            let mut out = BufWriter::new(created);
            out.write_all(file.text)?;
            out.flush()
        });
        written.map_err(|error| format!("{}: {error}", to.display()))?;
    }
    let long = split
        .long_pieces()
        .iter()
        .map(|piece| Long {
            file: files[piece.file].name.to_owned(),
            line: piece.line,
            size: piece.size,
        })
        .collect();
    Ok(Done {
        top,
        parts: files.len() - 1,
        long,
    })
}

/// The limit of `netlist-lsp split` when no option gives one: 40 MiB, a
/// fifth below the most that VS Code gives to an extension, for the lines
/// that a user adds.
const DEFAULT_LIMIT: Size = Size {
    bytes: 40 << 20,
    lines: usize::MAX,
};

const USAGE: &str = "netlist-lsp split <file> [--bytes <n>] [--lines <n>] [--replace]";

/// The command `netlist-lsp split` with the arguments `args` after
/// `split`. Its output: the path of the file that includes the parts, on
/// one line, then what was done, for a person to read.
pub fn command(args: &[String]) -> Result<String, String> {
    let mut file = None;
    let mut limit = DEFAULT_LIMIT;
    let mut replace = false;
    let mut args = args.iter();
    while let Some(arg) = args.next() {
        let mut number = || {
            args.next()
                .and_then(|n| n.parse::<usize>().ok())
                .filter(|n| *n > 0)
                .ok_or_else(|| format!("{arg} needs a number above 0\n{USAGE}"))
        };
        match arg.as_str() {
            "--bytes" => limit.bytes = number()?,
            "--lines" => limit.lines = number()?,
            "--replace" => replace = true,
            _ if file.is_none() && !arg.starts_with("--") => file = Some(Path::new(arg)),
            _ => return Err(format!("{arg}: not understood\n{USAGE}")),
        }
    }
    let file = file.ok_or_else(|| USAGE.to_owned())?;
    let done = split_file(file, limit, replace)?;
    let name = |path: &Path| {
        path.file_name()
            .map_or_else(String::new, |n| n.to_string_lossy().into_owned())
    };
    let mut out = format!(
        "{}\n{} parts beside {}, which is not changed; {} includes them.\n",
        done.top.display(),
        done.parts,
        name(file),
        name(&done.top)
    );
    for long in &done.long {
        out.push_str(&format!(
            "{} is longer than the limit: line {} of {} starts {} bytes that cannot be split.\n",
            long.file,
            long.line,
            name(file),
            long.size.bytes
        ));
    }
    Ok(out)
}
