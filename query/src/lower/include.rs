//! The walk into included files: which files are being read (an include
//! cycle), the include limits, the first visit of a file (its diagnostics
//! are reported once), and each read of a file with the include line that
//! made it, which names the lines of a statement read twice.

use super::Lower;
use crate::{
    api::Level,
    model::{DefId, LocIdx},
    show::file_line,
};
use netlist_db::{
    FileId, ParseError, ParsedId, Pos,
    parser::{IncludeLimits, IncludeStep},
};
use std::sync::OnceLock;

/// One read of an included file.
#[derive(Debug, Clone, Copy)]
struct Site {
    /// The include line.
    line: LocIdx,
    /// The read that holds that line; `None`: the top file.
    outer: Option<u32>,
}

/// The state of the walk into included files.
pub(super) struct IncludeWalk {
    /// By `ParsedId`: the file was visited. The diagnostics of a file
    /// included twice are reported on its first visit only.
    reported: Vec<bool>,
    /// The files being lowered, the top file first: a file that includes
    /// one of them again is an include cycle.
    reading: Vec<usize>,
    limits: IncludeLimits,
    /// Each read of an included file.
    sites: Vec<Site>,
    /// The read (in `sites`) of the file being lowered; `None` in the top
    /// file.
    site: Option<u32>,
    /// By `DefId`: the read (in `sites`) that gave the definition.
    def_site: Vec<Option<u32>>,
}

impl IncludeWalk {
    /// The walk of `n_files` files of `total_len` bytes in all.
    pub(super) fn new(n_files: usize, total_len: usize) -> Self {
        IncludeWalk {
            reported: vec![false; n_files],
            reading: Vec::new(),
            limits: IncludeLimits::new(total_len),
            sites: Vec::new(),
            site: None,
            def_site: Vec::new(),
        }
    }

    /// Starts the walk in the top file `top`.
    pub(super) fn enter_top(&mut self, top: usize) {
        self.reported[top] = true;
        self.reading.push(top);
    }

    /// Ends the walk of the file being read.
    pub(super) fn leave_top(&mut self) {
        self.reading.pop();
    }

    /// The read of the file being lowered (`None`: the top file).
    pub(super) fn site(&self) -> Option<u32> {
        self.site
    }

    /// Records that the next definition comes from the read being lowered.
    pub(super) fn add_def(&mut self) {
        self.def_site.push(self.site);
    }

    /// The read that gave definition `def`.
    pub(super) fn def_site(&self, def: DefId) -> Option<u32> {
        self.def_site[def.idx()]
    }

    /// When the statements at `a` and `b` are one line read twice (by the
    /// reads `a_site` and `b_site` of their file): the include lines that
    /// read the file, in words (`paths`: the file paths). Each read has a
    /// chain of include lines from the top file; only the lines where the
    /// two chains differ are named (`a.sp` included twice from `main.sp`,
    /// and `sub.sp` from `a.sp`: "through the include line at main.sp:2 and
    /// again through the include line at main.sp:3"), so no line is named
    /// twice.
    pub(super) fn read_twice(
        &self,
        paths: &[String],
        a: LocIdx,
        b: LocIdx,
        a_site: Option<u32>,
        b_site: Option<u32>,
    ) -> Option<String> {
        if a != b {
            return None;
        }
        // the reads from the top file in
        let chain = |mut site: Option<u32>| {
            let mut reads = Vec::new();
            while let Some(k) = site {
                reads.push(k);
                site = self.sites[k as usize].outer;
            }
            reads.reverse();
            reads
        };
        let (ca, cb) = (chain(a_site), chain(b_site));
        // where the chains part (neither is a prefix of the other: a file
        // that includes itself is an include cycle, which is not followed)
        let k = ca.iter().zip(&cb).position(|(x, y)| x != y)?;
        let lines = |c: &[u32]| -> Vec<LocIdx> {
            c[k..]
                .iter()
                .map(|&r| self.sites[r as usize].line)
                .collect()
        };
        let (la, lb) = (lines(&ca), lines(&cb));
        // the lines of `own` that `other` does not have, in words
        let named = |own: &[LocIdx], other: &[LocIdx]| {
            let mut only: Vec<String> = own
                .iter()
                .filter(|l| !other.contains(l))
                .map(|&l| loc_str(paths, l))
                .collect();
            if only.is_empty() {
                // not expected: two reads part at two include lines of one
                // read of a file
                only.push(loc_str(paths, own[0]));
            }
            match only.split_last() {
                Some((last, [])) => format!("the include line at {last}"),
                Some((last, rest)) => {
                    format!("the include lines at {} and {last}", rest.join(", "))
                }
                None => unreachable!("one line at least"),
            }
        };
        Some(format!(
            "\"{}\" is read twice: through {} and again through {} (HSPICE reads a file again at each `.include` or `.lib` call)",
            paths[a.file as usize],
            named(&la, &lb),
            named(&lb, &la)
        ))
    }
}

