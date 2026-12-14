//! A copy of a long file in parts, for an editor that does not take the
//! whole file (VS Code gives its extensions no file of more than 50 MB).
//!
//! `big.sp` gives, beside it, the parts `big.split.001.sp`,
//! `big.split.002.sp`, ... and the file `big.split.sp`, which includes them
//! in their order. `big.sp` itself is only read.
//!
//! The copy is the same deck: with each `.include` line of the copy
//! replaced by its file, it is the text of the original, byte for byte
//! (plus the comment lines that say what the files are). So a part ends
//! only where an `.include` line can stand for what follows:
//!
//! - between two statements, never before a `+` line or inside lines that a
//!   `\` joins; the comment lines before a statement stay with it;
//! - outside of the blocks. A `.subckt` that is too long for one part
//!   keeps its first and its last statement in `big.split.sp`, with
//!   `.include` lines between them for the parts of what is inside. So
//!   does every `.lib` section, also a short one: a `.lib` call looks for
//!   the section in the file that it names. Another block (`.if`,
//!   `.data`, `.prot`) stays whole, also when it is too long:
//!   [`Done::long`] names it.
//!
//! Line 1 (the title line of a deck) stays line 1 of `big.split.sp`,
//! and so do the lines from the first `.alter` or `.end` on, at its end.
//! A part holds only lines of the original, after one comment line.
//!
//! The lines are read as [`crate::fold`] reads them, not parsed.
use crate::fold::{Line, classify};
use std::fs;
use std::io::{self, BufWriter, Write};
use std::ops::Add;
use std::path::{Path, PathBuf};

/// An amount of text. As a limit: the most that one part holds of the
/// original (the lines that the split writes itself are not counted).
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct Size {
    pub bytes: usize,
    pub lines: usize,
}

impl Size {
    fn between(start: Place, end: Place) -> Self {
        Self {
            bytes: end.byte - start.byte,
            lines: end.line - start.line,
        }
    }

    fn within(self, limit: Size) -> bool {
        self.bytes <= limit.bytes && self.lines <= limit.lines
    }
}

impl Add for Size {
    type Output = Size;
    fn add(self, other: Size) -> Size {
        Size {
            bytes: self.bytes + other.bytes,
            lines: self.lines + other.lines,
        }
    }
}

/// The start of a line of the text: its byte and its number (from 0)
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
struct Place {
    byte: usize,
    line: usize,
}

const START: Place = Place { byte: 0, line: 0 };

/// A block of statements. [`crate::fold`] has its own list of them: for
/// the folds, `.else` closes a block and opens the next one, and `.alter`
/// opens one; here an `.if` is one block to its `.endif`.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Block {
    Subckt,
    Lib,
    If,
    Data,
    Prot,
}

impl Block {
    /// The block that a line of `class` opens
    fn opened_by(class: &Line) -> Option<Self> {
        let Line::Command(command, one_word) = class else {
            return None;
        };
        match command.as_str() {
            "subckt" | "macro" => Some(Self::Subckt),
            // (`.lib tt`; `.lib 'file' tt` reads a file)
            "lib" if *one_word => Some(Self::Lib),
            "if" => Some(Self::If),
            "data" => Some(Self::Data),
            "protect" => Some(Self::Prot),
            _ => None,
        }
    }

    /// The block that a line of `class` closes
    fn closed_by(class: &Line) -> Option<Self> {
        let Line::Command(command, _) = class else {
            return None;
        };
        match command.as_str() {
            "ends" | "eom" => Some(Self::Subckt),
            "endl" => Some(Self::Lib),
            "endif" => Some(Self::If),
            "enddata" => Some(Self::Data),
            "unprot" => Some(Self::Prot),
            _ => None,
        }
    }

    /// Its lines are not statements (numbers, encrypted text): only the
    /// line that closes it is looked for.
    fn is_raw(self) -> bool {
        matches!(self, Self::Data | Self::Prot)
    }

