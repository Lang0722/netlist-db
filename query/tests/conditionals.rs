//! Conditional values without quotes (`.param x=a>b?1:2`, `.param y =
//! a>b?10:20`): the query tool gives their values and chains with the
//! definition text as written, and no caveat or diagnostic that a quoted
//! value would not have. HSPICE P-2019.06 reads them with no space (decks
//! `ut_*`, `ut2_*` and `ut3_*` of `scripts/hspice_kit/unquoted_ternary/`).

mod common;

use common::{all_diags, load_text};
use netlist_query::{Netlist, Resolved};

const DECK: &str = "* conditionals\n\
    .param a=1 b=2\n\
    .param x=a>b?1k:2k\n\
    .param y = a>b?10k:20k\n\
    .param z=(a>b)?100:200\n\
    .param w=a<b?3k:4k v=5k\n\
    .param n=a>b?1:a<b?2:3, t=!a\n\
    .param q='a>b?1000:2000'\n\
    .param s = a==b?1:2 $ a comment\n\
    .param u = a<b?7:8 * 2\n\
    .param f=a>b?max(a,b):min(a,b)\n\
    .subckt sub p m k=a>b?7:8\n\
    r1 p m k\n\
    .ends\n\
    x1 1 0 sub\n\
    x2 1 0 sub k=a<b?70:80\n\
    x3 1 0 sub k = a<b?700:800 $ c\n\
    r6 1 0 r='a>b?1:2'\n\
    r7 1 0 r = 6k>1k tc1=0\n\
    r8 1 0 r=1k m = 2==1k?1:2\n\
    c1 1 0 c='a<b?1p:2p'\n\
    v1 1 0 dc='a<b?1:2'\n\
    .end\n";

/// The value of `r` and the texts of its chain, and no caveat.
fn plain(r: &Resolved) -> (f64, Vec<String>) {
    assert!(r.caveats.is_empty(), "{r:?}");
    assert!(r.unresolved.is_none(), "{r:?}");
    let texts = r.chain.iter().map(|s| s.text.clone()).collect();
    (r.value.unwrap(), texts)
}

fn param(net: &Netlist, scope: &str, name: &str) -> (f64, Vec<String>) {
    plain(&net.resolve_param(scope, name).unwrap())
}

fn elem(net: &Netlist, path: &str, name: &str) -> (f64, Vec<String>) {
    let ep = net.resolve_element(path).unwrap();
    assert!(ep.caveats.is_empty(), "{ep:?}");
    plain(ep.params.iter().find(|p| p.name == name).unwrap())
}

fn texts(t: &[&str]) -> Vec<String> {
    t.iter().map(|s| (*s).to_owned()).collect()
}

#[test]
fn values_chains_and_no_caveats() {
    let (_deck, net) = load_text("conditionals", DECK);
    let codes: Vec<_> = all_diags(&net).into_iter().map(|d| d.code).collect();
    assert_eq!(codes, ["title_line"]);
    for (name, value, chain) in [
        ("x", 2e3, &["a>b?1k:2k", "1", "2"][..]),
        ("y", 2e4, &["a>b?10k:20k", "1", "2"]),
        ("z", 200.0, &["(a>b)?100:200", "1", "2"]),
        ("w", 3e3, &["a<b?3k:4k", "1", "2"]),
        ("v", 5e3, &["5k"]),
        ("n", 2.0, &["a>b?1:a<b?2:3", "1", "2"]),
        ("t", 0.0, &["!a", "1"]),
        ("q", 2e3, &["a>b?1000:2000", "1", "2"]),
        ("s", 2.0, &["a==b?1:2", "1", "2"]),
        // ` * 2` after an unquoted `.param` value is a comment (golden
        // `unquoted_space_val`)
        ("u", 7.0, &["a<b?7:8", "1", "2"]),
        ("f", 1.0, &["a>b?max(a,b):min(a,b)", "1", "2"]),
    ] {
        assert_eq!(param(&net, "", name), (value, texts(chain)), "{name}");
    }
    assert_eq!(param(&net, "x1", "k"), (8.0, texts(&["a>b?7:8", "1", "2"])));
    assert_eq!(
        param(&net, "x2", "k"),
        (70.0, texts(&["a<b?70:80", "1", "2"]))
    );
    let x3 = texts(&["a<b?700:800", "1", "2"]);
    assert_eq!(param(&net, "x3", "k"), (700.0, x3.clone()));
    assert_eq!(elem(&net, "x3", "k"), (700.0, x3));
    assert_eq!(
        elem(&net, "x3.r1", "r"),
        (700.0, texts(&["k", "a<b?700:800", "1", "2"]))
    );
    // an element line other than `X` reads a conditional in quotes, and a
    // word that starts with a number as that number (deck `ut3_r_number`)
    assert_eq!(elem(&net, "r6", "r"), (2.0, texts(&["a>b?1:2", "1", "2"])));
    assert_eq!(elem(&net, "r7", "r").0, 6e3);
    assert_eq!(elem(&net, "r7", "tc1"), (0.0, texts(&["0"])));
    assert_eq!(
        elem(&net, "c1", "c"),
        (1e-12, texts(&["a<b?1p:2p", "1", "2"]))
    );
    assert_eq!(elem(&net, "v1", "dc"), (1.0, texts(&["a<b?1:2", "1", "2"])));
}

