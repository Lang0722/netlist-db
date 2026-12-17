//! Quotes and line breaks in values: a `$` inside quotes, comment and blank
//! lines inside quotes or parentheses, and `+` lines.

use crate::common::load_text;
use crate::{approx, error_lines, golden, has_param, param, unresolved, value};
use netlist_query::{Level, Netlist, Page};

/// A `$` inside quotes is not the start of a comment: HSPICE rejects the
/// deck (golden `rcl_quoted_dollar`: a quoted R value that goes on on a `+`
/// line; `rcl_quoted_dollar_line`: a quoted `.param` value;
/// `dollar_elem_line`: a quoted R value on one line; `dollar_func_body`,
/// `dollar_override`). The value has no number, and the reason says so;
/// the text keeps the `$`. A `$` outside quotes still starts a comment.
#[test]
fn dollar_in_quotes() {
    let why = |net: &Netlist, path: &str| {
        let ep = net.resolve_element(path).unwrap();
        let r = param(&ep, "r");
        let why = unresolved(r).to_owned();
        assert!(why.contains("`$` inside quotes"), "{path}: {why}");
        assert!(why.contains("rejects the deck"), "{path}: {why}");
        r.chain.iter().map(|s| s.text.clone()).collect::<Vec<_>>()
    };
    let net = golden("rcl_quoted_dollar");
    why(&net, "r1");
    assert_eq!(value(&net, "r2", "r"), 3000.0);
    // the loader gives an Error for each such text, as HSPICE rejects the
    // deck
    assert_eq!(error_lines(&net, "quoted_dollar"), ["deck.sp:4"]);
    for (case, lines) in [
        ("rcl_quoted_dollar_line", &["deck.sp:3", "deck.sp:5"][..]),
        ("dollar_elem_line", &["deck.sp:4"]),
        ("dollar_func_body", &["deck.sp:2"]),
        ("dollar_override", &["deck.sp:7"]),
    ] {
        assert_eq!(error_lines(&golden(case), "quoted_dollar"), lines, "{case}");
    }
    let net = golden("rcl_quoted_dollar_line");
    why(&net, "r1");
    let chain = why(&net, "r2");
    assert!(chain.iter().any(|t| t == "rval*2 $ c"), "{chain:?}");
    let q = net.resolve_param("", "q").unwrap();
    assert!(unresolved(&q).contains("`$` inside quotes"), "{q:?}");
    // a quoted R value on one line, a function body, an `X`-line override
    why(&golden("dollar_elem_line"), "r1");
    why(&golden("dollar_func_body"), "r1");
    why(&golden("dollar_override"), "x1.rc");
    let ep = golden("dollar_override").resolve_element("x1").unwrap();
    assert!(unresolved(param(&ep, "w")).contains("`$` inside quotes"));
    // not probed: a `key=value` of an element and a source-function
    // argument follow the same rule
    let (_d, net) = load_text(
        "dollar_more",
        "* t
.param rval=2k f(x)='x*2 $ c'
.subckt cell a b w=1
rc a b w
.ends
v1 1 0 1
r1 1 0 'f(1)*1k'
x2 2 0 cell w='rval $ c'
r3 3 0 1k tc1='0.004 $ c'
v4 4 0 pwl(0 '0.3 $ c' 1n 1)
r5 5 0 rval $ c 'x'
r6 6 0 'rval*2' $ it's a comment
+ tc1=0.004
.end
",
    );
    why(&net, "r1");
    why(&net, "x2.rc");
    let ep = net.resolve_element("r3").unwrap();
    assert!(unresolved(param(&ep, "tc1")).contains("`$` inside quotes"));
    let ep = net.resolve_element("v4").unwrap();
    assert!(
        unresolved(param(&ep, "dc")).contains("`$` inside quotes"),
        "{ep:?}"
    );
    assert_eq!(value(&net, "r5", "r"), 2000.0);
    assert_eq!(value(&net, "r6", "r"), 4000.0);
    assert_eq!(value(&net, "r6", "tc1"), 0.004);
    // one Error for each text with a `$` inside quotes, and none for a
    // `$` comment
    assert_eq!(
        error_lines(&net, "quoted_dollar"),
        ["main.sp:2", "main.sp:8", "main.sp:9", "main.sp:10"]
    );
    // `$` comments that hold a `'` (golden `dollar_quote_comment`)
    assert!(error_lines(&golden("dollar_quote_comment"), "quoted_dollar").is_empty());
}

