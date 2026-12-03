//! The lowering of `.connect` statements, and the load diagnostics of
//! their forms: two ports of one definition, a node connected to itself,
//! and a hierarchical name. None of these forms was run in HSPICE: the
//! rule of each is the manual's, as far as it is known (`golden/NOTES.md`,
//! "Choices not probed", `.connect`; the decks of
//! `scripts/hspice_kit/connect/` ask HSPICE).

use super::Lower;
use crate::{
    api::Level,
    model::{ConnectDef, DefId, LocIdx},
    text::line_at,
};
use netlist_db::ast::ConnectBuilder;

/// What is wrong with the form of a `.connect` statement, if anything.
enum ConnectForm {
    /// Two names that are one node: nothing to join.
    SameNode,
    /// Two ports of the definition: the manual says that HSPICE rejects
    /// the definition.
    TwoPorts,
    /// A name with a `.`: a node of another level, which the manual
    /// forbids (`node`, the first such name).
    Hierarchical { node: String },
    /// Two node names of this level.
    Plain,
}

impl<'p> Lower<'p> {
    /// Adds the `.connect` statement `c` of file `pid` to `def`: its two
    /// names are interned here, in document order, so the first spelling
    /// of a name can be in a `.connect` line. `report` is false on a later
    /// visit of the file.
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
        let form = self.connect_form(&stmt, def);
        self.net.defs[def.idx()].connects.push(stmt);
        if report {
            self.report_connect(form, def, loc, &line_at(text, c.node1.start));
        }
    }

    /// The form of `c`, a statement of `def`.
    fn connect_form(&self, c: &ConnectDef, def: DefId) -> ConnectForm {
        let syms = &self.net.syms;
        let ports = &self.net.defs[def.idx()].ports;
        if self.net.net_key(c.node1) == self.net.net_key(c.node2) {
            ConnectForm::SameNode
        } else if ports.contains(&c.node1) && ports.contains(&c.node2) {
            ConnectForm::TwoPorts
        } else if let Some(&n) = [c.node1, c.node2]
            .iter()
            .find(|&&n| syms.name(n).contains('.'))
        {
            ConnectForm::Hierarchical {
                node: syms.name(n).to_owned(),
            }
        } else {
            ConnectForm::Plain
        }
    }

    /// The diagnostic of a `.connect` statement of `def` of the form
    /// `form`, on line `loc` (with the text `line`).
    fn report_connect(&mut self, form: ConnectForm, def: DefId, loc: LocIdx, line: &str) {
        const MANUAL: &str = "the rule is the HSPICE manual's, not probed";
        let (level, code, what) = match form {
            ConnectForm::Plain => return,
            ConnectForm::SameNode => (
                Level::Warning,
                "connect_same_node",
                format!(
                    "`.connect` of a node to itself {}: it joins nothing, and answers ignore it ({MANUAL})",
                    self.net.place(def)
                ),
            ),
            ConnectForm::TwoPorts => (
                Level::Error,
                "connect_ports",
                format!(
                    "`.connect` of two ports of subckt `{}`: the HSPICE manual says that it makes the definition repeat a port and that HSPICE rejects it (\"subcircuit definition duplicates node\"). Answers still join the two ports into one net ({MANUAL})",
                    self.net.def_display(def)
                ),
            ),
            ConnectForm::Hierarchical { node } => (
                Level::Warning,
                "connect_hier_name",
                format!(
                    "`.connect` names `{node}`, a name with a `.` {}: the HSPICE manual allows only nodes of one level (the main circuit or one subckt), so HSPICE can reject it. Answers read `{node}` as a node name of this level, as written ({MANUAL})",
                    self.net.place(def)
                ),
            ),
        };
        let message = format!("{what}. Line: `{line}`");
        self.diag(level, code, message, Some(loc));
    }
}
