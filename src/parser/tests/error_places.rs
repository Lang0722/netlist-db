//! The text that each error is about (`ParseError::at`): the word that is
//! wrong or the place where the reading stopped, beside the start of the
//! statement.
use super::*;

/// What an error marks: the text of its `at`; for an `at` with no length,
/// the word that starts there (after spaces); `None` for an error about
/// the whole statement, or one that stopped at the end of a line.
fn marked<'t>(error: &ParseError, text: &'t str) -> Option<&'t str> {
    let at = error.at?;
    if at.len > 0 {
        return Some(&text[at.start..at.end()]);
    }
    let rest = text[at.start..].trim_start_matches([' ', '\t']);
    let word = rest.split(char::is_whitespace).next().unwrap_or_default();
    (!word.is_empty()).then_some(word)
}

/// The error of the one bad statement `statement`: its message and what
/// it marks.
async fn error_of(statement: &str) -> (String, Option<String>) {
    let (parsed, files) = parse_text("error_places", &format!("{statement}\n.end\n")).await;
    let all = errors(&parsed);
    assert_eq!(all.len(), 1, "{statement}: {:?}", error_msgs(&parsed));
    let error = all[0];
    // the statement starts at byte 0, as before
    assert_eq!(error.pos.map(|p| p.start), Some(0), "{statement}");
    (
        error.err.to_string(),
        marked(error, &files.inner[0]).map(str::to_owned),
    )
}

/// Each error marks the word that it is about, where it has one.
#[tokio::test]
async fn an_error_marks_its_word() {
    // the statement, the start of its message, and the text it marks
    let rows: [(&str, &str, Option<&str>); 22] = [
        // text that was not read: the first word of it
        ("r1 a b 1k ; note", "text after the end", Some(";")),
        (".param a=1 b={a+1}", "text after the end", Some("{a+1}")),
        (".param p='1+2", "text after the end", Some("'1+2")),
        ("x1 a b sub p=", "text after the end", Some("=")),
        (
            "r1 a b 1k\n+ tc1=1 oops here",
            "text after the end",
            Some("oops"),
        ),
        // a word that is named in the message
        (
            "r1 a b 1k extra junk",
            "a resistor line has a value and then a model name (`extra`)",
            Some("extra"),
        ),
        (
            "r1 a b {x}",
            "a resistor line has text after its two nodes",
            Some("{x}"),
        ),
        (
            "r1 a b 1k 0.1 foo",
            "a resistor line has `foo` after its value",
            Some("foo"),
        ),
        (
            "r1 a b rmod-1 2k",
            "a resistor line has `rmod-1` before its value",
            Some("rmod-1"),
        ),
        (
            "r1 a b 1k 2mod",
            "a resistor line has `2mod` right after its value",
            Some("2mod"),
        ),
        (
            "m1 d g s b 2n7002",
            "a MOSFET line has `2n7002` in the place of its model name",
            Some("2n7002"),
        ),
        (
            ".model 2n nmos",
            "a `.model` line has `2n` in the place of its model name",
            Some("2n"),
        ),
        // too many values: the first one that has no name
        (
            "d1 a k dmod 1 2 3 4 5 6 7",
            "a diode line has 7 numbers",
            Some("3"),
        ),
        (
            "c1 a b 1p 2p 3p 4p 5p",
            "a capacitor line has 4 numbers",
            Some("4p"),
        ),
        // where the grammar stopped
        (".if a", "Syntax error", Some("a")),
        (".lib 'x.lib'", "Syntax error", Some("'x.lib'")),
        // something is missing: the error is about the statement
        ("r1 a b", "a resistor line has no value", None),
        ("m1 d g", "a MOSFET needs 3 to 7 nodes", None),
        (
            "v1 a 0 dc",
            "a voltage source line: `DC` has no value",
            None,
        ),
        (".connect a", "`.connect` takes two node names", None),
        (".ends", "`.ends` without an open `.subckt`", None),
        (".include", "Syntax error", None),
    ];
    for (statement, message, mark) in rows {
        let (found, marked) = error_of(statement).await;
        assert!(found.starts_with(message), "{statement}: {found}");
        assert_eq!(marked.as_deref(), mark, "{statement}");
    }
}

/// The place of an error on a `+` line is on that line, and the statement
/// keeps its own place.
#[tokio::test]
async fn a_mark_on_a_plus_line_has_its_line() {
    let (parsed, _) = parse_text(
        "error_plus",
        "r0 a b 1\nr1 a b 1k\n+ tc1=1 oops here\n.end\n",
    )
    .await;
    let all = errors(&parsed);
    let (pos, at) = (all[0].pos.unwrap(), all[0].at.unwrap());
    assert_eq!((pos.line_num, pos.start), (2, 9));
    assert_eq!((at.line_num.get(), at.start), (3, 27));
}
