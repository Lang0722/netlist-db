//! The `\` joins of a text. The parser reads a line that ends with `\`
//! and the lines after it as one line (and leaves empty lines in their
//! place), so a byte of that joined line can stand on a later line of the
//! text in the editor. This module finds, for each joined line, where its
//! pieces are in the lines of the editor, and converts places both ways.
//!
//! The pieces are found by their text (each continued line, without the
//! `\` and the white space around it, is looked for in the joined line),
//! not by the rule of the join, which stays the parser's alone.
use crate::lines::Position;

/// A piece of a joined line: `len` bytes at byte `joined` of the parser's
/// text, which the editor has on line `line` (from 0, in the file) from
/// byte `column` of that line.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
struct Piece {
    joined: usize,
    len: usize,
    line: u32,
    column: usize,
}

/// The pieces of the joined lines of one text, in the order of the text
#[derive(Debug, Default)]
pub struct Joins {
    pieces: Vec<Piece>,
    /// The lines of the editor's text that hold a piece (each with its
    /// text), to count columns in them
    lines: Vec<(u32, String)>,
}

/// A line without its line break
fn content(line: &str) -> &str {
    line.strip_suffix('\r').unwrap_or(line)
}

/// A continued line as it stands in the joined line: without the `\` (or
/// `\\`) at its end and the white space around it, and without the white
/// space and the `+` at its start. With it, the column where it starts.
fn piece_text(line: &str, first: bool) -> (usize, &str) {
    let mut text = content(line).trim_end();
    text = text
        .strip_suffix("\\\\")
        .or(text.strip_suffix('\\'))
        .unwrap_or(text);
    text = text.trim_end();
    if first {
        return (0, text);
    }
    let mut start = text.len() - text.trim_start().len();
    if let Some(rest) = text[start..].strip_prefix('+') {
        start = text.len() - rest.trim_start().len();
    }
    (start, &text[start..])
}

impl Joins {
    /// The joins of the text `original` of the editor (or of the file),
    /// which the parser reads as `parsed`; `base` is the number of lines
    /// of the file before `parsed` (a `.lib` section).
    pub fn find(original: &str, parsed: &str, base: u32) -> Joins {
        let mut joins = Joins::default();
        if !original.contains('\\') {
            return joins;
        }
        let original: Vec<&str> = original.split('\n').collect();
        let mut start = 0;
        for (here, line) in (base as usize..).zip(parsed.split('\n')) {
            let at = start;
            start += line.len() + 1;
            let Some(first) = original.get(here) else {
                break;
            };
            let joined = content(line);
            // (a line that the parser reads as it is has no join)
            if joined == content(first) || !content(first).trim_end().ends_with('\\') {
                continue;
            }
            let mut found = Vec::new();
            let mut from = 0;
            for (k, piece) in original[here..].iter().enumerate() {
                let (column, text) = piece_text(piece, k == 0);
                if !text.is_empty() {
                    let Some(offset) = joined[from..].find(text) else {
                        // not the join that this module knows: no pieces
                        found.clear();
                        break;
                    };
                    found.push(Piece {
                        joined: at + from + offset,
                        len: text.len(),
                        line: (here + k) as u32,
                        column,
                    });
                    from += offset + text.len();
                }
                if !content(piece).trim_end().ends_with('\\') {
                    break;
                }
            }
            for piece in &found {
                let text = content(original[piece.line as usize]).to_owned();
                joins.lines.push((piece.line, text));
            }
            joins.pieces.extend(found);
        }
        joins
    }

    fn line_text(&self, line: u32) -> &str {
        self.lines
            .iter()
            .find(|(number, _)| *number == line)
            .map_or("", |(_, text)| text)
    }

    /// The place in the editor of byte `offset` of the parser's text, when
    /// it is in a joined line; a byte between two pieces is at the end of
    /// the piece before it.
    pub fn position(&self, offset: usize) -> Option<Position> {
        let next = self.pieces.partition_point(|piece| piece.joined <= offset);
        let piece = self.pieces.get(next.checked_sub(1)?)?;
        // (the pieces of one joined line follow each other: a byte after
        // the last piece of a line is not in it)
        let last_of_line = self.pieces.get(next).is_none_or(|p| p.line <= piece.line);
        if last_of_line && offset > piece.joined + piece.len {
            return None;
        }
        let within = (offset - piece.joined).min(piece.len);
        let text = self.line_text(piece.line);
        let before = text.get(..piece.column + within)?;
        Some(Position {
            line: piece.line,
            character: before.encode_utf16().count() as u32,
        })
    }