    /// `.include` lines can stand for the statements inside it
    fn takes_includes(self) -> bool {
        matches!(self, Self::Subckt | Self::Lib)
    }
}

/// A piece of the text that stays in one file, unless it is a block with
/// an [`Inside`]: a statement with the comment lines before it and its
/// `+` lines, or a block from those of its first statement to those of
/// its last one.
#[derive(Debug)]
struct Unit {
    start: Place,
    end: Place,
    inside: Option<Inside>,
}

impl Unit {
    fn size(&self) -> Size {
        Size::between(self.start, self.end)
    }
}

/// What a `.subckt` or a `.lib` section holds between its first statement
/// and the one that closes it
#[derive(Debug)]
struct Inside {
    start: Place,
    end: Place,
    units: Vec<Unit>,
    /// A `.lib` section: its first and last statement stay in the file
    /// that includes the parts, also when it is short
    is_section: bool,
}

/// A text as the split sees it: line 1, the units, and the lines from the
/// first `.alter` or `.end` on (from `tail`).
#[derive(Debug)]
struct Scanned {
    units: Vec<Unit>,
    tail: Place,
    end: Place,
}

impl Scanned {
    /// Where the first unit starts: line 1 is before it.
    fn head(&self) -> Place {
        self.units.first().map_or(self.tail, |unit| unit.start)
    }
}

/// A block that is open while the lines are read (`kind` is `None` for
/// the text itself, around all the blocks)
struct Open {
    kind: Option<Block>,
    start: Place,
    /// Where its second statement starts (the first one opens it)
    inside: Option<Place>,
    units: Vec<Unit>,
}

impl Open {
    fn new(kind: Option<Block>, start: Place) -> Self {
        Self {
            kind,
            start,
            inside: None,
            units: Vec::new(),
        }
    }

    /// A statement starts at `at` in this block: the unit before it ends
    /// there.
    fn statement(&mut self, at: Place) {
        self.inside.get_or_insert(at);
        if let Some(unit) = self.units.last_mut() {
            unit.end = at;
        }
    }

    /// A unit that starts at `start` and stays whole; the next statement
    /// gives its end.
    fn unit(&mut self, start: Place) {
        self.units.push(Unit {
            start,
            end: start,
            inside: None,
        });
    }

    /// The statement at `last` closes the block: the unit that the block
    /// is, with what it holds when `.include` lines can stand for that.
    fn close(mut self, last: Place) -> Unit {
        self.statement(last);
        let takes_includes = self.kind.is_some_and(Block::takes_includes);
        let inside = takes_includes.then(|| Inside {
            start: self.inside.unwrap_or(last),
            end: last,
            units: self.units,
            is_section: self.kind == Some(Block::Lib),
        });
        Unit {
            start: self.start,
            end: self.start,
            inside,
        }
    }
}

/// The blocks that are still open inside `open[at]` end with it. What
/// they hold stays whole: it is one unit of `open[at]`.
fn keep_whole_inside(open: &mut Vec<Open>, at: usize) {
    if let Some(unclosed) = open.get(at + 1).map(|block| block.start) {
        open.truncate(at + 1);
        open[at].unit(unclosed);
    }
}

/// True when the parser joins the next line to `line`: it ends with `\`.
/// (A `\` at the end of a `$` comment joins nothing; it is taken as a
/// join here, which only keeps two statements in one part.)
fn ends_with_backslash(line: &[u8]) -> bool {
    line.trim_ascii_end().last() == Some(&b'\\')
}

