//! Tests of conditional values without quotes (`.param x=a>b?1:2`) in each
//! statement that reads `key=value`, and of the MOSFET sizes they give.
//! HSPICE P-2019.06 reads them with no space (decks `ut_*`, `ut2_*` and
//! `ut3_*` of `scripts/hspice_kit/unquoted_ternary/`; see the module doc of
//! `parser::tokens::values`).
use super::*;

/// The deck of each statement that reads `key=value`
const DECK: &str = "* conditionals\n\
    .param a=1 b=2\n\
    .param x=a>b?1:2\n\
    .param y = a>b?10:20\n\
    .param z=(a>b)?100:200\n\
    .param w=a<b?3:4 v=5\n\
    .param n=a>b?1:a<b?2:3, t=!a\n\
    .param q='a>b?1000:2000'\n\
    .param s=a==b?1:2 $ a comment\n\
    .param u=a<b?7:8 * 2\n\
    .option scale = a<b?1:2\n\
    .model rm r tc1=a>b?1:2\n\
    .model nch nmos level=54 vth0=a<b?0.3:0.4\n\
    .subckt sub p m k=a>b?7:8\n\
    r1 p m k\n\
    .ends\n\
    x1 1 0 sub\n\
    x2 1 0 sub k=a<b?70:80\n\
    x3 1 0 sub k = a<b?700:800 $ c\n\
    r6 1 0 r='a>b?1:2'\n\
    m1 d g s b nch l='a<b?1u:2u' w=1u\n";

/// Each statement that reads `key=value` reads the whole expression, with no
/// diagnostic, and the printed deck reads the same. (An element line other
/// than `X` reads one in quotes only: see
/// [`element_lines_read_one_word`].)
#[tokio::test]
async fn statements_read_conditional_values() {
    let (_dir, parsed, files) = parse_deck(&[("deck.sp", DECK)]).await;
    assert_eq!(diagnostics(&parsed), []);
    let (ast, has_err) = files.build(parsed);
    assert!(!has_err);
    let printed = format!("{ast}");
    for item in [
        "x='a>b?1:2'",
        // (spaces around the `=` only: deck `ut2_space_around_eq`)
        "y='a>b?10:20'",
        "z='(a>b)?100:200'",
        "w='a<b?3:4'",
        "v=5.0000000e0",
        "n='a>b?1:a<b?2:3'",
        "t='!a'",
        "q='a>b?1000:2000'",
        "s='a==b?1:2'",
        // ` * 2` after an unquoted `.param` value is a comment (golden
        // `unquoted_space_val`)
        "u='a<b?7:8'",
        "scale='a<b?1:2'",
        "tc1='a>b?1:2'",
        "vth0='a<b?0.3:0.4'",
        ".SUBCKT sub p m k='a>b?7:8'",
        "x2 1 0 sub k='a<b?70:80'",
        "x3 1 0 sub k='a<b?700:800'",
        "r6 1 0 'a>b?1:2'",
        "m1 d g s b nch l='a<b?1u:2u'",
    ] {
        assert!(printed.contains(item), "{item} not in:\n{printed}");
    }
    // the printed deck reads the same
    let text = format!("* printed\n{printed}\n");
    let (_dir, parsed, files) = parse_deck(&[("deck.sp", &text)]).await;
    assert_eq!(diagnostics(&parsed), []);
    let (again, _) = files.build(parsed);
    assert_eq!(format!("{again}"), printed);
}

/// A text that is not a conditional as a whole gives the error that it gave
/// before; the forms that were read before are read as before.
#[tokio::test]
async fn texts_that_stay_errors() {
    let text = "* errors\n\
        .param a=1 b=2 c=3 d=4\n\
        .param e1 = a > b ? c * 2 : d\n\
        .param e2 = a > b ?\n\
        + 10 : 20\n\
        .param e3=a>b?'x':d\n\
        .param e4 = a > b\n\
        .param e5=a>b?1\n\
        .param e6=a>b?\n\
        + 1:2\n\
        .param keep = a >= b\n\
        r1 1 0 a>b?1:2\n\
        m1 d g s b n l=a > b w=1u\n\
        m2 d g s b n l=(2u + 3u) w=1u\n";
    let (_dir, parsed, files) = parse_deck(&[("deck.sp", text)]).await;
    assert_eq!(
        diagnostics(&parsed),
        // (an R value in its place is not a `key=value`: not read)
        [3, 4, 6, 7, 8, 9, 11, 12].map(|line| diag("Trailing", line))
    );
    let (ast, _) = files.build(parsed);
    let printed = format!("{ast}");
    // `.param keep = a >= b` is an error: HSPICE rejects `>=` after a
    // space (deck `ut2_ge_space`)
    assert!(!printed.contains("keep"), "{printed}");
    // on an M line, `>` and `b` are words after `l=a`, and `(` and `)` only
    // separate words (decks `gx_*`, `hx_*`)
    assert!(
        printed.contains("m1 d g s b n l='a' '>' 'b' w="),
        "{printed}"
    );
    assert!(
        printed.contains("m2 d g s b n l=2.0000000e-6 OFF 3.0000000e-6"),
        "{printed}"
    );
}

