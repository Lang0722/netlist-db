//! The sections of a `.lib` library file: the lines of the file that open
//! or close a section, found in one pass and kept for all the sections
//! loaded from it, the text of one section, and the blanking of the `.lib`
//! lines of the sections inside it.
use super::super::{file_text::DecodedText, lines::strip_prefix_ci, tokens::is_key};

/// A library file whose sections are loaded: its text, as `decode` gives
/// it, and its [`SectionLines`]. One reading serves all its sections.
#[derive(Debug)]
pub(in crate::parser) struct LibFile {
    pub(super) text: DecodedText,
    lines: SectionLines,
}

impl LibFile {
    pub(super) fn new(text: DecodedText) -> Self {
        let lines = SectionLines::scan(&text.text);
        Self { text, lines }
    }

    /// The section `section` of the file: see [`SectionLines::section`]
    pub(super) fn section(&self, section: &str) -> Option<(String, u32)> {
        self.lines.section(&self.text.text, section)
    }
}

/// The lines of a library file that can open or close a section, in the
/// order of the file. A library file is searched once for each section
/// loaded from it (PDK model files are tens of MB, with tens of sections),
/// so the file is read once for these lines, and a search reads only them.
#[derive(Debug)]
struct SectionLines(Vec<SectionLine>);

/// A line of a library file that can open or close a section
#[derive(Debug)]
struct SectionLine {
    /// Where the line starts in the text
    start: usize,
    /// Where the line ends, after its line break
    end: usize,
    /// The number of the line, from 0
    number: usize,
    kind: SectionLineKind,
}

#[derive(Debug)]
enum SectionLineKind {
    /// `.lib`, at least one space, and at byte `name` the text that can
    /// start with the name of a section
    Opens { name: usize },
    /// A line that starts with `.endl`, where the word ends
    Closes,
}

impl SectionLines {
    /// One pass over the lines of `text`
    fn scan(text: &str) -> Self {
        let mut lines = Vec::new();
        let mut end = 0;
        for (number, line) in text.split_inclusive('\n').enumerate() {
            let start = end;
            end += line.len();
            let t = line.trim_start();
            // (a word ends where the characters of `is_key` end)
            let kind =
                if strip_prefix_ci(t, ".endl").is_some_and(|after| !after.starts_with(is_key)) {
                    SectionLineKind::Closes
                } else if let Some(rest) = strip_prefix_ci(t, ".lib")
                    && let Some(name) = rest.strip_prefix(char::is_whitespace)
                {
                    SectionLineKind::Opens {
                        name: end - name.trim_start().len(),
                    }
                } else {
                    continue;
                };
            lines.push(SectionLine {
                start,
                end,
                number,
                kind,
            });
        }
        Self(lines)
    }

    /// The section `section` of the file with the text `text`: the text
    /// after `.lib section`, up to the next line that starts with `.endl`
    /// (the last such section, if there are several), and the number of the
    /// line where it starts (from 0). The blank lines right before the
    /// `.endl` line are not in it.
    fn section(&self, text: &str, section: &str) -> Option<(String, u32)> {
        if section.is_empty() {
            return None;
        }
        let last_is_word = section.ends_with(is_key);
        let mut found = None;
        // in a section: the line that opens it, and where its text starts
        let mut open: Option<(&SectionLine, usize)> = None;
        for line in &self.0 {
            match (open, &line.kind) {
                (Some((opened, body)), SectionLineKind::Closes) => {
                    let body_end = blank_lines_before(text, line.start, opened.end);
                    found = Some((body, body_end, opened.number));
                    open = None;
                }
                // `section` at a word boundary: a word ends after it, or,
                // when `section` does not end with a word character, a
                // word starts
                (None, SectionLineKind::Opens { name }) => {
                    if let Some(after) = strip_prefix_ci(&text[*name..line.end], section)
                        && last_is_word != after.starts_with(is_key)
                    {
                        open = Some((line, line.end - after.len()));
                    }
                }
                // a `.lib` line inside the section is a part of it, and an
                // `.endl` line outside a section closes nothing
                (Some(_), SectionLineKind::Opens { .. }) | (None, SectionLineKind::Closes) => {}
            }
        }
        found.map(|(body, body_end, number)| (text[body..body_end].to_owned(), number as u32))
    }
}

