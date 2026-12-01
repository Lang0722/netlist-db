//! The pre-pass over the files of the first run for what the MOSFET lines
//! depend on: the model names of the deck and `.option wl`.

use netlist_db::{
    Parsed,
    ast::{ASTBuilder, ModelTypeBuilder, Segment, ValueBuilder},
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
    /// - `.option wl`, read as the selector reads it (`models/bins.rs`, decks
    ///   `opt_wl_*`, `wv_*`): only `wl` and `wl=1` set it, and the last one
    ///   wins. The top level comes before its subckts, so the last one of the
    ///   top level wins, else the last one of the first subckt that has one.
    ///
    /// A level is read in deck order: an included file is read at its
    /// `.include` line, and each file up to its first `.alter` line, as
    /// `Files::build` reads the first run. A file is read once. The subckts
    /// are read breadth first.
    pub(super) fn read(parsed: &Parsed, texts: &[String]) -> MosPrepass {
        let mut names = HashSet::new();
        let (mut wl_top, mut wl_sub) = (None, None);
        let mut seen = vec![false; parsed.inner.len()];
        let tops: Vec<(&ASTBuilder, usize)> = parsed
            .top_ids
            .iter()
            .inspect(|id| seen[id.0] = true)
            .map(|id| (&parsed.inner[id.0].1, id.0))
            .collect();
        // breadth first: the top level, then the subckts
        let mut queue: VecDeque<(Vec<(&ASTBuilder, usize)>, bool)> = VecDeque::from([(tops, true)]);
        while let Some((files, top)) = queue.pop_front() {
            let mut wl = None;
            // the files of this level that are being read, the last one on top
            let mut stack: Vec<_> = files
                .iter()
                .rev()
                .map(|&(ast, pid)| (ast.segments.iter(), pid))
                .collect();
            while let Some((segments, pid)) = stack.last_mut() {
                let pid = *pid;
                let local = match segments.next() {
                    None => {
                        stack.pop();
                        continue;
                    }
                    Some(Segment::Local(local)) => local,
                    Some(Segment::Include { res, .. }) => {
                        if let Some(Ok(id)) = res.get()
                            && !std::mem::replace(&mut seen[id.0], true)
                        {
                            stack.push((parsed.inner[id.0].1.segments.iter(), id.0));
                        }
                        continue;
                    }
                    // the statements of the `.alter` runs come after this
                    Some(Segment::Alter { .. }) => {
                        stack.pop();
                        continue;
                    }
                    Some(Segment::Cond { .. }) => continue,
                };
                let text = &texts[pid];
                for (k, v) in &local.option {
                    if text[k.start..k.end()].eq_ignore_ascii_case("wl") {
                        wl = Some(matches!(v, None | Some(ValueBuilder::Num(1.0))));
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
                    match name.split_once('.') {
                        None => _ = names.insert(name),
                        // a bin of `base`; `a.b.1` names no model
                        Some((base, bin))
                            if !base.is_empty() && !bin.is_empty() && !bin.contains('.') =>
                        {
                            names.insert(base.to_owned());
                        }
                        Some(_) => {}
                    }
                }
                queue.extend(local.subckt.iter().map(|s| (vec![(&s.ast, pid)], false)));
            }
            if top {
                wl_top = wl;
            } else {
                wl_sub = wl_sub.or(wl);
            }
        }
        MosPrepass {
            models: names,
            wl: wl_top.or(wl_sub).unwrap_or(false),
        }
    }
}