/// HSPICE rejects an operator of a conditional value after a space, on
/// `.param`, `.subckt` and `X` lines (decks `ut_space_qc`, `ut_space_all`,
/// `ut_logic_ops`, `ut_nested`, `ut_paren_cond`, `ut_then_key`,
/// `ut_subckt_x`, `ut_eq_sep`, `ut_arith_space`, `ut2_ge_space`,
/// `ut3_le_space`, `ut3_and_space`, `ut3_or_space`, `ut3_not_space`,
/// `ut3_colon_space`, `ut3_x_space`): each such statement is an error, and
/// it gives no value. `!=` after a space is not an error (`ut3_ne_space`).
#[tokio::test]
async fn an_operator_after_a_space_is_an_error() {
    let text = "* spaces\n\
        .param a=1 b=2 c=3 d=4 z0=0\n\
        .param s1=a>b ? 1k : 2k\n\
        .param s2 = a > b ? 1k : 2k\n\
        .param s3 = a < b && ! z0 ? 7k : 8k\n\
        .param s4 = a > b ? 1k : c > d ? 2k : 7k\n\
        .param s5 = (a < b) ? 3k : 4k\n\
        .param s6 = a < b ? 4k : 5k w=6k\n\
        .param s7 = a == b ? 3k : 4k\n\
        .param s8 = c >= d\n\
        .param s9 = c <= d\n\
        .param s10 = c && d\n\
        .param s11 = c || d\n\
        .param s12 = c ! d\n\
        .param s13 = c : d\n\
        .param s14 = a<b? 3k :4k\n\
        .param s15 = a > b ? c : d * 2\n\
        .subckt cell n1 n2 k = a < b ? 3k : 4k\n\
        rc n1 n2 k\n\
        .ends\n\
        .subckt cell2 n1 n2 k=1k\n\
        rc n1 n2 k\n\
        .ends\n\
        x3 1 0 cell2 k = a > b ? 7k : 8k\n\
        .param ne = c != d\n";
    let (_dir, parsed, files) = parse_deck(&[("deck.sp", text)]).await;
    let lines = (3..=18).chain([24]).map(|line| diag("Trailing", line));
    assert_eq!(diagnostics(&parsed), lines.collect::<Vec<_>>());
    let (ast, _) = files.build(parsed);
    let printed = format!("{ast}");
    for n in 1..=15 {
        assert!(!printed.contains(&format!("s{n}=")), "s{n}: {printed}");
    }
    assert!(!printed.contains("x3"), "{printed}");
    // `ne` is `c`, and ` != d` a parameter `!`, as before
    assert!(printed.contains("ne='c' !='d'"), "{printed}");
}

/// `.option` and `.model` lines reject an operator after a space as the
/// probed lines do (not probed): the statement is an error. Without a
/// space, they read the conditional value.
#[tokio::test]
async fn option_and_model_lines_follow() {
    let text = "* option and model\n\
        .param a=1 b=2\n\
        .option o1 = a > b\n\
        .option o2 = a<b ? 1 : 2\n\
        .option o3 = a || b\n\
        .option o4 = a ! b\n\
        .option o5 = a : b\n\
        .model m1 nmos level=54 vth0 = a > b ? 0.3 : 0.4\n\
        .model m2 nmos level=54 vth0 = a >= b\n\
        .option o6=a<b?1:2 post\n\
        .model m3 nmos level=54 vth0=a<b?0.3:0.4\n";
    let (_dir, parsed, files) = parse_deck(&[("deck.sp", text)]).await;
    let lines = (3..=9).map(|line| diag("Trailing", line));
    assert_eq!(diagnostics(&parsed), lines.collect::<Vec<_>>());
    let (ast, _) = files.build(parsed);
    let printed = format!("{ast}");
    for item in ["o6='a<b?1:2'", "vth0='a<b?0.3:0.4'"] {
        assert!(printed.contains(item), "{item} not in:\n{printed}");
    }
    for name in ["o1", "o2", "o3", "o4", "o5", "m1 ", "m2 "] {
        assert!(!printed.contains(name), "{name}: {printed}");
    }
}