fn scan(text: &[u8]) -> Scanned {
    // the blocks that are open, the outermost first
    let mut open = vec![Open::new(None, START)];
    // the first of the comment and blank lines before the next statement
    let mut comments: Option<Place> = None;
    let mut joined = false;
    let mut next = START;
    let mut tail = None;
    for line in text.split_inclusive(|byte| *byte == b'\n') {
        let here = next;
        next = Place {
            byte: here.byte + line.len(),
            line: here.line + 1,
        };
        let class = classify(&String::from_utf8_lossy(line));
        let continued = joined;
        // (a comment line joins nothing, unless it is itself joined)
        joined = ends_with_backslash(line) && (continued || !matches!(class, Line::Comment));
        let opens = Block::opened_by(&class);
        let closes = Block::closed_by(&class);
        let innermost_kind = open.last().and_then(|block| block.kind);
        let in_raw = innermost_kind.is_some_and(Block::is_raw) && closes != innermost_kind;
        // line 1 is no statement of the deck, unless it opens a block (a
        // library that starts with `.subckt`)
        let is_title = here == START && opens.is_none();
        if continued || in_raw || is_title {
            continue;
        }
        match class {
            Line::Blank | Line::Comment => {
                comments.get_or_insert(here);
                continue;
            }
            // (the comment lines before a `+` line are inside the
            // statement, not before the next one)
            Line::Continuation => {
                comments = None;
                continue;
            }
            Line::Command(..) | Line::Other => {}
        }
        // a statement starts, with the comment lines before it
        let start = comments.take().unwrap_or(here);
        let at_top = open.len() == 1;
        if at_top && matches!(&class, Line::Command(c, _) if c == "alter" || c == "end") {
            tail = Some(start);
            break;
        }
        // the block that the line closes: the innermost one of its kind
        let closed = closes.and_then(|kind| open.iter().rposition(|o| o.kind == Some(kind)));
        if let Some(at) = closed {
            keep_whole_inside(&mut open, at);
            let block = open.pop().expect("the block that the line closes");
            let around = open.last_mut().expect("the text itself");
            around.units.push(block.close(start));
            continue;
        }
        let innermost = open.last_mut().expect("the text itself");
        innermost.statement(start);
        match opens {
            Some(kind) => open.push(Open::new(Some(kind), start)),
            None => innermost.unit(start),
        }
    }
    let end = Place {
        byte: text.len(),
        line: next.line,
    };
    let tail = tail.unwrap_or(end);
    // a block that the text leaves open ends with the text
    keep_whole_inside(&mut open, 0);
    let mut top = open.pop().expect("the text itself");
    top.statement(tail);
    Scanned {
        units: top.units,
        tail,
        end,
    }
}

/// What a file of the copy holds, in its order
#[derive(Debug)]
enum Piece {
    /// These bytes of the original
    Copy(Place, Place),
    /// Lines that the split writes
    Text(String),
}

/// A file of the copy
#[derive(Debug)]
struct CopyFile {
    name: String,
    pieces: Vec<Piece>,
    /// How much of the original it holds
    size: Size,
}

impl CopyFile {
    fn new(name: String) -> Self {
        Self {
            name,
            pieces: Vec::new(),
            size: Size::default(),
        }
    }

    fn add(&mut self, piece: Piece) {
        if let Piece::Copy(start, end) = piece {
            self.size = self.size + Size::between(start, end);
        }
        self.pieces.push(piece);
    }

    /// Writes the file, of the copy of `text`, to `out`.
    fn write(&self, text: &[u8], out: &mut impl Write) -> io::Result<()> {
        for piece in &self.pieces {
            match piece {
                Piece::Copy(start, end) => out.write_all(&text[start.byte..end.byte])?,
                Piece::Text(lines) => out.write_all(lines.as_bytes())?,
            }
        }
        Ok(())
    }
}

/// A piece of the original that is longer than the limit and stays whole
#[derive(Debug, PartialEq, Eq)]
pub struct Long {
    /// The file of the copy that holds it
    pub file: String,
    /// Its first line in the original (from 1)
    pub line: usize,
    pub size: Size,
}

/// The names of the files of the copy of one file
#[derive(Debug, Clone)]
struct Names {
    /// The name of the original
    original: String,
    /// The name without its extension, and the extension with its dot
    stem: String,
    extension: String,
}

impl Names {
    fn of(original: &str) -> Self {
        let (stem, extension) = match original.rfind('.') {
            Some(dot) if dot > 0 => original.split_at(dot),
            _ => (original, ""),
        };
        Self {
            original: original.to_owned(),
            stem: stem.to_owned(),
            extension: extension.to_owned(),
        }
    }