    /// The byte of the parser's text of the place `position` of the
    /// editor, when its line holds a piece of a joined line; a place
    /// outside the piece (the `\`, the `+`) is at the nearest end of it.
    pub fn offset(&self, position: Position) -> Option<usize> {
        let piece = self
            .pieces
            .iter()
            .find(|piece| piece.line == position.line)?;
        let text = self.line_text(piece.line);
        let mut units = 0;
        let mut column = text.len();
        for (at, c) in text.char_indices() {
            if units >= position.character as usize {
                column = at;
                break;
            }
            units += c.len_utf16();
        }
        let within = column.saturating_sub(piece.column).min(piece.len);
        Some(piece.joined + within)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn at(line: u32, character: u32) -> Position {
        Position { line, character }
    }

    /// The parser's text of these tests is written by hand as the parser
    /// joins lines: the pieces with one space between them, and the line
    /// breaks after the joined line.
    #[test]
    fn a_place_of_a_joined_line_is_on_its_own_line() {
        let original = "r0 a b 1\nx1 in out \\\n  inv wn=2u \\\n+ m=2\nr9 a b 1\n";
        let parsed = "r0 a b 1\nx1 in out   inv wn=2u  m=2\n\n\nr9 a b 1\n";
        let joins = Joins::find(original, parsed, 0);
        let inv = parsed.find("inv").unwrap();
        let m = parsed.find("m=2").unwrap();
        assert_eq!(joins.position(inv), Some(at(2, 2)));
        assert_eq!(joins.position(inv + 3), Some(at(2, 5)));
        assert_eq!(joins.position(m), Some(at(3, 2)));
        assert_eq!(
            joins.position(parsed.find("in out").unwrap()),
            Some(at(1, 3))
        );
        // the lines that are not joined are not this module's
        assert_eq!(joins.position(3), None);
        assert_eq!(joins.position(parsed.find("r9").unwrap()), None);
        // and back: on the piece, before it and after it
        assert_eq!(joins.offset(at(2, 2)), Some(inv));
        assert_eq!(joins.offset(at(2, 0)), Some(inv));
        assert_eq!(joins.offset(at(2, 13)), Some(inv + "inv wn=2u".len()));
        assert_eq!(joins.offset(at(3, 3)), Some(m + 1));
        assert_eq!(joins.offset(at(1, 3)), Some(parsed.find("in out").unwrap()));
        assert_eq!(joins.offset(at(0, 3)), None);
        assert_eq!(joins.offset(at(4, 0)), None);
    }

    #[test]
    fn a_double_backslash_and_wide_characters() {
        // `\\` joins with no space; a column counts UTF-16 units
        let original = ".param µ𝄞p='1+\\\\\n   2'\n";
        let parsed = ".param µ𝄞p='1+2'\n\n";
        let joins = Joins::find(original, parsed, 5);
        // (the text starts on line 5 of its file: a `.lib` section)
        let two = parsed.find("2'").unwrap();
        assert_eq!(joins.position(two), None);
        let joins = Joins::find(&format!("{}{original}", "\n".repeat(5)), parsed, 5);
        assert_eq!(joins.position(two), Some(at(6, 3)));
        assert_eq!(joins.offset(at(6, 4)), Some(two + 1));
        assert_eq!(joins.position(parsed.find("p=").unwrap()), Some(at(5, 10)));
        assert_eq!(joins.offset(at(5, 10)), Some(parsed.find("p=").unwrap()));
    }

    #[test]
    fn a_text_with_no_join_has_no_pieces() {
        let text = "r1 a b 1 $ a \\ in a comment\n* c \\\nr2 a b 2\n";
        assert!(Joins::find(text, text, 0).pieces.is_empty());
        assert!(Joins::find("r1 a b 1\n", "r1 a b 1\n", 0).pieces.is_empty());
    }
}