/// On an element line other than `X`, HSPICE reads a conditional value
/// without quotes as one word. A word that starts with a number is that
/// number (decks `ut3_r_number`, `f24_hx_53`, `f24_hx_54`, `f24_hx_59`).
/// Any other word is a name that is not defined, and HSPICE stops (decks
/// `ut2_r_key`, `f24_hx_60`, `ut2_m_names_paren`): the line is an error,
/// and it is skipped. R and M lines were probed; the others follow.
#[tokio::test]
async fn element_lines_read_one_word() {
    let text = "* element lines\n\
        .param a=1 b=2 k=2u j=3u\n\
        r1 1 0 r=a<b?1k:2k\n\
        r2 1 0 r=a<b?5k:6k tc1=0\n\
        c1 1 0 c=a<b?1p:2p\n\
        l1 1 0 l=!a\n\
        v1 1 0 dc=a<b?1:2\n\
        i1 1 0 ac=a<b?1:2\n\
        e1 1 0 2 0 3 m=a>b?2:3\n\
        d1 1 0 dmod area=a&&b\n\
        q1 1 2 0 qmod area=a||b\n\
        m1 d g 0 0 nch l=1u w=k?j:1\n\
        m2 d g 0 0 nch l=1u w=(k>j)?j:k\n\
        m3 d g 0 0 nch l=a==b?1u:2u w=1u\n\
        k1 l7 l8 k=a<b?0.5:0.6\n\
        r3 1 0 r=2k<3k?4k:5k\n\
        r4 1 0 r=6k>1k\n\
        m4 d g 0 0 nch l=1u w=2<3\n\
        m5 d g 0 0 nch l=1u w=2>3\n\
        m6 d g 0 0 nch l=1u w=2?3:4\n\
        r5 1 0 r='a<b?1k:2k'\n\
        r6 1 0 r=(a<b?7k:8k)\n";
    let (_dir, parsed, files) = parse_deck(&[("deck.sp", text)]).await;
    let errors = (3..=15).map(|line| diag("Trailing", line));
    assert_eq!(diagnostics(&parsed), errors.collect::<Vec<_>>());
    let (ast, _) = files.build(parsed);
    let printed = format!("{ast}");
    for item in [
        "r3 1 0 2.0000000e3",
        "r4 1 0 6.0000000e3",
        "m4 d g 0 0 nch l=1.0000000e-6 w=2.0000000e0",
        "m5 d g 0 0 nch l=1.0000000e-6 w=2.0000000e0",
        "m6 d g 0 0 nch l=1.0000000e-6 w=2.0000000e0",
        "r5 1 0 'a<b?1k:2k'",
        "r6 1 0 '(a<b?7k:8k)'",
    ] {
        assert!(printed.contains(item), "{item} not in:\n{printed}");
    }
    assert!(printed.contains("\nr3 "), "{printed}");
    for name in [
        "r1", "r2", "c1", "l1", "v1", "i1", "e1", "d1", "q1", "m1", "m2", "m3", "k1",
    ] {
        assert!(
            !printed.contains(&format!("\n{name} ")),
            "{name}: {printed}"
        );
    }
}

/// The model selector evaluates the values, also at the top of an `.if`
/// block, and an unquoted conditional chooses the bin.
#[tokio::test]
async fn conditionals_choose_the_bin() {
    let text = "* bins\n\
        .param long=1 short=0\n\
        .param ll = long>0?2u:0.5u\n\
        .param ww=short>0?0.5u:2u\n\
        .model nch.1 nmos level=54 lmin=1u lmax=10u wmin=1u wmax=10u\n\
        .model nch.2 nmos level=54 lmin=0.1u lmax=1u wmin=1u wmax=10u\n\
        .subckt inv d g s b sel=1 lx=sel>0?0.5u:2u\n\
        m1 d g s b nch l=lx w=ww\n\
        .param l2=sel<1?0.5u:2u l3=sel==1?0.5u:2u l4=sel!=1?0.5u:2u\n\
        m2 d g s b nch l=l2 w=ww\n\
        .if (sel == 1)\n\
        m3 d g s b nch l=l3 w=2u\n\
        .else\n\
        m4 d g s b nch l=l4 w=2u\n\
        .endif\n\
        .ends\n\
        m0 d g s b nch l=ll w=ww\n\
        x1 d g s b inv\n\
        x2 d g s b inv sel = long>short?0:1\n";
    let rows: Vec<_> = deck_rows(text)
        .await
        .into_iter()
        .map(|(path, model, l, w, _)| (path, model, l, w))
        .collect();
    let row = |p: &str, m: &str, l: f64| (p.to_owned(), m.to_owned(), l, 2.0);
    assert_eq!(
        rows,
        [
            row("m0", "nch.1", 2.0),
            row("x1.m1", "nch.2", 0.5),
            row("x1.m2", "nch.1", 2.0),
            row("x1.m3", "nch.2", 0.5),
            row("x2.m1", "nch.1", 2.0),
            row("x2.m2", "nch.2", 0.5),
            row("x2.m4", "nch.2", 0.5),
        ]
    );
}