    /// The file that includes the parts
    fn top(&self) -> String {
        format!("{}.split{}", self.stem, self.extension)
    }

    fn part(&self, number: usize) -> String {
        format!("{}.split.{number:03}{}", self.stem, self.extension)
    }

    /// True for the name of a file that a split of the original writes
    fn is_of_the_copy(&self, name: &str) -> bool {
        let number = name
            .strip_prefix(&format!("{}.split.", self.stem))
            .and_then(|rest| rest.strip_suffix(&self.extension));
        name == self.top()
            || number.is_some_and(|n| !n.is_empty() && n.bytes().all(|b| b.is_ascii_digit()))
    }
}

/// The copy of a text in parts: what each of its files holds
#[derive(Debug)]
struct Plan {
    /// The file that includes the parts (at [`TOP`]), then the parts in
    /// the order of the text
    files: Vec<CopyFile>,
    /// What is longer than the limit and could not be split
    long: Vec<Long>,
}

/// Where [`Plan::files`] has the file that includes the parts
const TOP: usize = 0;

impl Plan {
    fn parts(&self) -> usize {
        self.files.len() - 1
    }
}

struct Planner<'a> {
    names: &'a Names,
    limit: Size,
    plan: Plan,
}

impl Planner<'_> {
    /// A new part: its place in the files, and the line that includes it
    fn part(&mut self) -> (usize, Piece) {
        let number = self.plan.files.len();
        let name = self.names.part(number);
        let first_line = format!(
            "* {name}: a part of {}, which {} includes with the other parts\n",
            self.names.original,
            self.names.top()
        );
        let include = Piece::Text(format!(".include '{name}'\n"));
        let mut part = CopyFile::new(name);
        part.add(Piece::Text(first_line));
        self.plan.files.push(part);
        (number, include)
    }

    /// Notes what starts at `start`, of the size `size`, in the file
    /// `file`, when it is longer than the limit.
    fn long(&mut self, file: usize, start: Place, size: Size) {
        if !size.within(self.limit) {
            self.plan.long.push(Long {
                file: self.plan.files[file].name.clone(),
                line: start.line + 1,
                size,
            });
        }
    }

    /// Puts `units`, which follow one another in the text, into new
    /// parts, and gives what stands for them in the file that includes
    /// the parts: the `.include` lines, and of a block that is split its
    /// first and its last statement, around what stands for its inside.
    fn stand_in(&mut self, units: &[Unit]) -> Vec<Piece> {
        let mut pieces = Vec::new();
        // the part that takes the next unit, while it has room
        let mut filling: Option<usize> = None;
        for unit in units {
            let is_long = !unit.size().within(self.limit);
            if let Some(inside) = unit.inside.as_ref().filter(|i| is_long || i.is_section) {
                let first = Size::between(unit.start, inside.start);
                let last = Size::between(inside.end, unit.end);
                self.long(TOP, unit.start, first + last);
                pieces.push(Piece::Copy(unit.start, inside.start));
                pieces.extend(self.stand_in(&inside.units));
                pieces.push(Piece::Copy(inside.end, unit.end));
                filling = None;
                continue;
            }
            let has_room =
                |part: &usize| (self.plan.files[*part].size + unit.size()).within(self.limit);
            let part = filling.filter(has_room).unwrap_or_else(|| {
                let (part, include) = self.part();
                pieces.push(include);
                part
            });
            self.long(part, unit.start, unit.size());
            self.plan.files[part].add(Piece::Copy(unit.start, unit.end));
            filling = Some(part);
        }
        pieces
    }
}

