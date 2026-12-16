//! The regions of a text that the editor can fold: the blocks that a dot
//! command opens and another closes, a statement with its `+` lines, and a
//! run of comment lines. They are read from the lines, not from the parse,
//! so a text with errors folds too.
//!
//! An editor shows a limited number of them (VS Code: 5000, at most
//! 65000), and of more it keeps the first ones: the folds of a long deck
//! stop in the middle of the text. [`within`] chooses which ones to give
//! for a limit.
use netlist_query::editor::canonical_command;
use std::collections::HashMap;

/// What a folded region is
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum FoldKind {
    /// A block (`.subckt` … `.ends`); `depth` is the number of blocks
    /// that are open around it
    Block {
        depth: u32,
    },
    /// A statement of several lines
    Statement,
    Comment,
}

/// The lines `start` to `end` (from 0, both inside the region; the line
/// `start` stays visible)
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Fold {
    pub start: u32,
    pub end: u32,
    pub kind: FoldKind,
}

/// A block that is open
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Block {
    Subckt,
    If,
    Lib,
    Data,
    Prot,
    Alter,
}

/// What a line is for the folds (and for the parts of [`crate::split`])
pub(crate) enum Line {
    Blank,
    Comment,
    /// A `+` line
    Continuation,
    /// A dot command: its canonical name, and whether words follow it
    Command(String, bool),
    Other,
}

pub(crate) fn classify(line: &str) -> Line {
    let t = line.trim_start();
    match t.chars().next() {
        None => Line::Blank,
        Some('*' | '$') => Line::Comment,
        Some('+') => Line::Continuation,
        Some('.') => {
            let word: String = t[1..]
                .chars()
                .take_while(|c| c.is_ascii_alphanumeric())
                .collect();
            let rest = t[1 + word.len()..].trim();
            let one_word = !rest.is_empty()
                && rest[..rest.find('$').unwrap_or(rest.len())]
                    .split_whitespace()
                    .count()
                    == 1;
            Line::Command(
                canonical_command(&word.to_ascii_lowercase()).to_owned(),
                one_word,
            )
        }
        Some(_) => Line::Other,
    }
}

/// The folds of `text`, in the order in which they close. A line starts
/// one fold: of a block and its first statement (`.data d a` with its `+`
/// lines), the longer one, and the block when they end on one line.
pub fn folds(text: &str) -> Vec<Fold> {
    let mut folds = Vec::new();
    let mut open: Vec<(Block, u32)> = Vec::new();
    // the statement being read: its first line and its last `+` line
    let mut statement: Option<(u32, u32)> = None;
    let mut comments: Option<(u32, u32)> = None;
    let region = |folds: &mut Vec<Fold>, start: u32, end: u32, kind: FoldKind| {
        if end > start {
            folds.push(Fold { start, end, kind });
        }
    };
    let mut last = 0;
    for (number, line) in text.lines().enumerate() {
        let number = number as u32;
        last = number;
        let class = classify(line);
        match class {
            Line::Comment => {
                comments = Some((comments.map_or(number, |c| c.0), number));
                continue;
            }
            _ => {
                if let Some((start, end)) = comments.take() {
                    region(&mut folds, start, end, FoldKind::Comment);
                }
            }
        }
        match class {
            Line::Blank | Line::Comment => {}
            Line::Continuation => {
                if let Some(statement) = &mut statement {
                    statement.1 = number;
                }
            }
            Line::Other | Line::Command(..) => {
                if let Some((start, end)) = statement.replace((number, number)) {
                    region(&mut folds, start, end, FoldKind::Statement);
                }
            }
        }
        let Line::Command(command, one_word) = class else {
            continue;
        };
        // the block that the line closes, and the block that it opens
        let closes = match command.as_str() {
            "ends" | "eom" => Some(Block::Subckt),
            "endif" | "elseif" | "else" => Some(Block::If),
            "endl" => Some(Block::Lib),
            "enddata" => Some(Block::Data),
            "unprot" => Some(Block::Prot),
            "alter" | "end" => Some(Block::Alter),
            _ => None,
        };
        if let Some(block) = closes
            && let Some(at) = open.iter().rposition(|(b, _)| *b == block)
        {
            // (the blocks left open inside it end here too)
            for (inside, (_, start)) in open.drain(at..).enumerate().rev() {
                let depth = (at + inside) as u32;
                let end = number.saturating_sub(1);
                region(&mut folds, start, end, FoldKind::Block { depth });
            }
        }
        let opens = match command.as_str() {
            "subckt" | "macro" => Some(Block::Subckt),
            "if" | "elseif" | "else" => Some(Block::If),
            "lib" if one_word => Some(Block::Lib),
            "data" => Some(Block::Data),
            "protect" => Some(Block::Prot),
            "alter" => Some(Block::Alter),
            _ => None,
        };
        if let Some(block) = opens {
            open.push((block, number));
        }
    }
    if let Some((start, end)) = comments {
        region(&mut folds, start, end, FoldKind::Comment);
    }
    if let Some((start, end)) = statement {
        region(&mut folds, start, end, FoldKind::Statement);
    }
    for (depth, (_, start)) in open.into_iter().enumerate().rev() {
        let depth = depth as u32;
        region(&mut folds, start, last, FoldKind::Block { depth });
    }
    // of the folds that start on one line, the longest; of two that are
    // the same, the block
    let rank = |fold: &Fold| (fold.end, matches!(fold.kind, FoldKind::Block { .. }));
    let mut best: HashMap<u32, (u32, bool)> = HashMap::new();
    for fold in &folds {
        let kept = best.entry(fold.start).or_insert(rank(fold));
        *kept = (*kept).max(rank(fold));
    }
    folds.retain(|fold| {
        best.remove_entry(&fold.start).is_some_and(|(start, kept)| {
            let is_it = kept == rank(fold);
            if !is_it {
                best.insert(start, kept);
            }
            is_it
        })
    });
    folds
}

