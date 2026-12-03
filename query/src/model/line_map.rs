//! The lines of a file whose text the loader supplied to the parser with
//! lines left out (an included DSPF without its parasitic lines, see
//! `crate::dspf`): [`LineMap`] gives the line of the file of each line of
//! the text, so that every answer and diagnostic names the lines of the
//! file.

/// Lines that follow each other in the text and in the file: from line
/// `text` of the text, which is line `file` of the file.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
struct Run {
    text: u32,
    file: u32,
}

/// The line of the file of each line of a text that left lines out: runs
/// of lines that follow each other in both, one entry per run (so one per
/// place where lines were left out).
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub(crate) struct LineMap {
    /// The runs, in order.
    runs: Vec<Run>,
    /// The lines of the text.
    lines: u32,
}

impl LineMap {
    /// Adds the next line of the text: line `file_line` of the file.
    pub(crate) fn push(&mut self, file_line: u32) {
        self.lines += 1;
        let text_line = self.lines;
        let follows = self
            .runs
            .last()
            .is_some_and(|r| r.file + (text_line - r.text) == file_line);
        if !follows {
            self.runs.push(Run {
                text: text_line,
                file: file_line,
            });
        }
    }

    /// The lines of the text so far.
    pub(crate) fn lines(&self) -> u32 {
        self.lines
    }

    /// The line of the file of line `text_line` of the text (a line after
    /// the text goes on from its last line; line 0, no line, stays 0).
    pub(crate) fn file_line(&self, text_line: u32) -> u32 {
        if text_line == 0 {
            return 0;
        }
        let at = self.runs.partition_point(|r| r.text <= text_line);
        match at.checked_sub(1).map(|k| self.runs[k]) {
            Some(r) => r.file + (text_line - r.text),
            None => text_line,
        }
    }

    /// No line was left out (line `k` of the text is line `k` of the file).
    pub(crate) fn is_identity(&self) -> bool {
        self.runs.iter().all(|r| r.text == r.file)
    }

    /// Frees the spare capacity.
    pub(crate) fn shrink(&mut self) {
        self.runs.shrink_to_fit();
    }
}

#[cfg(test)]
mod tests {
    use super::{LineMap, Run};

    #[test]
    fn lines_of_the_file() {
        let mut m = LineMap::default();
        for f in [1, 2, 3, 7, 8, 20] {
            m.push(f);
        }
        let run = |text, file| Run { text, file };
        assert_eq!(m.runs, [run(1, 1), run(4, 7), run(6, 20)]);
        let got: Vec<u32> = (0..=8).map(|t| m.file_line(t)).collect();
        assert_eq!(got, [0, 1, 2, 3, 7, 8, 20, 21, 22]);
        assert_eq!(m.lines(), 6);
    }
}