/// `path:line` of `loc` (`paths`: the file paths).
pub(super) fn loc_str(paths: &[String], loc: LocIdx) -> String {
    file_line(&paths[loc.file as usize], loc.line)
}

impl<'p> Lower<'p> {
    /// Follows the include `res` at `pos` of file `pid` into `def`.
    /// `depth` is the number of `.subckt` bodies around it; `report` is
    /// false on a later visit of file `pid`.
    pub(super) fn include(
        &mut self,
        res: &OnceLock<Result<ParsedId, ParseError>>,
        pos: Option<Pos>,
        pid: usize,
        def: DefId,
        depth: usize,
        report: bool,
    ) {
        match res.get() {
            // The parser reads a file once, so it does not see an include
            // cycle: this walk, in document order, finds it (the same one
            // in every run) and does not follow it.
            Some(Ok(id)) if self.includes.reading.contains(&id.0) => {
                if report {
                    self.include_cycle(pid, id.0, pos);
                }
            }
            Some(Ok(id)) if !self.include_in_limits(id.0, pid, pos) => {}
            Some(Ok(id)) => self.read_included(id.0, pid, pos, def, depth),
            Some(Err(e)) => {
                if report {
                    self.parse_error(e, pid);
                }
            }
            None => debug_assert!(false, "an include that the parser did not finish"),
        }
    }

    /// Lowers the included file `id` into `def`: its include line is at
    /// `pos` of file `pid`.
    fn read_included(&mut self, id: usize, pid: usize, pos: Option<Pos>, def: DefId, depth: usize) {
        let walk = &mut self.includes;
        let first = !std::mem::replace(&mut walk.reported[id], true);
        let line = LocIdx {
            file: pid as u32,
            line: pos.map_or(0, |p| p.line_num),
        };
        let outer = walk.site;
        let n = u32::try_from(walk.sites.len()).expect("fewer than 2^32 includes");
        walk.sites.push(Site { line, outer });
        walk.site = Some(n);
        walk.reading.push(id);
        let parsed = self.parsed;
        let file = &parsed.inner[id].1;
        self.file_defs[id].push(def);
        if first {
            self.non_utf8(file, id);
        }
        self.walk(file, id, def, depth, first);
        self.includes.reading.pop();
        self.includes.site = outer;
    }

    /// Whether the walk can follow an include of the file `id` in the file
    /// `pid`. It reports the first limit passed.
    fn include_in_limits(&mut self, id: usize, pid: usize, pos: Option<Pos>) -> bool {
        let walk = &mut self.includes;
        match walk.limits.step(walk.reading.len(), self.texts[id].len()) {
            IncludeStep::Follow => true,
            IncludeStep::SkipQuietly => false,
            IncludeStep::Skip(message) => {
                let loc = pos.map(|p| LocIdx {
                    file: pid as u32,
                    line: p.line_num,
                });
                self.diag(Level::Error, "include_limit", message, loc);
                false
            }
        }
    }

    /// Reports that file `pid` includes file `again` (at `pos`), which is
    /// being lowered (it includes `pid`, directly or not).
    fn include_cycle(&mut self, pid: usize, again: usize, pos: Option<Pos>) {
        // a `.lib` section by its file and its name
        let shown = |f: usize| file_id_str(&self.parsed.inner[f].0);
        let reading = &self.includes.reading;
        let from = reading.iter().position(|&f| f == again).unwrap_or(0);
        let chain: Vec<String> = reading[from..]
            .iter()
            .chain([&again])
            .map(|&f| format!("\"{}\"", shown(f)))
            .collect();
        let message = format!(
            "circular include: {}. The include of \"{}\" in \"{}\" was skipped",
            chain.join(" -> "),
            shown(again),
            shown(pid)
        );
        let loc = pos.map(|p| LocIdx {
            file: pid as u32,
            line: p.line_num,
        });
        self.diag(Level::Error, "include_cycle", message, loc);
    }
}

/// A file in a diagnostic: its path, and the section of a `.lib` section.
fn file_id_str(id: &FileId) -> String {
    match id {
        FileId::Include { path } => path.display().to_string(),
        FileId::Section { path, section } => format!("{} (section {section})", path.display()),
    }
}
