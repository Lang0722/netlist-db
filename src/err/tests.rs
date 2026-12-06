//! Tests of the diagnostics: the text of every variant, the report with
//! its location and cycle, and the colors of the log lines.
use super::*;

fn plain_report(err: &ParseError, file_id: &FileId, file: &str) -> String {
    let mut out = String::new();
    Report { err, file_id, file }
        .write(&mut out, Styles::plain())
        .unwrap();
    out
}

const EXPECTED_REPORTS: &str = r#"
File "tests/top.sp"
Error: No such file
----

File "tests/top.sp", line 2
.lib 'lib.sp' tt
              <-
Error: Can NOT find section `tt` in file "tests/lib.sp"
----

File "tests/top.sp", line 1
.params flag=1
<-
Warning: Unknown command `params`, kept as-is
----

File "tests/top.sp", line 2
+ junk
  <-
SyntaxError: Can NOT parse this statement (Char); it is skipped
----

File "tests/top.sp", line 1
R1 a b 1k
       <-
SyntaxError: text after the end of the statement
----

File "tests/top.sp", line 1
R1 a b 1k
<-
SyntaxError: `.endif` with no open `.if`; the line is skipped
----

File "tests/top.sp"
InternalError: a task failed
----

File "tests/top.sp"
Warning: Encrypted block (`.prot freelib`) of 3 line(s) skipped: only HSPICE can read it
----

File "tests/top.sp"
Warning: Lone CR line ends were read as line ends (the first one ends line 1). HSPICE on Windows reads a lone CR as a space: to it these lines are one line, and a file with only CR line ends is one title line
----

File "tests/top.sp"
Warning: HSPICE reads the first line of the netlist as its title, so this element is not part of the circuit; start the file with a comment line (`*`) if it should be
----

File "tests/top.sp"
Warning: Duplicate definition of subckt `inv`; it replaces the earlier one
----

File "tests/top.sp"
Error: too deep
----

File "tests/top.sp", line 2
.if (1)
       <-
SyntaxError: An `.if` block has no `.endif` before this point; it ends here
----

File "tests/top.sp", line 2

<-
SyntaxError: An `.if` block has no `.endif` before this point; it ends here
----

File "tests/top.sp", line 7
SyntaxError: `.prot` has no `.unprot`
----

File "tests/inc/inc2.sp", line 2
.lib 'lib.sp' pre_layout
              <-
CircularDefinition: Detect circular definition in File "tests/inc/inc2.sp", line 2
   File "tests/top.sp", line 6
     ↓
 * File "tests/inc/inc2.sp", line 2
     ↓
   File "tests/lib.sp", section pre_layout
     ↓
 * File "tests/inc/inc2.sp", line 2
----

File "tests/top.sp", line 1
.param c=1 d e=2
           <-
Warning: `.param d` has no value: the parameter is not defined. HSPICE rejects the deck (a syntax error)
----
"#;

