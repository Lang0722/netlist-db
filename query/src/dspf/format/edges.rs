//! Where the `*|NET` blocks of a file start and end ([`BlockEdges`]): the
//! one rule that both passes over a file follow, so the first pass (the
//! facts, [`super::read_facts`]) and the second (the blocks,
//! [`super::Scanner`]) see the same blocks.
//!
//! A block starts at a `*|NET` line with a name and ends at the next
//! `*|NET`, at `.ENDS` (or `.EOM`), at a `*` comment that holds `Instance
//! Section`, or at an element line that is not R or C. The other lines
//! (records, comments, `+` and `$` lines, the other `.` lines, and the R
//! and C lines) are inside the block that is open, or outside the blocks.
//! The rule also follows the definitions that are open (`.SUBCKT` or
//! `.MACRO` to `.ENDS` or `.EOM`): the definition of a line is the last
//! one open.

use super::syntax::{Kind, Record, is_ends, is_subckt};

/// What a line is to the blocks.
#[derive(Debug, Clone, Copy, PartialEq)]
pub(crate) enum Edge<'l> {
    /// A `*|NET` line: it ends the block that is open, if any, and starts
    /// a block of net `name`.
    Start {
        name: &'l str,
        total_cap: Option<f64>,
    },
    /// A line inside the block that is open.
    Inside,
    /// A line that ends the block that is open; it is outside the blocks.
    End,
    /// A line outside the blocks.
    Outside,
}

/// The definition that holds a line of a file: none (its top-level lines),
/// or the `.SUBCKT` (or `.MACRO`) on a line of the file.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub(crate) enum DefLine {
    TopLevel,
    Subckt(u32),
}

/// The state of the rule over the lines of a file, in order.
#[derive(Debug, Default)]
pub(crate) struct BlockEdges {
    in_block: bool,
    /// The lines of the definitions open at this line.
    open: Vec<u32>,
}

impl BlockEdges {
    /// What line `number` of kind `kind` is to the blocks.
    pub(crate) fn line<'l>(&mut self, number: u32, kind: Kind<'l>) -> Edge<'l> {
        let ends = match kind {
            Kind::Record(rec) => {
                if let Record::Net { name, total_cap } = Record::of(rec) {
                    self.in_block = true;
                    return Edge::Start { name, total_cap };
                }
                false
            }
            Kind::Comment { section } => section,
            Kind::Dot(word, _) => {
                if is_subckt(word) {
                    self.open.push(number);
                    false
                } else if is_ends(word) {
                    self.open.pop();
                    true
                } else {
                    false
                }
            }
            Kind::Element(..) => kind.rc_letter().is_none(),
            Kind::Plus | Kind::Blank | Kind::Dollar => false,
        };
        match (self.in_block, ends) {
            (true, true) => {
                self.in_block = false;
                Edge::End
            }
            (true, false) => Edge::Inside,
            (false, _) => Edge::Outside,
        }
    }

    /// The definition that holds the current line (the last one open).
    pub(crate) fn def_line(&self) -> DefLine {
        self.open
            .last()
            .map_or(DefLine::TopLevel, |&l| DefLine::Subckt(l))
    }
}

#[cfg(test)]
mod tests {
    use super::{BlockEdges, Edge};
    use crate::dspf::format::syntax::Kind;

    #[test]
    fn edges_of_blocks() {
        let lines = [
            ".SUBCKT t A",
            "*|NET A 1e-15",
            "*|P (A I 0 0 0)",
            "R1 A A:1 10",
            "+ $ more",
            ".param x=1",
            "C1 A:1 0 1f",
            "*|NET B",
            "* Instance Section",
            "R9 A B 1",
            "*|NET C",
            "M1 a b c d n",
            ".ENDS",
        ];
        let mut e = BlockEdges::default();
        let got: Vec<Edge> = lines
            .iter()
            .zip(1..)
            .map(|(l, n)| {
                let edge = e.line(n, Kind::of(l));
                // (`Edge` borrows the line)
                match edge {
                    Edge::Start { .. } => Edge::Start {
                        name: "",
                        total_cap: None,
                    },
                    other => other,
                }
            })
            .collect();
        let start = Edge::Start {
            name: "",
            total_cap: None,
        };
        use Edge::{End, Inside, Outside};
        assert_eq!(
            got,
            [
                Outside, start, Inside, Inside, Inside, Inside, Inside, start, End, Outside, start,
                End, Outside
            ]
        );
        assert_eq!(e.def_line(), super::DefLine::TopLevel);
    }
}