/// The copy of `text` in parts that hold at most `limit` of it each.
fn plan(text: &[u8], names: &Names, limit: Size) -> Plan {
    let scanned = scan(text);
    let mut planner = Planner {
        names,
        limit,
        plan: Plan {
            files: vec![CopyFile::new(names.top())],
            long: Vec::new(),
        },
    };
    let pieces = planner.stand_in(&scanned.units);
    planner.long(TOP, scanned.tail, Size::between(scanned.tail, scanned.end));
    let head = scanned.head();
    // (line 1 has no end when it is the whole text: the note starts a line)
    let ends_its_line = text[..head.byte].last().is_none_or(|byte| *byte == b'\n');
    let note = format!(
        "{}* {}: {} in {} parts that an editor takes (`netlist-lsp split`).\n\
         * The parts are read in this order.\n",
        if ends_its_line { "" } else { "\n" },
        names.top(),
        names.original,
        planner.plan.parts()
    );
    let top = &mut planner.plan.files[TOP];
    top.add(Piece::Copy(START, head));
    top.add(Piece::Text(note));
    for piece in pieces {
        top.add(piece);
    }
    top.add(Piece::Copy(scanned.tail, scanned.end));
    planner.plan
}

/// What [`split_file`] did
#[derive(Debug)]
pub struct Done {
    /// The file that includes the parts
    pub top: PathBuf,
    pub parts: usize,
    pub long: Vec<Long>,
}

