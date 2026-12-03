//! The lowering of `.connect` statements, and the Warnings of their forms
//! for the statements of the first run: a node connected to itself, and a
//! hierarchical name ([`connect_problem`], which also orders them). Two
//! ports of one definition, a form that the manual says HSPICE rejects,
//! is checked with the other rejected forms, on instance paths
//! (`crate::rejects`). None of these forms was run in HSPICE: the rule of
//! each is the manual's, as far as it is known (`golden/NOTES.md`,
//! "Choices not probed", `.connect`; the decks of
//! `scripts/hspice_kit/connect/` ask HSPICE).

use super::Lower;
use crate::{
    api::Level,
    connect_notes::MANUAL,
    model::{ConnectDef, DefId, LocIdx},
    netkey::{ConnectProblem, connect_problem},
    text::line_at,
};
use netlist_db::ast::ConnectBuilder;

impl<'p> Lower<'p> {
    /// Adds the `.connect` statement `c` of file `pid` to `def`: its two
    /// names are interned here, in document order, so the first spelling
    /// of a name can be in a `.connect` line. `report` is false on a later
    /// visit of the file; a statement of an `.alter` block, which answers
    /// do not apply, gets no diagnostic.
    pub(super) fn connect(&mut self, c: &ConnectBuilder, pid: usize, def: DefId, report: bool) {
        let text: &'p str = &self.texts[pid];
        let node1 = self.net.syms.intern(&text[c.node1.start..c.node1.end()]);
        let node2 = self.net.syms.intern(&text[c.node2.start..c.node2.end()]);
        let loc = LocIdx {
            file: pid as u32,
            line: c.node1.line_num.get(),
        };
        let stmt = ConnectDef {
            node1,
            node2,
            loc,
            alter: self.alter,
            in_if: self.open_ifs > 0,
        };
        let problem = connect_problem(&self.net, def, &stmt);
        self.net.defs[def.idx()].connects.push(stmt);
        if report
            && self.alter.is_none()
            && let Some(problem) = problem
        {
            self.report_connect(problem, def, loc, &line_at(text, c.node1.start));
        }
    }

    /// The Warning of a `.connect` statement of `def` with the problem
    /// `problem`, on line `loc` (with the text `line`); none for two
    /// ports (see the module doc).
    fn report_connect(&mut self, problem: ConnectProblem, def: DefId, loc: LocIdx, line: &str) {
        let (code, what) = match problem {
            ConnectProblem::TwoPorts => return,
            ConnectProblem::SameNode => (
                "connect_same_node",
                format!(
                    "`.connect` of a node to itself {}: it joins nothing, and answers ignore it ({MANUAL})",
                    self.net.place(def)
                ),
            ),
            ConnectProblem::Hierarchical { node } => {
                let node = self.net.syms.name(node);
                (
                    "connect_hier_name",
                    format!(
                        "`.connect` names `{node}`, a name with a `.` {}: the HSPICE manual allows only nodes of one level (the main circuit or one subckt), so HSPICE can reject it. Answers read `{node}` as a node name of this level, as written ({MANUAL})",
                        self.net.place(def)
                    ),
                )
            }
        };
        let message = format!("{what}. Line: `{line}`");
        self.diag(Level::Warning, code, message, Some(loc));
    }
}
