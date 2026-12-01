//! The pre-pass over the files of the first run for what the MOSFET lines
//! depend on: the model names of the deck and `.option wl`.

use super::statements::option_item;
use netlist_db::{
    Parsed,
    ast::ModelTypeBuilder,
    models::{bin_rules::bin_base, options::wl_item},
    parse_tree::{ASTBuilder, LocalAST, Segment},
};
use std::collections::{HashSet, VecDeque};

/// What the MOSFET lines of the first run depend on.
pub(super) struct MosPrepass {
    /// The lowercase names of the NMOS and PMOS `.model` cards, and the
    /// base `nch` of each bin `nch.1`.
    pub(super) models: HashSet<String>,
    /// `.option wl`: the first value after the model of a MOSFET is W.
    pub(super) wl: bool,
}

impl MosPrepass {
    /// Reads the files of the first run of `parsed` (with the texts
    /// `texts`), also in subckts and in every `.if` branch:
    /// - the lowercase names of the NMOS and PMOS `.model` cards, and the
    ///   base `nch` of each bin `nch.1`. HSPICE takes a word of a MOSFET line
    ///   as its model when a card of that name is anywhere in the deck
    ///   (golden/NOTES.md, the words before the model name of a MOSFET);
    /// - `.option wl`, read with the selector's rule
    ///   (`netlist_db::models::options::wl_item`, decks `opt_wl_*`, `wv_*`):
    ///   only `wl` and `wl=1` set it, and the last one wins. The top level comes before its subckts, so the last one of the
    ///   top level wins, else the last one of the first subckt that has one.
    ///
    /// A level is read in deck order: an included file is read at its
    /// `.include` line, and each file up to its first `.alter` line, as
    /// `Files::build` reads the first run. A file is read once. The subckts
    /// are read breadth first.
    pub(super) fn read(parsed: &Parsed, texts: &[String]) -> MosPrepass {
        let mut seen = vec![false; parsed.inner.len()];
        let tops: Vec<(&ASTBuilder, usize)> = parsed
            .top_ids
            .iter()
            .inspect(|id| seen[id.0] = true)
            .map(|id| (&parsed.inner[id.0].1, id.0))
            .collect();
        let mut reader = Reader {
            parsed,
            texts,
            seen,
            names: HashSet::new(),
            // breadth first: the top level, then the subckts
            queue: VecDeque::from([(tops, true)]),
        };
        let (mut wl_top, mut wl_sub) = (None, None);
        while let Some((files, top)) = reader.queue.pop_front() {
            let wl = reader.level(&files);
            if top {
                wl_top = wl;
            } else {
                wl_sub = wl_sub.or(wl);
            }
        }
        MosPrepass {
            models: reader.names,
            wl: wl_top.or(wl_sub).unwrap_or(false),
        }
    }
}

/// The state of [`MosPrepass::read`].
struct Reader<'p> {
    parsed: &'p Parsed,
    texts: &'p [String],
    /// The files read so far, by `ParsedId`.
    seen: Vec<bool>,
    /// See [`MosPrepass::models`].
    names: HashSet<String>,
    /// The levels to read: the files of a level (the top files, or the body
    /// of a subckt with its file), and whether it is the top level.
    queue: VecDeque<(Vec<(&'p ASTBuilder, usize)>, bool)>,
}

impl<'p> Reader<'p> {
    /// Reads the level made of `files` (with their `ParsedId`s) in deck
    /// order, and queues its subckts. Returns the last `.option wl` of the
    /// level.
    fn level(&mut self, files: &[(&'p ASTBuilder, usize)]) -> Option<bool> {
        let parsed = self.parsed;
        let mut wl = None;
        // the files of this level that are being read, the last one on top
        let mut stack: Vec<_> = files
            .iter()
            .rev()
            .map(|&(ast, pid)| (ast.segments.iter(), pid))
            .collect();
        while let Some((segments, pid)) = stack.last_mut() {
            let pid = *pid;
            match segments.next() {
                None => _ = stack.pop(),
                Some(Segment::Local(local)) => self.local(local, pid, &mut wl),
                Some(Segment::Include { res, .. }) => {
                    if let Some(Ok(id)) = res.get()
                        && !std::mem::replace(&mut self.seen[id.0], true)
                    {
                        stack.push((parsed.inner[id.0].1.segments.iter(), id.0));
                    }
                }
                // the statements of the `.alter` runs come after this
                Some(Segment::Alter { .. }) => _ = stack.pop(),
                Some(Segment::Cond { .. }) => {}
            }
        }
        wl
    }

    /// Reads the statements `local` of file `pid`: its `.option wl` items
    /// into `wl`, its MOSFET model names, and its subckts into the queue.
    fn local(&mut self, local: &'p LocalAST, pid: usize, wl: &mut Option<bool>) {
        let text = &self.texts[pid];
        for (k, v) in &local.option {
            if text[k.start..k.end()].eq_ignore_ascii_case("wl") {
                *wl = Some(wl_item(option_item(v.as_ref(), text)));
            }
        }
        for m in &local.model {
            if !matches!(
                m.model_type,
                ModelTypeBuilder::NMOS | ModelTypeBuilder::PMOS
            ) {
                continue;
            }
            let name = text[m.name.start..m.name.end()].to_ascii_lowercase();
            if !name.contains('.') {
                self.names.insert(name);
            } else if let Some(base) = bin_base(&name) {
                // a bin of `base`; `a.b.1` names no model
                self.names.insert(base.to_owned());
            }
        }
        self.queue
            .extend(local.subckt.iter().map(|s| (vec![(&s.ast, pid)], false)));
    }
}