/// The files of the folder `folder` that a split of the original of
/// `names` wrote
fn old_copy(folder: &Path, names: &Names) -> io::Result<Vec<PathBuf>> {
    let mut found = Vec::new();
    for entry in fs::read_dir(folder)? {
        let entry = entry?;
        if entry
            .file_name()
            .to_str()
            .is_some_and(|name| names.is_of_the_copy(name))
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
    let shown = path.display();
    let name = path
        .file_name()
        .and_then(|name| name.to_str())
        .ok_or_else(|| format!("{shown}: not the name of a file"))?;
    let folder = match path.parent() {
        Some(folder) if !folder.as_os_str().is_empty() => folder,
        _ => Path::new("."),
    };
    let text = fs::read(path).map_err(|error| format!("{shown}: {error}"))?;
    let whole = Size {
        bytes: text.len(),
        lines: text.split_inclusive(|byte| *byte == b'\n').count(),
    };
    if whole.within(limit) {
        return Err(format!(
            "{shown} is within the limit ({} bytes, {} lines): there is nothing to split",
            whole.bytes, whole.lines
        ));
    }
    let names = Names::of(name);
    let in_folder = |error: io::Error| format!("{}: {error}", folder.display());
    let old = old_copy(folder, &names).map_err(in_folder)?;
    if !old.is_empty() && !replace {
        return Err(format!(
            "{} is there already (`--replace` writes it again)",
            folder.join(names.top()).display()
        ));
    }
    for file in old {
        fs::remove_file(&file).map_err(|error| format!("{}: {error}", file.display()))?;
    }
    let plan = plan(&text, &names, limit);
    // the file that includes the parts is written when they are all there
    for file in plan.files.iter().rev() {
        let to = folder.join(&file.name);
        let written = fs::File::create(&to).and_then(|created| {
            let mut out = BufWriter::new(created);
            file.write(&text, &mut out)?;
            out.flush()
        });
        written.map_err(|error| format!("{}: {error}", to.display()))?;
    }
    Ok(Done {
        top: folder.join(names.top()),
        parts: plan.parts(),
        long: plan.long,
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

#[cfg(test)]
mod tests {
    use super::*;
    use std::collections::BTreeMap;

    /// The files of a copy: the name of each, and its text
    type Files = BTreeMap<String, String>;

    fn lines(lines: usize) -> Size {
        Size {
            bytes: usize::MAX,
            lines,
        }
    }

    /// The copy of `text`, as `big.sp`, and what stays whole in it
    fn copy(text: &str, limit: Size) -> (Files, Vec<Long>) {
        let plan = plan(text.as_bytes(), &Names::of("big.sp"), limit);
        let files = plan
            .files
            .iter()
            .map(|file| {
                let mut out = Vec::new();
                file.write(text.as_bytes(), &mut out).unwrap();
                (file.name.clone(), String::from_utf8(out).unwrap())
            })
            .collect();
        (files, plan.long)
    }

    /// The file `name` with each `.include` line that the split wrote
    /// replaced by its file, and without the comment lines of the split
    fn joined(files: &Files, name: &str) -> String {
        let mut out = String::new();
        for line in files[name].split_inclusive('\n') {
            let included = line
                .strip_prefix(".include 'big.split.")
                .and_then(|rest| rest.strip_suffix("'\n"));
            if let Some(rest) = included {
                out.push_str(&joined(files, &format!("big.split.{rest}")));
            } else if !line.starts_with("* big.split.")
                && line != "* The parts are read in this order.\n"
            {
                out.push_str(line);
            }
        }
        out
    }

    const DECK: &str = "\
a title
* about r1
r1 a b 1
+ tc1=0
.subckt inv a y
* the devices
m1 y a 0 0 nch
+ w=1u
* a note inside the statement
+ l=1u
m2 y a 1 1 pch
.subckt deep p
r1 p 0 1
.ends
x1 a deep
.ends inv
.lib tt
.param p=1
.param q=2
.param r=3
.endl
.if (p)
r2 a b 2
.else
r2 a b 3
.endif
.data d a b
1 2
3 4
.enddata
r3 a b path\\
to
r4 a b 4
.alter
r4 a b 5
.end
";

    #[test]
    fn the_copy_is_the_text_with_includes() {
        let windows = DECK.replace('\n', "\r\n");
        for count in 1..40 {
            for text in [DECK, &windows] {
                let (files, _) = copy(text, lines(count));
                assert_eq!(joined(&files, "big.split.sp"), text, "{count} lines");
            }
        }
    }

    #[test]
    fn each_byte_of_the_text_is_in_one_file() {
        // (also bytes that are not UTF-8, and a last line that does not end)
        let mut text = DECK.as_bytes().to_vec();
        text[2] = 0xe9;
        text.extend(b"* caf\xe9\nr9 a b 1");
        for count in 1..40 {
            let plan = plan(&text, &Names::of("big.sp"), lines(count));
            let held: usize = plan.files.iter().map(|file| file.size.bytes).sum();
            assert_eq!(held, text.len(), "{count} lines");
            let mut top = Vec::new();
            plan.files[TOP].write(&text, &mut top).unwrap();
            assert!(top.starts_with(b"a \xe9itle\n* big.split.sp: "));
        }
    }

    #[test]
    fn a_part_holds_at_most_the_limit() {
        let limit = lines(4);
        let plan = plan(DECK.as_bytes(), &Names::of("big.sp"), limit);
        let long: Vec<&str> = plan.long.iter().map(|l| l.file.as_str()).collect();
        for file in &plan.files[TOP + 1..] {
            assert!(
                file.size.within(limit) || long.contains(&file.name.as_str()),
                "{file:?}"
            );
        }
    }

    #[test]
    fn a_statement_stays_in_one_part() {
        // each part starts with its comment line; then a statement starts
        let (files, _) = copy(DECK, lines(1));
        for (name, text) in files.iter().filter(|(name, _)| *name != "big.split.sp") {
            let second = text.lines().nth(1).unwrap_or("");
            assert!(!second.starts_with('+') && second != "to", "{name}: {text}");
        }
        // `r1` with its comment and its `+` line, `r3` with its joined line
        let a_file_ends_with = |end: &str| files.values().any(|text| text.ends_with(end));
        assert!(a_file_ends_with("\n* about r1\nr1 a b 1\n+ tc1=0\n"));
        assert!(a_file_ends_with("\nr3 a b path\\\nto\n"));
    }

    #[test]
    fn the_top_file_holds_what_is_around_the_parts() {
        // the subckt `inv` has 11 lines: it is split; `deep` inside it is
        // short
        let (files, long) = copy(DECK, lines(6));
        let top = "\
a title
* big.split.sp: big.sp in 7 parts that an editor takes (`netlist-lsp split`).
* The parts are read in this order.
.include 'big.split.001.sp'
.subckt inv a y
.include 'big.split.002.sp'
.include 'big.split.003.sp'
.ends inv
.lib tt
.include 'big.split.004.sp'
.endl
.include 'big.split.005.sp'
.include 'big.split.006.sp'
.include 'big.split.007.sp'
.alter
r4 a b 5
.end
";
        assert_eq!(files["big.split.sp"], top);
        let third = "\
* big.split.003.sp: a part of big.sp, which big.split.sp includes with the other parts
.subckt deep p
r1 p 0 1
.ends
x1 a deep
";
        assert_eq!(files["big.split.003.sp"], third);
        assert_eq!(long, []);
    }

    #[test]
    fn a_section_stays_in_the_top_file_also_when_it_is_short() {
        // (a `.lib` call looks for the section in the file that it names)
        let (files, _) = copy(DECK, lines(100));
        let top = &files["big.split.sp"];
        assert!(
            top.contains("\n.lib tt\n.include 'big.split.002.sp'\n.endl\n"),
            "{top}"
        );
        assert!(!top.contains(".subckt"), "{top}");
    }

    #[test]
    fn what_cannot_be_split_stays_whole() {
        let (files, long) = copy(DECK, lines(3));
        // the statement `m1` with its comments (5 lines), the `.if` block
        // (5 lines) and the `.data` block (4 lines)
        let whole: Vec<(usize, usize)> = long.iter().map(|l| (l.line, l.size.lines)).collect();
        assert_eq!(whole, [(6, 5), (22, 5), (27, 4)]);
        let data = &files[&long[2].file];
        assert!(
            data.ends_with("sp includes with the other parts\n.data d a b\n1 2\n3 4\n.enddata\n"),
            "{data}"
        );
    }

    #[test]
    fn a_block_that_is_not_closed_stays_whole() {
        let text = "\
t
.subckt a p
r1 p 0 1
r2 p 0 1
.if (x)
r3 p 0 1
r6 p 0 1
.ends
r4 a b 1
.subckt b p
r5 p 0 1
r7 p 0 1
";
        let (files, long) = copy(text, lines(2));
        assert_eq!(joined(&files, "big.split.sp"), text);
        // `.subckt a` is closed and split; its `.if` and `.subckt b` are
        // whole
        let whole: Vec<(usize, usize)> = long.iter().map(|l| (l.line, l.size.lines)).collect();
        assert_eq!(whole, [(5, 3), (10, 3)]);
        let the_if = "\n.if (x)\nr3 p 0 1\nr6 p 0 1\n";
        assert!(files.values().any(|text| text.ends_with(the_if)));
    }

    #[test]
    fn a_library_keeps_its_first_line_in_a_part() {
        let text = ".subckt a p\nr1 p 0 1\n.ends\n.subckt b p\nr1 p 0 1\n.ends\n";
        let (files, _) = copy(text, lines(3));
        let (top, first) = (&files["big.split.sp"], &files["big.split.001.sp"]);
        assert!(top.starts_with("* big.split.sp: "), "{top}");
        assert!(
            first.ends_with("\n.subckt a p\nr1 p 0 1\n.ends\n"),
            "{first}"
        );
        assert_eq!(joined(&files, "big.split.sp"), text);
    }

    #[test]
    fn the_names_of_the_copy() {
        let names = Names::of("big.sp");
        assert_eq!(
            (names.top(), names.part(7)),
            ("big.split.sp".into(), "big.split.007.sp".into())
        );
        assert!(names.is_of_the_copy("big.split.sp") && names.is_of_the_copy("big.split.1234.sp"));
        assert!(!names.is_of_the_copy("big.sp") && !names.is_of_the_copy("big.split.old.sp"));
        let plain = Names::of("netlist");
        assert_eq!(
            (plain.top(), plain.part(1)),
            ("netlist.split".into(), "netlist.split.001".into())
        );
    }
}