/// The folds of `folds` for an editor that shows at most `limit` of them,
/// in their order. When they are more, the ones that hide the most are
/// kept, and a kind of fold is there in the whole text or not at all, as
/// far as the limit allows:
///
/// 1. the blocks, the outermost first (when the blocks of one depth are
///    more than the limit leaves, the first ones of the text);
/// 2. the statements and the runs of comment lines, the longest first:
///    all those of one length, or none of that length and none shorter.
pub fn within(folds: Vec<Fold>, limit: usize) -> Vec<Fold> {
    if folds.len() <= limit {
        return folds;
    }
    let mut kept = vec![false; folds.len()];
    let mut left = limit;
    let mut blocks = Vec::new();
    let mut others = Vec::new();
    for (at, fold) in folds.iter().enumerate() {
        match fold.kind {
            FoldKind::Block { depth } => blocks.push((depth, fold.start, at)),
            FoldKind::Statement | FoldKind::Comment => others.push((fold.end - fold.start, at)),
        }
    }
    blocks.sort_unstable();
    for (_, _, at) in blocks.into_iter().take(left) {
        kept[at] = true;
        left -= 1;
    }
    others.sort_unstable_by(|a, b| b.0.cmp(&a.0).then(a.1.cmp(&b.1)));
    let mut rest = &others[..];
    while let Some((length, _)) = rest.first() {
        let same = rest.iter().take_while(|(l, _)| l == length).count();
        if same > left {
            break;
        }
        for (_, at) in &rest[..same] {
            kept[*at] = true;
        }
        left -= same;
        rest = &rest[same..];
    }
    let mut kept = kept.into_iter();
    folds
        .into_iter()
        .filter(|_| kept.next() == Some(true))
        .collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn lines(text: &str) -> Vec<(u32, u32, FoldKind)> {
        let mut all: Vec<_> = folds(text)
            .iter()
            .map(|f| (f.start, f.end, f.kind))
            .collect();
        all.sort_by_key(|f| (f.0, f.1));
        all
    }

    #[test]
    fn blocks_statements_and_comments_fold() {
        let text = "\
* title
* more
.SUBCKT inv a y
m1 y a 0 0 nch
+ w=1u
* note
+ l=1u
.if (a)
r1 a y 1
.else
r1 a y 2
r2 a y 2
.endif
.ends
.lib tt
.param p=1
.endl
.lib 'x.lib' tt
x1 a
+ y inv
";
        use FoldKind::{Block, Comment, Statement};
        assert_eq!(
            lines(text),
            [
                (0, 1, Comment),
                (2, 12, Block { depth: 0 }),
                (3, 6, Statement),
                (7, 8, Block { depth: 1 }),
                (9, 11, Block { depth: 1 }),
                (14, 15, Block { depth: 0 }),
                (18, 19, Statement),
            ]
        );
    }

    #[test]
    fn a_line_starts_one_fold() {
        let block = FoldKind::Block { depth: 0 };
        assert_eq!(lines(".data d a\n+ 1\n+ 2\n.enddata\n"), [(0, 2, block)]);
        assert_eq!(
            lines(".subckt inv a\n+ y\nr1 a y 1\n.ends\n"),
            [(0, 2, block)]
        );
    }

    #[test]
    fn open_blocks_end_with_the_text() {
        assert_eq!(
            lines(".subckt a\n.if (x)\nr1 a b 1\n.alter\nr1 a b 2\n"),
            [
                (0, 4, FoldKind::Block { depth: 0 }),
                (1, 4, FoldKind::Block { depth: 1 }),
                (3, 4, FoldKind::Block { depth: 2 })
            ]
        );
    }

    /// Three subckts, each with a statement of two lines; in the last one
    /// an `.if` block, and before it a statement of three lines and a
    /// comment of two.
    const LONG: &str = "\
.subckt a p
r1 p 0
+ 1
.ends
.subckt b p
r1 p 0
+ 1
.ends
* note
* more
c9 p 0
+ 1p
+ ic=0
.subckt c p
.if (x)
r1 p 0
+ 1
.endif
.ends
";

    fn starts(limit: usize) -> Vec<u32> {
        let mut starts: Vec<u32> = within(folds(LONG), limit).iter().map(|f| f.start).collect();
        starts.sort();
        starts
    }

    #[test]
    fn a_limit_keeps_the_folds_that_hide_the_most() {
        // all of them
        assert_eq!(starts(9), [0, 1, 4, 5, 8, 10, 13, 14, 15]);
        // the blocks first: the subckts of the whole text, then the `.if`
        // inside one
        assert_eq!(starts(3), [0, 4, 13]);
        assert_eq!(starts(4), [0, 4, 13, 14]);
        // blocks of one depth that are too many: the first of the text
        assert_eq!(starts(2), [0, 4]);
        // then the statement of three lines; the statements and the
        // comment of two lines are four: all of them, or none
        assert_eq!(starts(5), [0, 4, 10, 13, 14]);
        assert_eq!(starts(8), [0, 4, 10, 13, 14]);
    }
}
