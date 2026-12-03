//! Tests of conditional values without quotes (`.param x=a>b?1:2`) in each
//! statement that reads `key=value`, and of the MOSFET sizes they give. What
//! HSPICE does with them is not measured: see `golden/NOTES.md`, "Choices not
//! probed".
use super::*;

/// The deck of the owner's forms and of each statement that reads
/// `key=value`
const DECK: &str = "* conditionals\n\
    .param a=1 b=2\n\
    .param x=a>b?1:2\n\
    .param y = a > b ? 10 : 20\n\
    .param z=(a>b)?100:200\n\
    .param w=a<b?3:4 v=5\n\
    .param n=a>b?1:a<b?2:3, t=!a\n\
    .param q='a>b?1000:2000'\n\
    .param s = a == b ? 1 : 2 $ a comment\n\
    .param u = a < b ? 7 : 8 * 2\n\
    .option scale = a<b?1:2\n\
    .model rm r tc1=a>b?1:2\n\
    .model nch nmos level=54 vth0 = a < b ? 0.3 : 0.4\n\
    .subckt sub p m k=a>b?7:8\n\
    r1 p m k\n\
    .ends\n\
    x1 1 0 sub\n\
    x2 1 0 sub k=a<b?70:80\n\
    x3 1 0 sub k = a < b ? 700 : 800 $ c\n\
    r6 1 0 r=a>b?1:2\n\
    r7 1 0 r = a < b ? 5k : 6k tc1=0\n\
    c1 1 0 c=a<b?1p:2p\n\
    v1 1 0 dc=a<b?1:2\n\
    e1 1 0 2 0 3 m=a>b?2:3\n\
    m1 d g s b nch l=a<b?1u:2u w = a < b ? 3u : 4u\n\
    m2 d g s b nch l=(a>b)?1u:2u w=1u\n";

/// Each statement that reads `key=value` reads the whole expression, with no
/// diagnostic, and the printed deck reads the same.
#[tokio::test]
async fn statements_read_conditional_values() {
    let (_dir, parsed, files) = parse_deck(&[("deck.sp", DECK)]).await;
    assert_eq!(diagnostics(&parsed), []);
    let (ast, has_err) = files.build(parsed);
    assert!(!has_err);
    let printed = format!("{ast}");
    for item in [
        "x='a>b?1:2'",
        "y='a > b ? 10 : 20'",
        "z='(a>b)?100:200'",
        "w='a<b?3:4'",
        "v=5.0000000e0",
        "n='a>b?1:a<b?2:3'",
        "t='!a'",
        "q='a>b?1000:2000'",
        "s='a == b ? 1 : 2'",
        // ` * 2` after an unquoted `.param` value is a comment (golden
        // `unquoted_space_val`)
        "u='a < b ? 7 : 8'",
        "scale='a<b?1:2'",
        "tc1='a>b?1:2'",
        "vth0='a < b ? 0.3 : 0.4'",
        ".SUBCKT sub p m k='a>b?7:8'",
        "x2 1 0 sub k='a<b?70:80'",
        "x3 1 0 sub k='a < b ? 700 : 800'",
        "r6 1 0 'a>b?1:2'",
        "r7 1 0 'a < b ? 5k : 6k' tc1=",
        "c1 1 0 'a<b?1p:2p'",
        "v1 1 0 'a<b?1:2'",
        "e1 1 0 2 0 3.0000000e0 m='a>b?2:3'",
        "m1 d g s b nch l='a<b?1u:2u' w='a < b ? 3u : 4u'",
        "m2 d g s b nch l='(a>b)?1u:2u'",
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
        [3, 4, 6, 7, 8, 9, 12].map(|line| diag("Trailing", line))
    );
    let (ast, _) = files.build(parsed);
    let printed = format!("{ast}");
    // `.param keep = a >= b` defines `keep` and `>`, as before
    assert!(printed.contains("keep='a' >='b'"), "{printed}");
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

/// The model selector evaluates the values, also at the top of an `.if`
/// block, and an unquoted conditional chooses the bin.
#[tokio::test]
async fn conditionals_choose_the_bin() {
    let text = "* bins\n\
        .param long=1 short=0\n\
        .param ll = long > 0 ? 2u : 0.5u\n\
        .param ww=short>0?0.5u:2u\n\
        .model nch.1 nmos level=54 lmin=1u lmax=10u wmin=1u wmax=10u\n\
        .model nch.2 nmos level=54 lmin=0.1u lmax=1u wmin=1u wmax=10u\n\
        .subckt inv d g s b sel=1 lx=sel>0?0.5u:2u\n\
        m1 d g s b nch l=lx w=ww\n\
        m2 d g s b nch l = sel < 1 ? 0.5u : 2u w=ww\n\
        .if (sel == 1)\n\
        m3 d g s b nch l=sel==1?0.5u:2u w=2u\n\
        .else\n\
        m4 d g s b nch l=sel!=1?0.5u:2u w=2u\n\
        .endif\n\
        .ends\n\
        m0 d g s b nch l=ll w=ww\n\
        x1 d g s b inv\n\
        x2 d g s b inv sel = long > short ? 0 : 1\n";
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
