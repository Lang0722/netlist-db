//! How answers and diagnostics write what the model holds: places
//! (`file:line`), the text of a parameter on one line, the name of a
//! definition, the place of a line (`at the top level`, ``in subckt `x` ``),
//! the `.connect` statements of a definition, the plural of a word, and a
//! capped list inside a sentence.

use crate::{
    Netlist,
    api::{ConnectStmt, Loc, MAX_LIMIT, NameText},
    model::{DefId, LocIdx, ParamDef, ROOT, ROOT_DISPLAY, TextRef},
    text::one_line,
};
use std::borrow::Cow;

/// `path:line`, as answers and diagnostics write a place.
pub(crate) fn file_line(path: &str, line: u32) -> String {
    format!("{path}:{line}")
}

/// `one` when `n` is 1, else `many`.
pub(crate) fn plural<'a>(n: usize, one: &'a str, many: &'a str) -> &'a str {
    if n == 1 { one } else { many }
}

/// `items` joined by `, `, at most `max` of them, then how many more there
/// are (`and 3 more`): a list inside a sentence.
pub(crate) fn capped_list(items: impl ExactSizeIterator<Item = String>, max: usize) -> String {
    let total = items.len();
    let mut out: Vec<String> = items.take(max).collect();
    if total > max {
        out.push(format!("and {} more", total - max));
    }
    out.join(", ")
}

impl Netlist {
    /// The public form of `loc`.
    pub(crate) fn loc(&self, loc: LocIdx) -> Loc {
        let loc = self.file_loc(loc);
        Loc {
            file: self.files[loc.file as usize].path.clone(),
            line: loc.line,
        }
    }

    /// `path:line` of `loc` (see [`file_line`]).
    pub(crate) fn loc_string(&self, loc: LocIdx) -> String {
        let loc = self.file_loc(loc);
        file_line(&self.files[loc.file as usize].path, loc.line)
    }

    /// The text `t`.
    pub(crate) fn text(&self, t: TextRef) -> &str {
        &self.file_text(t.file)[t.start as usize..t.end as usize]
    }

    /// The text of parameter `p` as answers show it, on one line: without
    /// the `+` markers, `$` comments and `*` comment lines of the file,
    /// except inside quotes (see [`one_line`]; no copy for a text on one
    /// line with no `$`). The stored text of a source function keeps them
    /// (`SIN` = `0 1\n+ 1k`), so every answer that shows a parameter text
    /// takes it from here. `None`: the parameter has no text.
    pub(crate) fn param_text(&self, p: &ParamDef) -> Option<Cow<'_, str>> {
        p.text.map(|t| self.span_text(t))
    }

    /// The text `t` on one line, as [`Netlist::param_text`] gives it. A
    /// text right after a `'` (the text of a quoted value, stored without
    /// its quotes) starts inside quotes.
    pub(crate) fn span_text(&self, t: TextRef) -> Cow<'_, str> {
        let file = self.file_text(t.file);
        let quoted = t.start > 0 && file.as_bytes()[t.start as usize - 1] == b'\'';
        one_line(self.text(t), quoted)
    }

    /// The text of `p` for answers: [`Netlist::param_text`], else its
    /// number, else nothing.
    pub(crate) fn param_shown(&self, p: &ParamDef) -> String {
        self.param_text(p)
            .map(Cow::into_owned)
            .or_else(|| p.num.map(|n| n.to_string()))
            .unwrap_or_default()
    }

    /// The name and the text of `p` for answers (see
    /// [`Netlist::param_shown`]).
    pub(crate) fn name_text(&self, p: &ParamDef) -> NameText {
        NameText {
            name: self.syms.name(p.name).to_owned(),
            text: self.param_shown(p),
        }
    }

    /// The name of definition `id` in answers: its name, after the names of
    /// the definitions it is written inside, joined by `>` (`outer>cell`).
    /// The root is `(top level)`.
    pub(crate) fn def_display(&self, id: DefId) -> String {
        if id == ROOT {
            return ROOT_DISPLAY.to_owned();
        }
        let mut chain = vec![id];
        while let Some(parent) = self.defs[chain[chain.len() - 1].idx()].parent {
            chain.push(parent);
        }
        let names: Vec<&str> = chain
            .iter()
            .rev()
            .map(|d| self.syms.name(self.defs[d.idx()].name))
            .collect();
        names.join(">")
    }

    /// Where a line of definition `def` is, in a diagnostic: `at the top
    /// level`, or ``in subckt `x` ``.
    pub(crate) fn place(&self, def: DefId) -> String {
        if def == ROOT {
            "at the top level".to_owned()
        } else {
            format!("in subckt `{}`", self.def_display(def))
        }
    }

    /// The `.connect` statements of definition `id`, in document order, at
    /// most [`MAX_LIMIT`].
    pub(crate) fn connect_stmts(&self, id: DefId) -> Vec<ConnectStmt> {
        self.defs[id.idx()]
            .connects
            .iter()
            .take(MAX_LIMIT)
            .map(|c| ConnectStmt {
                node1: self.syms.name(c.node1).to_owned(),
                node2: self.syms.name(c.node2).to_owned(),
                loc: self.loc(c.loc),
                alter: c.alter,
                in_if: c.in_if,
            })
            .collect()
    }
}
