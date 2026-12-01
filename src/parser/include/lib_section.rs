//! The text of one section of a `.lib` library file: a single pass over
//! its lines that finds the section, and the blanking of the `.lib` lines
//! of the sections inside it.
#[cfg(test)]
use regex::Regex;

/// The section `section` of a library file: the text after `.lib section`,
/// up to the next line that starts with `.endl` (the last such section, if
/// there are several), and the number of the line where it starts (from 0).
///
/// A library file is scanned once per section loaded from it, so this is a
/// single pass over its lines (PDK model files are tens of MB).
pub(super) fn match_lib(text: &str, section: &str) -> Option<(String, u32)> {
    let starts_with = |s: &str, prefix: &str| {
        s.get(..prefix.len())
            .is_some_and(|head| head.eq_ignore_ascii_case(prefix))
    };
    let is_word = |c: char| c.is_alphanumeric() || c == '_';
    let last_is_word = section.chars().last().is_some_and(is_word);
    let mut found = None;
    // in a section: where its text starts, and where the run of blank lines
    // before the current line starts
    let mut open: Option<usize> = None;
    let mut blank_from: Option<usize> = None;
    let mut end = 0;
    for line in text.split_inclusive('\n') {
        let start = end;
        end += line.len();
        let t = line.trim_start();
        if let Some(body) = open {
            if t.is_empty() {
                blank_from.get_or_insert(start);
            } else {
                if starts_with(t, ".endl") && !t[5..].chars().next().is_some_and(is_word) {
                    found = Some((body, blank_from.unwrap_or(start)));
                    open = None;
                }
                blank_from = None;
            }
            continue;
        }
        // `.lib section`, the name followed by the end of a word
        if !section.is_empty() && starts_with(t, ".lib") {
            let rest = &t[4..];
            let name = rest.trim_start();
            if name.len() < rest.len()
                && starts_with(name, section)
                && last_is_word != name[section.len()..].chars().next().is_some_and(is_word)
            {
                open = Some(end - name.len() + section.len());
                blank_from = None;
            }
        }
    }
    found.map(|(body, body_end)| {
        let line = text[..body].matches('\n').count() as u32;
        (text[body..body_end].to_owned(), line)
    })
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

/// `match_lib` as it was written with a regex: the regex of `section`
#[cfg(test)]
fn match_lib_regex(section: &str) -> impl Fn(&str) -> Option<(String, u32)> {
    let section_escaped = regex::escape(section);
    let re = Regex::new(&format!(
        r"(?ims)^\s*\.lib\s+{section_escaped}\b(.*?)^\s*\.endl\b(?:\s+{section_escaped}\b)?"
    ))
    .unwrap();
    move |text| {
        re.captures_iter(text).last().map(|caps| {
            let start_offset = caps.get(1).unwrap().start();
            let line_num_offset = (text[..start_offset].matches('\n').count()) as u32;
            (caps[1].to_owned(), line_num_offset)
        })
    }
}

#[test]
fn match_lib_like_the_regex() {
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
    let regexes: Vec<_> = ["tt", "ss", "TT"]
        .into_iter()
        .map(|section| (section, match_lib_regex(section)))
        .collect();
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
        for (section, regex) in &regexes {
            assert_eq!(
                match_lib(&text, section),
                regex(&text),
                "{text:?} {section}"
            );
        }
    }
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