const EXPECTED_DISPLAY: &str = r#"
No such file
Can NOT find section [tt] in file tests/lib.sp
Syntax error
`.endif` with no open `.if`
`.elseif` after the `.else` of the block
`.endif` is missing
Span { start: 1, len: 6, line_num: 1 }
Circular definition
Continuation line without a statement
Duplicate definition of subckt `inv`
not yet
spectre
a task failed
Encrypted block of 3 line(s) skipped
not UTF-8
Lone CR line ends were read as line ends (the first one ends line 4). HSPICE on Windows reads a lone CR as a space: to it these lines are one line, and a file with only CR line ends is one title line
The title line is also an element
`.eom` without an open `.subckt` or `.macro`
`.subckt inv` has no `.ends`
`.macro inv` has no `.eom`
text after the end of the statement
`.alter` inside a `.subckt`
too deep
`.prot` has no `.unprot`
`.subckt inv` is nested deeper than 256 levels: its definition is skipped
a `+` line right after the title line: HSPICE rejects the deck
a line inside quotes is not a `+` line (a comment line or a blank line): HSPICE rejects the deck
a MOSFET needs 3 to 7 nodes before its model name, but this line has 2
a diode line has no model name
an `X` line has no subcircuit name
a resistor line has 3 numbers after its value, but at most 1 is read (tc1)
a MOSFET line has 9 numbers after its model name, but at most 2 are read (l w)
a resistor line has a value and then a model name (`rmod`): HSPICE rejects the line. Write the model name first
a capacitor line has `x` after its value, where only numbers or quoted expressions (tc1 tc2) and `key=value` parameters may follow
a MOSFET line has `5vnmos` in the place of its model name: HSPICE rejects a model name that starts with a digit (a number in this place has no letters after its scale: `2u`, not `2umos`)
a `.model` line has `5vnmos` in the place of its model name: HSPICE rejects a model name that starts with a digit
an inductor line has `2umos` right after its value, with no model name before it: L takes "value, then model" there, and HSPICE rejects a model name that starts with a digit (a number in this place has no letters after its scale: `2u`, not `2umos`)
a resistor line has `2umos` right after its value, with no model name before it: R and C take "model, then value", so it is not a model name. Right after a value with no model name before it, the place of `tc1`, a number has no letters after its scale (`2u`, not `2umos`). After a model name and a value, the letters after a number are ignored
an inductor line has `10pF` before its value: L takes "model, then value" or "value, then model", so `10pF` is in the place of a model name, and HSPICE rejects a model name that starts with a digit. If it is the value, write it as one number with no letters after its scale (`10p`, not `10pF`)
a resistor line has `rmod-1` before its value: R and C take "model, then value", so `rmod-1` is in the place of a model name, but a model name has only letters, digits, `_`, `.` and `:`. If it is the value, write it in quotes (`'...'`)
a voltage source line: the function comes first
an inductor line has no value: write it after the two nodes, or as `l=`
a capacitor line has text after its two nodes that is not a value, a model name or a `key=value` parameter
`.connect` takes two node names (`.connect node1 node2`), but this line has no node name
`.connect` takes two node names (`.connect node1 node2`), but this line has one node name
`.connect` takes two node names (`.connect node1 node2`), but this line has 3 node names
`.connect` takes two node names (`.connect node1 node2`), but this line has a first word that is not a node name (a `key=value`, a quoted text, …)
`.connect` takes two node names (`.connect node1 node2`), but this line has one node name and then a word that is not a node name (a `key=value`, a quoted text, …)
`.param a` has no value: the parameter is not defined. HSPICE rejects the deck (a syntax error)
"#;

#[test]
fn macro_keyword_in_messages() {
    // The keyword before a definition name, found from the file text
    // (for an error that `Files::build` reports).
    let file = ".subckt a x\n  .MACRO\tb x\n";
    let at = |name: &str| file.find(&format!("{name} x")).unwrap();
    assert_eq!(def_keyword(file, at("a")), "subckt");
    assert_eq!(def_keyword(file, at("b")), "macro");
    let msg = ParseErrorInner::NestingTooDeep {
        keyword: "macro",
        subckt: "b".to_owned(),
        limit: 256,
    }
    .to_string();
    assert_eq!(
        msg,
        "`.macro b` is nested deeper than 256 levels: its definition is skipped"
    );
}