/// Where the run of blank lines that ends at byte `at` of `text` (the start
/// of a line) starts; the run does not pass `floor`, the start of an
/// earlier line. `at` when the line before is not blank.
fn blank_lines_before(text: &str, mut at: usize, floor: usize) -> usize {
    while at > floor {
        let line = text[..at - 1].rfind('\n').map_or(0, |n| n + 1);
        if !text[line..at].trim_start().is_empty() {
            break;
        }
        at = line;
    }
    at
}

/// The section `section` of the text `text` of a library file: see
/// [`SectionLines::section`]
#[cfg(test)]
fn match_lib(text: &str, section: &str) -> Option<(String, u32)> {
    SectionLines::scan(text).section(text, section)
}

/// The text `body` of a section, with its `.lib <name>` lines blank: HSPICE reads
/// on over such a line (the first `.endl` line ended the section), so the text
/// of an inner section is a part of the outer one (decks `ln_*`).
pub(super) fn without_section_lines(mut body: String) -> String {
    let mut lines = Vec::new();
    let mut end = 0;
    for line in body.split_inclusive('\n') {
        let start = end;
        end += line.len();
        let t = line.trim_start();
        let is_lib = t.get(..4).is_some_and(|k| k.eq_ignore_ascii_case(".lib"));
        if is_lib && t[4..].starts_with([' ', '\t']) {
            let words = t[4..].split('$').next().unwrap_or_default();
            if words.split_whitespace().count() == 1 {
                lines.push(start..start + line.trim_end().len());
            }
        }
    }
    for line in lines {
        let blank = " ".repeat(line.len());
        body.replace_range(line, &blank);
    }
    body
}

/// `match_lib` was a regex before, and it gave the answers of that regex for
/// all these texts. The answers are kept here as their hash (FNV-1a).
#[test]
fn match_lib_answers_do_not_change() {
    // random texts made of lines that open, close or fill sections
    let pieces = [
        ".lib tt",
        ".LIB TT",
        "  .lib  tt",
        ".lib tt_mc",
        ".lib ttg",
        ".lib ss",
        ".libtt",
        ".lib 'f.l' tt",
        ".endl",
        ".ENDL TT",
        "  .endl ss",
        ".endlx",
        "",
        "   ",
        "\t",
        "M1 d g s b nch",
        "* .lib tt",
        "+ .endl",
        ".lib",
        ".lib\ttt x",
        ".lib tt$c",
        ".lib tt.x",
        ".lib tt\u{b5}",
        "\u{b5}",
        ".lib\u{a0}tt",
        "\u{a0}.endl",
    ];
    let mut hash = 0xcbf2_9ce4_8422_2325_u64;
    let mut add = |bytes: &[u8]| {
        for b in bytes {
            hash = (hash ^ u64::from(*b)).wrapping_mul(0x0100_0000_01b3);
        }
    };
    let mut found = 0;
    let mut seed = 12345u64;
    let mut next = || {
        seed = seed
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        (seed >> 33) as usize
    };
    for _ in 0..100_000 {
        let n = next() % 12;
        let mut text = String::new();
        for i in 0..n {
            if i > 0 {
                text.push_str(if next() % 5 == 0 { "\r\n" } else { "\n" });
            }
            text.push_str(pieces[next() % pieces.len()]);
        }
        for section in ["tt", "ss", "TT"] {
            match match_lib(&text, section) {
                Some((body, line)) => {
                    found += 1;
                    add(&[1]);
                    add(body.as_bytes());
                    add(&[0xff]);
                    add(&line.to_le_bytes());
                }
                None => add(&[0]),
            }
        }
    }
    assert_eq!((found, hash), (69041, 0xa140_a59d_5f3c_ea06));
}

#[test]
fn test_match_lib() {
    let text = r#"
        .LIB TT
        * Some lines here
        M1 d g s b NMOS
        .MEAS ...
        .ENDL TT

        .lib tt
        R1 in out 10k
        .endl
        .lib ttg
        it is wrong
        .endl"#;
    // `.lib tt` is line 8: 7 lines come before it
    assert_eq!(
        Some(("\n        R1 in out 10k\n".to_owned(), 7)),
        match_lib(text, "tt")
    );
    // blank and space-only lines before the `.lib` line count
    let text = "* lib\n\n   \n\t\n.lib tt\n.subckt res a b\n.ends\n.endl tt\n";
    assert_eq!(match_lib(text, "tt").map(|(_, n)| n), Some(4));
}
