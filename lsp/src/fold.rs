//! The regions of a text that the editor can fold: the blocks that a dot
//! command opens and another closes, a statement with its `+` lines, and a
//! run of comment lines. They are read from the lines, not from the parse,
//! so a text with errors folds too.
use netlist_db::parser::canonical_cmd;
use std::collections::HashMap;

/// What a folded region is
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum FoldKind {
    /// A block, or a statement of several lines
    Region,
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

/// What a line is for the folds
enum Line {
    Blank,
    Comment,
    /// A `+` line
    Continuation,
    /// A dot command: its canonical name, and whether words follow it
    Command(String, bool),
    Other,
}

fn classify(line: &str) -> Line {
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
                canonical_cmd(&word.to_ascii_lowercase()).to_owned(),
                one_word,
            )
        }
        Some(_) => Line::Other,
    }
}

/// The folds of `text`, in the order in which they close. A line starts
/// one fold: of a block and its first statement (`.data d a` with its `+`
/// lines), the longer one.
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
                    region(&mut folds, start, end, FoldKind::Region);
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
            for (_, start) in open.drain(at..).rev() {
                region(
                    &mut folds,
                    start,
                    number.saturating_sub(1),
                    FoldKind::Region,
                );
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
        region(&mut folds, start, end, FoldKind::Region);
    }
    for (_, start) in open.into_iter().rev() {
        region(&mut folds, start, last, FoldKind::Region);
    }
    let mut longest: HashMap<u32, u32> = HashMap::new();
    for fold in &folds {
        let end = longest.entry(fold.start).or_insert(fold.end);
        *end = (*end).max(fold.end);
    }
    // (the first of two that are the same)
    folds.retain(|fold| {
        let kept = longest.get(&fold.start) == Some(&fold.end);
        if kept {
            longest.remove(&fold.start);
        }
        kept
    });
    folds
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
        use FoldKind::{Comment, Region};
        assert_eq!(
            lines(text),
            [
                (0, 1, Comment),
                (2, 12, Region),
                (3, 6, Region),
                (7, 8, Region),
                (9, 11, Region),
                (14, 15, Region),
                (18, 19, Region),
            ]
        );
    }

    #[test]
    fn a_line_starts_one_fold() {
        assert_eq!(
            lines(".data d a\n+ 1\n+ 2\n.enddata\n"),
            [(0, 2, FoldKind::Region)]
        );
        assert_eq!(
            lines(".subckt inv a\n+ y\nr1 a y 1\n.ends\n"),
            [(0, 2, FoldKind::Region)]
        );
    }

    #[test]
    fn open_blocks_end_with_the_text() {
        assert_eq!(
            lines(".subckt a\n.if (x)\nr1 a b 1\n.alter\nr1 a b 2\n"),
            [
                (0, 4, FoldKind::Region),
                (1, 4, FoldKind::Region),
                (3, 4, FoldKind::Region)
            ]
        );
    }
}