/// The `Display` text of each kind of diagnostic (and of each wording
/// of the kinds whose text depends on their fields)
#[test]
fn display_text() {
    use ParseErrorInner as E;
    let lcr = &["l", "w"][..];
    let errors = [
        E::IO(io::Error::new(io::ErrorKind::NotFound, "No such file")),
        E::NoLibSection {
            path: "tests/lib.sp".into(),
            section: "tt".to_owned(),
        },
        E::Nom(ErrorKind::Char),
        E::StrayCond { keyword: "endif" },
        E::AfterElse { keyword: "elseif" },
        E::MissingEndif,
        E::Unknown(Span::new(1, 7, 1)),
        E::CircularDefinition(IndexMap::new(), 0),
        E::OrphanContinuation,
        E::DuplicateSubckt("inv".to_owned()),
        E::Unsupported("not yet".to_owned()),
        E::NonHspice("spectre".to_owned()),
        E::Internal("a task failed".to_owned()),
        E::Encrypted { lines: 3 },
        E::Encoding("not UTF-8".to_owned()),
        E::LoneCr { line: 4 },
        E::TitleIsElement,
        E::StrayEnds { keyword: "eom" },
        E::MissingEnds {
            keyword: "subckt",
            subckt: "inv".to_owned(),
        },
        E::MissingEnds {
            keyword: "macro",
            subckt: "inv".to_owned(),
        },
        E::TrailingText,
        E::AlterInSubckt,
        E::IncludeLimit("too deep".to_owned()),
        E::MissingUnprot,
        E::NestingTooDeep {
            keyword: "subckt",
            subckt: "inv".to_owned(),
            limit: 256,
        },
        E::PlusAfterTitle,
        E::LineInQuotes,
        E::NodeCount {
            element: "a MOSFET",
            want: "3 to 7",
            found: 2,
        },
        E::NoModel { element: "a diode" },
        E::NoSubcktName,
        E::TooManyValues {
            element: "a resistor",
            found: 3,
            names: &["tc1"],
            after: "its value",
        },
        E::TooManyValues {
            element: "a MOSFET",
            found: 9,
            names: lcr,
            after: "its model name",
        },
        E::ValueThenModel {
            element: "a resistor",
            model: "rmod".to_owned(),
            what: "rejects the line",
        },
        E::BadPositional {
            element: "a capacitor",
            token: "x".to_owned(),
            names: &["tc1", "tc2"],
        },
        E::DigitFirstModel {
            element: "a MOSFET",
            name: "5vnmos".to_owned(),
            or_number: true,
            after_value: false,
        },
        E::DigitFirstModel {
            element: "a `.model`",
            name: "5vnmos".to_owned(),
            or_number: false,
            after_value: false,
        },
        E::DigitFirstModel {
            element: "an inductor",
            name: "2umos".to_owned(),
            or_number: true,
            after_value: true,
        },
        E::DigitFirstModel {
            element: "a resistor",
            name: "2umos".to_owned(),
            or_number: true,
            after_value: true,
        },
        E::NotModelName {
            element: "an inductor",
            token: "10pF".to_owned(),
            digit_first: true,
        },
        E::NotModelName {
            element: "a resistor",
            token: "rmod-1".to_owned(),
            digit_first: false,
        },
        E::BadSource {
            element: "a voltage source",
            what: "the function comes first",
        },
        E::NoValue {
            element: "an inductor",
            key: "l",
        },
        E::BadValue {
            element: "a capacitor",
        },
        E::ConnectNodes {
            found: ConnectFound::Names(0),
        },
        E::ConnectNodes {
            found: ConnectFound::Names(1),
        },
        E::ConnectNodes {
            found: ConnectFound::Names(3),
        },
        E::ConnectNodes {
            found: ConnectFound::NotAName { after: 0 },
        },
        E::ConnectNodes {
            found: ConnectFound::NotAName { after: 1 },
        },
        E::ParamNoValue {
            name: "a".to_owned(),
        },
    ];
    let text: String = errors.iter().map(|e| format!("{e}\n")).collect();
    // (the text starts after the first line end of the raw string)
    assert_eq!(text, EXPECTED_DISPLAY[1..]);
}

/// A log line with colors: the codes around the file, the line number,
/// the marker, the label and the message, and around the files of a
/// cycle
#[test]
fn report_colors() {
    let top = FileId::Include {
        path: "tests/top.sp".into(),
    };
    let file = "R1 a b 1k\n";
    let err = ParseErrorInner::TrailingText.with(Some(Pos {
        start: 7,
        line_num: 1,
    }));
    let mut out = String::new();
    Report {
        err: &err,
        file_id: &top,
        file,
    }
    .write(&mut out, Styles::colored())
    .unwrap();
    let chain: IndexMap<FileId, Option<Pos>> = [(top.clone(), None)].into_iter().collect();
    let err = ParseErrorInner::CircularDefinition(chain, 0).with(None);
    Report {
        err: &err,
        file_id: &top,
        file,
    }
    .write(&mut out, Styles::colored())
    .unwrap();
    assert_eq!(
        out,
        "\nFile \u{1b}[95m\"tests/top.sp\"\u{1b}[0m, line \u{1b}[95m1\u{1b}[0m\nR1 a b 1k\n       \u{1b}[1;91m<-\u{1b}[0m\n\u{1b}[1;95mSyntaxError\u{1b}[0m: \u{1b}[95mtext after the end of the statement\u{1b}[0m\n\nFile \u{1b}[95m\"tests/top.sp\"\u{1b}[0m\n\u{1b}[1;95mCircularDefinition\u{1b}[0m: \u{1b}[95mDetect circular definition in File \"tests/top.sp\"\u{1b}[0m\n\u{1b}[1;91m * File \"tests/top.sp\"\u{1b}[0m\n     ↓\n\u{1b}[1;91m * File \"tests/top.sp\"\u{1b}[0m\n"
    );
}

