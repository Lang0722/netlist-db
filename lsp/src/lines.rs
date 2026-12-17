//! The columns of the protocol: it counts a column of a line in UTF-16
//! units, the engine in bytes. The engine gives the places of a file as it
//! is written (a line and a byte of it) and the text of a line; here the
//! byte of a line becomes the column of the editor, and back.

/// A place as the protocol names it: a line from 0 and a column in UTF-16
/// units.
#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
pub struct Position {
    pub line: u32,
    pub character: u32,
}

/// The column of the editor of byte `column` of `line` (past the line: of
/// its end)
pub fn utf16_column(line: &str, column: usize) -> u32 {
    let mut units = 0;
    for (at, c) in line.char_indices() {
        if at >= column {
            break;
        }
        units += c.len_utf16();
    }
    units as u32
}

/// The byte of `line` at column `character` of the editor; a column past
/// the end of the line is its end.
pub fn byte_column(line: &str, character: u32) -> usize {
    let mut units = 0;
    for (at, c) in line.char_indices() {
        if units >= character as usize {
            return at;
        }
        units += c.len_utf16();
    }
    line.len()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn bytes_and_columns_agree() {
        let line = "µ𝄞x y";
        for (at, _) in line.char_indices() {
            assert_eq!(byte_column(line, utf16_column(line, at)), at);
        }
        // `x` is after one unit (`µ`) and two (`𝄞`)
        let x = line.find('x').unwrap();
        assert_eq!(utf16_column(line, x), 3);
        assert_eq!(byte_column(line, 3), x);
        assert_eq!(byte_column(line, 99), line.len());
        assert_eq!(utf16_column(line, 99), 6);
    }
}