/// The reason of a text with a line that HSPICE does not join to it: a
/// line inside quotes that is not a `+` line, or a `*` comment line inside
/// open parentheses (see `line_breaks_in_quotes`).
fn line_break_why(net: &Netlist, path: &str, name: &str) {
    let ep = net.resolve_element(path).unwrap();
    let why = unresolved(param(&ep, name)).to_owned();
    assert!(
        why.contains("a line inside quotes that is not a `+` line")
            && why.contains("`*` comment line inside open parentheses"),
        "{path}: {why}"
    );
    assert!(why.contains("rejects the deck"), "{path}: {why}");
}

/// A `*` comment line inside quotes: HSPICE rejects the deck (golden
/// `quoted_cmtline`, `elem_unquoted_cmtline`: "string misses dexter
/// quotation mark"). The value has no number, the reason says so, and the
/// loader gives the Error `quoted_comment_line`. Outside quotes a `+` line
/// after a `*` comment line goes on with the statement (golden
/// `plus_after_cmtline`).
#[test]
fn comment_line_in_quotes() {
    let why = line_break_why;
    let net = golden("quoted_cmtline");
    why(&net, "r7", "r");
    assert_eq!(error_lines(&net, "quoted_comment_line"), ["deck.sp:4"]);
    // the text on one line, as the engine joins the lines of a statement
    // (the reason above names the comment line)
    let ep = net.resolve_element("r7").unwrap();
    let chain: Vec<&str> = param(&ep, "r")
        .chain
        .iter()
        .map(|s| s.text.as_str())
        .collect();
    assert_eq!(chain, ["a *5"]);
    assert_eq!(value(&net, "rc", "r"), 1000.0);
    // a `'` in the comment line: the parser rejects the line
    let net = golden("elem_unquoted_cmtline");
    assert_eq!(error_lines(&net, "trailing_text"), ["deck.sp:5"]);
    assert_eq!(value(&net, "re", "r"), 4000.0);
    // not probed: a `.param` value, a function body, a `.subckt` default,
    // an `X`-line override, a `key=value`, a quoted value that a later
    // `r=` replaces, a quoted TC1 and a quoted source argument
    let (_d, net) = load_text(
        "cmtline_more",
        "* t
.param a=2k
.param q='a
* c
+ *3'
.param f(x)='x
* c
+ *4k'
.subckt cell n1 n2 w='1k
* c
+ *6'
rc n1 n2 w
.ends
v1 1 0 1
r1 1 0 q
r2 1 0 'f(1)'
x1 1 0 cell
x2 1 0 cell w='a
* c
+ *7'
r3 1 0 1k tc1='0.004
* c
+ *1'
r5 1 0 'a
* c
+ *5' r=9k
r6 1 0 a '0.004
* c
+ *1' r=5k
r7 1 0 a '0.004
+ *1' r=5k
r8 1 0 'a
* it is
+ *2' $ it's
v9 9 0 PWL(0 '0.3
* c
+ *1' 1n 1)
.end
",
    );
    why(&net, "r1", "r");
    why(&net, "r2", "r");
    why(&net, "x1.rc", "r");
    why(&net, "x2.rc", "r");
    why(&net, "x2", "w");
    why(&net, "r3", "tc1");
    why(&net, "r5", "r");
    why(&net, "r6", "tc1");
    why(&net, "r8", "r");
    why(&net, "v9", "dc");
    assert_eq!(value(&net, "r3", "r"), 1000.0);
    assert_eq!(value(&net, "r6", "r"), 2000.0);
    // a quoted TC1 that goes on on a `+` line, with no comment line
    assert_eq!(value(&net, "r7", "tc1"), 0.004);
    assert_eq!(
        error_lines(&net, "quoted_comment_line"),
        [
            "main.sp:3",
            "main.sp:6",
            "main.sp:9",
            "main.sp:18",
            "main.sp:21",
            "main.sp:24",
            "main.sp:27",
            "main.sp:32",
            "main.sp:35"
        ]
    );
    assert_eq!(net.summary().errors, 9);
    // outside quotes, the `+` line after a comment line goes on with the
    // statement (golden `plus_after_cmtline`); a ` *` in an unquoted
    // `.param` value ends it (golden `unquoted_space`,
    // `unquoted_space_val`)
    let net = golden("plus_after_cmtline");
    assert_eq!(net.summary().errors, 0);
    assert_eq!(value(&net, "rp", "r"), 4000.0);
    let net = golden("unquoted_space");
    // HSPICE rejects the deck: `rc2` names `c2`
    assert_eq!(error_lines(&net, "undefined_param"), ["deck.sp:10"]);
    assert_eq!(net.summary().errors, 1);
    assert_eq!(value(&net, "rb2", "r"), 2000.0);
    let ep = net.resolve_element("rc2").unwrap();
    assert!(unresolved(param(&ep, "r")).contains("`c2`"), "{ep:?}");
}

/// Line breaks inside quotes and parentheses (the 8b-G probes). Inside
/// quotes, a line that is not a `+` line makes HSPICE reject the deck: a
/// blank line, a line with only spaces and a tab, and a `$` comment line
/// (golden `quoted_blank_line`, `quoted_blank_param`,
/// `quoted_spaces_param`, `quoted_spaces_elem`, `quoted_dollarline_param`,
/// `quoted_dollarline_elem`), as a `*` comment line does
/// (`quoted_cmtline`). The value has no number, the reason says so, and the
/// loader gives the Error `quoted_comment_line`. A `+` line with no text
/// there is passed over (`quoted_plus_empty_*`). Inside open parentheses
/// with no quotes, a blank line is passed over and a `*` comment line makes
/// HSPICE reject the deck (`paren_blank_call`, `paren_cmtline_call`: the
/// Error `paren_comment_line`), except in the argument list of a `.param`
/// function and in the parentheses of a source function
/// (`func_args_cmtline`, `paren_cmtline_pwl`).
#[test]
fn line_breaks_in_quotes() {
    for (case, path, line) in [
        ("quoted_blank_line", "r7", "deck.sp:4"),
        ("quoted_blank_param", "r1", "deck.sp:3"),
        ("quoted_spaces_param", "r1", "deck.sp:3"),
        ("quoted_spaces_elem", "r1", "deck.sp:4"),
        ("quoted_dollarline_param", "r1", "deck.sp:3"),
        ("quoted_dollarline_elem", "r1", "deck.sp:4"),
    ] {
        let net = golden(case);
        line_break_why(&net, path, "r");
        assert_eq!(error_lines(&net, "quoted_comment_line"), [line], "{case}");
        assert_eq!(net.summary().errors, 1, "{case}");
        assert_eq!(value(&net, "rc", "r"), 1000.0, "{case}");
    }
    let net = golden("paren_cmtline_call");
    line_break_why(&net, "rp", "r");
    assert_eq!(error_lines(&net, "paren_comment_line"), ["deck.sp:2"]);
    assert_eq!(net.summary().errors, 1);
    // the forms that HSPICE accepts load with no Error (their values are
    // in `golden_all_resistors` and `golden_sources`)
    for case in [
        "quoted_plus_empty_param",
        "quoted_plus_empty_elem",
        "quote_tail_param",
        "quote_tail_elem",
        "quoted_plus_pwl",
        "quoted_plus_tc",
        "kw_value_next_line",
        "paren_plus_call",
        "paren_blank_call",
        "paren_blank_args",
        "func_args_plus",
        "func_args_cmtline",
        "paren_plus_pwl",
        "paren_blank_pwl",
        "paren_cmtline_pwl",
        "plus_after_blank",
        "plus_after_cmtline",
    ] {
        let net = golden(case);
        let d = net.diagnostics(None, &Page::default()).unwrap();
        assert!(
            d.items.iter().all(|x| x.level != Level::Error),
            "{case}: {:?}",
            d.items
        );
    }
    // the PWL points of a quoted argument on a `+` line (golden
    // `quoted_plus_pwl`): the text on one line, with the quoted value whole
    let net = golden("quoted_plus_pwl");
    for (name, want) in [("v1", "0 '0.3 *1' 1n 1"), ("v2", "0 '0.3 *2' 1n 1")] {
        let ep = net.resolve_element(name).unwrap();
        let f = param(&ep, "pwl");
        assert_eq!(f.chain[0].text, want, "{name}");
    }
    // a quoted TC2 on `+` lines (golden `quoted_plus_tc`)
    let net = golden("quoted_plus_tc");
    for (name, tc2) in [("r1", 1e-5), ("r2", 2e-5)] {
        approx(value(&net, name, "r"), 2000.0);
        approx(value(&net, name, "tc1"), 0.004);
        approx(value(&net, name, "tc2"), tc2);
    }
    // the text after the closing quote is not used, and it is not TC1
    // (golden `quote_tail_elem`: `tc1` 0)
    let ep = golden("quote_tail_elem").resolve_element("r1").unwrap();
    assert!(!has_param(&ep, "tc1") && !has_param(&ep, "tc2"), "{ep:?}");
    // the text of `r=` at the end of a line, with its value on the next
    // `+` line (golden `kw_value_next_line`)
    let ep = golden("kw_value_next_line").resolve_element("r1").unwrap();
    let r = param(&ep, "r");
    assert_eq!((r.chain[0].text.as_str(), r.value), ("5k", Some(5000.0)));
    // not probed: a blank line or a line with only spaces inside quotes in
    // a function body, a `.subckt` default, an `X`-line override, an `r=`
    // value, a quoted TC1 and a quoted source argument (the reviewer deck
    // of the seventh review); a `*` comment line inside parentheses in an
    // element value and a function body; a `$` comment line and a blank
    // line inside parentheses, which are passed over
    let (_d, net) = load_text(
        "blank_more",
        "* t
.param a=2k
.param f(x)='x*

+ 3k'
.subckt cell n1 n2 w='1k

+ *3'
rc n1 n2 w
.ends
v1 1 0 1
r2 1 0 'f(1)'
x1 1 0 cell
x2 1 0 cell w='a

+ *4'
r4 1 0 r='a

+ *5'
r5 1 0 'a
   \t
+ *6'
r6 1 0 a '0.004

+ *1' r=5k
v2 2 0 PWL(0 '0.3

+ *1' 1n 1)
r7 1 0 max(1k,
* c
+ 3k)
.param g(x)=max(x,
* c
+ 1)
r8 1 0 'g(1)*1k'
.param p=max(1k,
$ c

+ 3k)
r9 1 0 p
r10 1 0 max(1k,
+ 3k) tc1=
+ 0.004
.end
",
    );
    for (path, name) in [
        ("r2", "r"),
        ("x1.rc", "r"),
        ("x2.rc", "r"),
        ("x2", "w"),
        ("r4", "r"),
        ("r5", "r"),
        ("r6", "tc1"),
        ("v2", "dc"),
        ("r7", "r"),
        ("r8", "r"),
    ] {
        line_break_why(&net, path, name);
    }
    assert_eq!(value(&net, "r6", "r"), 2000.0);
    assert_eq!(value(&net, "r9", "r"), 3000.0);
    assert_eq!(value(&net, "r10", "r"), 3000.0);
    assert_eq!(value(&net, "r10", "tc1"), 0.004);
    assert_eq!(
        error_lines(&net, "quoted_comment_line"),
        [
            "main.sp:3",
            "main.sp:6",
            "main.sp:14",
            "main.sp:17",
            "main.sp:20",
            "main.sp:23",
            "main.sp:26"
        ]
    );
    assert_eq!(
        error_lines(&net, "paren_comment_line"),
        ["main.sp:29", "main.sp:32"]
    );
    assert_eq!(net.summary().errors, 9);
}