/// The text of the log line of each kind of diagnostic, without colors
/// (the README shows these lines).
#[test]
fn report_text() {
    let top = FileId::Include {
        path: "tests/top.sp".into(),
    };
    let at = |file: &str, needle: &str, line_num: u32| Pos {
        start: file.find(needle).unwrap(),
        line_num,
    };
    let mut out = String::new();
    let mut push = |e: ParseError, file_id: &FileId, file: &str| {
        out.push_str(&plain_report(&e, file_id, file));
        out.push_str("----\n");
    };
    // an error with no position
    push(
        ParseError::from(io::Error::new(io::ErrorKind::NotFound, "No such file")),
        &top,
        "",
    );
    // an error on line 2, with the marker under its column
    let file = "* title\n.lib 'lib.sp' tt\n.end\n";
    push(
        ParseErrorInner::NoLibSection {
            path: "tests/lib.sp".into(),
            section: "tt".to_owned(),
        }
        .with(Some(at(file, "tt\n", 2))),
        &top,
        file,
    );
    // a warning that quotes the text of the file
    let file = ".params flag=1\n";
    let span = Span::new(1, 7, 1);
    push(
        ParseErrorInner::Unknown(span).with(Some(at(file, ".params", 1))),
        &top,
        file,
    );
    // syntax errors
    let file = "R1 a b 1k\n+ junk\n";
    push(
        ParseErrorInner::Nom(ErrorKind::Char).with(Some(at(file, "junk", 2))),
        &top,
        file,
    );
    push(
        ParseErrorInner::TrailingText.with(Some(at(file, "1k", 1))),
        &top,
        file,
    );
    push(
        ParseErrorInner::StrayCond { keyword: "endif" }.with(Some(at(file, "R1", 1))),
        &top,
        file,
    );
    // the other labels
    push(
        ParseErrorInner::Internal("a task failed".to_owned()).with(None),
        &top,
        file,
    );
    push(
        ParseErrorInner::Encrypted { lines: 3 }.with(None),
        &top,
        file,
    );
    push(ParseErrorInner::LoneCr { line: 1 }.with(None), &top, file);
    push(ParseErrorInner::TitleIsElement.with(None), &top, file);
    push(
        ParseErrorInner::DuplicateSubckt("inv".to_owned()).with(None),
        &top,
        file,
    );
    push(
        ParseErrorInner::IncludeLimit("too deep".to_owned()).with(None),
        &top,
        file,
    );
    // errors at the end of the input, with and without a last line end
    for file in ["R1 a b\n.if (1)", "R1 a b\n.if (1)\n"] {
        push(
            ParseErrorInner::MissingEndif.with(Some(Pos {
                start: file.len(),
                line_num: 2,
            })),
            &top,
            file,
        );
    }
    // a position past the end of the text: no line is quoted
    push(
        ParseErrorInner::MissingUnprot.with(Some(Pos {
            start: 99,
            line_num: 7,
        })),
        &top,
        "x\n",
    );
    // the include chain of a cycle: the file that comes again is starred
    let file = "* inc2\n.lib 'lib.sp' pre_layout\n";
    let chain: IndexMap<FileId, Option<Pos>> = [
        (
            top.clone(),
            Some(Pos {
                start: 0,
                line_num: 6,
            }),
        ),
        (
            FileId::Include {
                path: "tests/inc/inc2.sp".into(),
            },
            Some(Pos {
                start: 0,
                line_num: 2,
            }),
        ),
        (
            FileId::Section {
                path: "tests/lib.sp".into(),
                section: "pre_layout".to_owned(),
            },
            None,
        ),
    ]
    .into_iter()
    .collect();
    let inc2 = chain.get_index(1).unwrap().0.clone();
    push(
        ParseErrorInner::CircularDefinition(chain, 1).with(Some(at(file, "pre_layout", 2))),
        &inc2,
        file,
    );
    // a warning at a word inside its statement
    let file = ".param c=1 d e=2\n";
    push(
        ParseErrorInner::ParamNoValue {
            name: "d".to_owned(),
        }
        .with(Some(at(file, "d ", 1))),
        &top,
        file,
    );
    assert_eq!(out, EXPECTED_REPORTS);
}