/// The `==` of a conditional is not a `key=`: the `r=1k` of `r8` keeps its
/// text as written, and `m` is the number at its start.
#[test]
fn equality_is_not_a_key() {
    let (_deck, net) = load_text("conditionals_eq", DECK);
    assert_eq!(elem(&net, "r8", "r"), (1e3, texts(&["1k"])));
    assert_eq!(elem(&net, "r8", "m").0, 2.0);
}

/// On an element line other than `X`, HSPICE reads a conditional value
/// without quotes as one word: a name that is not defined (decks
/// `ut2_r_key`, `f24_hx_60`, `ut2_m_names_paren`), so it stops, or the
/// number at its start (`ut3_r_number`, `f24_hx_53`, `f24_hx_54`,
/// `f24_hx_59`). The query tool gives the Error `trailing_text` for the
/// first, and the element is not there.
#[test]
fn element_lines_read_one_word() {
    let text = "* element lines\n\
        .param a=1 b=2 k=2u j=3u\n\
        .model nch nmos level=54\n\
        rx 1 0 r=a<b?1k:2k\n\
        m1 d g 0 0 nch l=1u w=k?j:1\n\
        m2 d g 0 0 nch l=1u w=(k>j)?j:k\n\
        r3 1 0 r=2k<3k?4k:5k\n\
        r4 1 0 r=6k>1k\n\
        m4 d g 0 0 nch l=1u w=2<3\n\
        m5 d g 0 0 nch l=1u w=2>3\n\
        m6 d g 0 0 nch l=1u w=2?3:4\n\
        .end\n";
    let (_deck, net) = load_text("conditionals_elements", text);
    let lines: Vec<_> = all_diags(&net)
        .into_iter()
        .filter(|d| d.code == "trailing_text")
        .map(|d| d.loc.unwrap().line)
        .collect();
    assert_eq!(lines, [4, 5, 6]);
    for path in ["rx", "m1", "m2"] {
        assert!(net.resolve_element(path).is_err(), "{path}");
    }
    assert_eq!(elem(&net, "r3", "r").0, 2e3);
    assert_eq!(elem(&net, "r4", "r").0, 6e3);
    for path in ["m4", "m5", "m6"] {
        assert_eq!(elem(&net, path, "w").0, 2.0, "{path}");
    }
}

/// A text that is not a conditional as a whole is skipped with the load
/// error that it gave before. An operator after a space is such a text:
/// HSPICE rejects it (decks `ut_space_all`, `ut_paren_cond`,
/// `ut2_ge_space`, `ut3_x_space`). `.param ne = c != d` gives `c`
/// (`ut3_ne_space`).
#[test]
fn texts_that_stay_errors() {
    let text = "* errors\n\
        .param a=1 b=2 c=3 d=4\n\
        .param e1 = a > b ? c * 2 : d\n\
        .param e2 = a > b ?\n\
        + 10 : 20\n\
        .param e3=a>b?'x':d\n\
        .param e4 = c >= d\n\
        .param e5 = a > b ? 1k : 2k\n\
        .param e6 = (a < b) ? 3k : 4k\n\
        .subckt cell n1 n2 k=1k\n\
        rc n1 n2 k\n\
        .ends\n\
        x3 1 0 cell k = a > b ? 7k : 8k\n\
        .param ne = c != d\n\
        .end\n";
    let (_deck, net) = load_text("conditionals_errors", text);
    let lines: Vec<_> = all_diags(&net)
        .into_iter()
        .filter(|d| d.code == "trailing_text")
        .map(|d| d.loc.unwrap().line)
        .collect();
    assert_eq!(lines, [3, 4, 6, 7, 8, 9, 13]);
    for name in ["e1", "e2", "e3", "e4", "e5", "e6"] {
        assert!(net.resolve_param("", name).is_err(), "{name}");
    }
    assert!(net.resolve_element("x3.rc").is_err());
    assert_eq!(param(&net, "", "ne"), (3.0, texts(&["c", "3"])));
}

/// A comparison in the `?` part of a conditional value without quotes is
/// an error, and the parameter has no value: HSPICE rejects
/// `y=a<b?c>d?4k:5k:6k` and `y=a<b?c>d:6` (decks `ut2_nested_nospace`,
/// `ut3_then_compare`). It reads a conditional with no comparison there,
/// and one in parentheses (`ut3_then_nested_q`, `ut2_nested_then_paren`).
#[test]
fn no_comparison_in_a_question_part() {
    let text = "* question part\n\
        .param a=1 b=2 c=3 d=4 e=1\n\
        .param y1=a<b?c>d?4k:5k:6k\n\
        .param y2=a<b?c>d:6\n\
        .param y3=a<b?e?4k:5k:6k\n\
        .param y4=a<b?(c>d?4k:5k):6k\n\
        .end\n";
    let (_deck, net) = load_text("conditionals_question_part", text);
    let lines: Vec<_> = all_diags(&net)
        .into_iter()
        .filter(|d| d.code == "trailing_text")
        .map(|d| d.loc.unwrap().line)
        .collect();
    assert_eq!(lines, [3, 4]);
    for name in ["y1", "y2"] {
        assert!(net.resolve_param("", name).is_err(), "{name}");
    }
    assert_eq!(param(&net, "", "y3").0, 4e3);
    assert_eq!(param(&net, "", "y4").0, 5e3);
}
