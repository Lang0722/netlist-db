//! The lines of a text: from a byte offset to the line and column that the
//! editor counts (columns in UTF-16 units), and back.

/// A place as the protocol names it: a line from 0 and a column in UTF-16
/// units.
#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
pub struct Position {
    pub line: u32,
    pub character: u32,
}

/// Where each line of a text starts. The text can be a part of a file (a
/// `.lib` section): `base` is the number of lines of the file before it.
#[derive(Debug)]
pub struct LineIndex {
    starts: Vec<usize>,
    base: u32,
}

impl LineIndex {
    pub fn new(text: &str, base: u32) -> Self {
        let mut starts = vec![0];
        starts.extend(text.match_indices('\n').map(|(at, _)| at + 1));
        Self { starts, base }
    }

    /// The lines of the file that the text covers: the first, and the one
    /// after the last
    pub fn file_lines(&self) -> (u32, u32) {
        (self.base, self.base + self.starts.len() as u32)
    }

    /// The place of byte `offset` of `text` (the text of this index)
    pub fn position(&self, text: &str, offset: usize) -> Position {
        let offset = offset.min(text.len());
        let line = self.starts.partition_point(|&start| start <= offset) - 1;
        let column = text
            .get(self.starts[line]..offset)
            .map_or(0, |before| before.encode_utf16().count());
        Position {
            line: self.base + line as u32,
            character: column as u32,
        }
    }

    /// The byte offset of `position` in `text`; a column past the end of
    /// its line is the end of the line. `None` for a line outside the text.
    pub fn offset(&self, text: &str, position: Position) -> Option<usize> {
        let line = position.line.checked_sub(self.base)? as usize;
        let start = *self.starts.get(line)?;
        let end = self
            .starts
            .get(line + 1)
            .map_or(text.len(), |next| next - 1);
        let mut units = 0;
        for (at, c) in text[start..end].char_indices() {
            if units >= position.character as usize || c == '\r' {
                return Some(start + at);
            }
            units += c.len_utf16();
        }
        Some(end)
    }

    /// Where the line of byte `offset` starts and ends (before its line
    /// break)
    pub fn line_span(&self, text: &str, offset: usize) -> (usize, usize) {
        let offset = offset.min(text.len());
        let line = self.starts.partition_point(|&start| start <= offset) - 1;
        let end = self
            .starts
            .get(line + 1)
            .map_or(text.len(), |next| next - 1);
        (self.starts[line], end)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn offsets_and_places_agree() {
        let text = "r1 a b\nµ𝄞x y\r\n\nlast";
        let index = LineIndex::new(text, 10);
        for (offset, _) in text.char_indices().filter(|(_, c)| *c != '\n') {
            let place = index.position(text, offset);
            assert_eq!(index.offset(text, place), Some(offset), "{place:?}");
        }
        // `x` is after one unit (`µ`) and two (`𝄞`)
        let x = text.find('x').unwrap();
        assert_eq!(
            index.position(text, x),
            Position {
                line: 11,
                character: 3
            }
        );
        assert_eq!(
            index.offset(
                text,
                Position {
                    line: 9,
                    character: 0
                }
            ),
            None
        );
        assert_eq!(
            index.offset(
                text,
                Position {
                    line: 14,
                    character: 0
                }
            ),
            None
        );
        assert_eq!(
            index.offset(
                text,
                Position {
                    line: 10,
                    character: 99
                }
            ),
            Some(6)
        );
        assert_eq!(index.file_lines(), (10, 14));
    }
}
