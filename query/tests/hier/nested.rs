//! Nested definitions: which definition an `X` line binds to on each instance
//! path (the nearest instance ancestor, then the text parents), `top=` a
//! nested definition, and the bindings that only imagined instances of unused
//! definitions would give.

use crate::common::{all_diags, all_page, expected, load, load_text, repo, with_code};
use crate::{binds, copies, expanded, info, load_top, problems, row};
use netlist_query::Level;

#[test]
fn golden_nested_def() {
    let net = load(repo("golden/cases/nested_def/deck.sp"));
    assert_eq!(copies(&net, "cell"), Some(1));
    assert_eq!(copies(&net, "outer>cell"), Some(2));
    assert_eq!(copies(&net, "outer>deep"), Some(1));
    assert_eq!(copies(&net, "outer"), Some(1));
    assert_eq!(info(&net, "x1.xc.rc").def, "outer>cell");
    assert_eq!(info(&net, "x1.xd.xc.rc").def, "outer>cell");
    assert_eq!(info(&net, "x2.rc").def, "cell");
    assert_eq!(info(&net, "x1.xc").binds_to.as_deref(), Some("outer>cell"));
    assert_eq!(info(&net, "x1.xc").callee.as_deref(), Some("cell"));
    assert_eq!(info(&net, "x2").binds_to.as_deref(), Some("cell"));
}

#[test]
fn golden_nested_def_dynamic() {
    let net = load(repo("golden/cases/nested_def_dynamic/deck.sp"));
    // the one `xc` line of `deep2` gives 1 copy of the top-level `cell`
    // (under x2) and 2 copies of `outer`'s `cell` (under x1)
    assert_eq!(copies(&net, "cell"), Some(1));
    assert_eq!(copies(&net, "outer>cell"), Some(2));
    assert_eq!(copies(&net, "deep2"), Some(3));
    assert_eq!(copies(&net, "mid"), Some(1));
    assert_eq!(info(&net, "x1.xd.xc.rc").def, "outer>cell");
    assert_eq!(info(&net, "x1.xm.xd.xc.rc").def, "outer>cell");
    assert_eq!(info(&net, "x2.xc.rc").def, "cell");
    assert_eq!(
        info(&net, "x1.xd.xc").binds_to.as_deref(),
        Some("outer>cell")
    );
    assert_eq!(info(&net, "x2.xc").binds_to.as_deref(), Some("cell"));
    // `xc` in `deep2` calls both definitions, one X line each
    assert_eq!(row(&net, "cell").x_lines, Some(1));
    assert_eq!(row(&net, "outer>cell").x_lines, Some(1));
    let top = net.instances_of("cell", &all_page()).unwrap();
    assert_eq!(top.total, 1);
    assert_eq!(top.items[0].parent, "deep2");
    assert_eq!(top.items[0].copies, Some(1));
    let nested = net.instances_of("outer>cell", &all_page()).unwrap();
    assert_eq!(nested.total, 1);
    assert_eq!(nested.items[0].copies, Some(2));
    let s = net.summary();
    assert_eq!(expanded(&net, "resistor"), 3);
    assert_eq!(s.expanded_instances, Some(8));
    // `nested_def_reach`: the nearest instance ancestor wins over the text
    // parent, and a name with no top-level definition resolves under an
    // instance of the definition that nests it (more in
    // `golden_nested_def_reach`)
    let reach = load(repo("golden/cases/nested_def_reach/deck.sp"));
    assert_eq!(info(&reach, "x1.xu.xd.xc.rc").def, "u>cell");
    assert_eq!(
        info(&reach, "x1.xt.xn").binds_to.as_deref(),
        Some("outer>only")
    );
    // the children of `deep2` name both bindings
    let deep2 = net.subckt_info("deep2", &all_page()).unwrap();
    assert_eq!(deep2.children.len(), 1);
    assert_eq!(deep2.children[0].subckt, "cell");
    assert_eq!(deep2.children[0].x_lines, 1);
    assert_eq!(binds(&deep2.children[0]), ["cell", "outer>cell"]);
    assert!(with_code(&net, "unresolved_subckt").is_empty());
}

#[test]
fn golden_nested_def_reach() {
    let net = load(repo("golden/cases/nested_def_reach/deck.sp"));
    // the nearest instance ancestor (`u`) wins over the text parent
    // (`outer`) of `deep`
    assert_eq!(info(&net, "x1.xu.xd.xc.rc").def, "u>cell");
    assert_eq!(
        info(&net, "x1.xu.xd").binds_to.as_deref(),
        Some("outer>deep")
    );
    // `only` exists only nested in `outer`: it resolves under x1.xt
    assert_eq!(
        info(&net, "x1.xt.xn").binds_to.as_deref(),
        Some("outer>only")
    );
    assert_eq!(info(&net, "x1.xt.xn.ro").def, "outer>only");
    assert_eq!(copies(&net, "u>cell"), Some(1));
    assert_eq!(copies(&net, "outer>cell"), Some(0));
    assert_eq!(copies(&net, "outer>only"), Some(1));
    assert_eq!(copies(&net, "t"), Some(1));
    // the deck has no path where `only` is missing
    assert!(
        with_code(&net, "unresolved_subckt").is_empty(),
        "{:#?}",
        all_diags(&net)
    );
    assert_eq!(net.summary().expanded_instances, Some(6));
}

#[test]
fn top_nested_definition_sees_its_text_parents() {
    // a choice (golden/NOTES.md, "Choices not probed"): `top=outer>deep`
    // looks up names as if `deep` were instantiated inside an `outer`
    let net = load_top(repo("golden/cases/nested_def/deck.sp"), "outer>deep");
    assert_eq!(info(&net, "xc").binds_to.as_deref(), Some("outer>cell"));
    assert_eq!(info(&net, "xc.rc").def, "outer>cell");
    assert_eq!(copies(&net, "outer>cell"), Some(1));
    assert_eq!(copies(&net, "cell"), Some(0));
    assert_eq!(copies(&net, "outer>deep"), Some(1));
}

#[test]
fn golden_hier_same_name_nested() {
    // an `X` line that calls the name of a definition on its own instance
    // path binds to a nested definition: no recursion, HSPICE runs it
    let net = load(repo("golden/cases/hier_same_name_nested/deck.sp"));
    assert!(with_code(&net, "subckt_cycle").is_empty());
    assert_eq!(net.summary().errors, 0, "{:#?}", all_diags(&net));
    assert_eq!(info(&net, "x1.xc.rin").def, "cell>cell");
    assert_eq!(info(&net, "x1.rout").def, "cell");
    assert_eq!(info(&net, "x2.xw.xt.rt2").def, "top2>top2");
    for def in ["cell", "cell>cell", "top2", "wrap", "top2>top2"] {
        assert_eq!(copies(&net, def), Some(1), "{def}");
    }
}

#[test]
fn golden_hier_shadow_own() {
    // a name nested in P's own definition and in an ancestor's: P's own
    // wins; the nearest instance ancestor wins over a farther one
    let net = load(repo("golden/cases/hier_shadow_own/deck.sp"));
    let want = expected("hier_shadow_own");
    let defs = [
        ("x2.xc.rc", "mid>cell"),
        ("x1.xm.xc.rc", "mid>cell"),
        ("x1.xd.xc.rc", "outer>cell"),
        ("x1.xn.xd.xc.rc", "mid2>cell"),
    ];
    for (path, def) in defs {
        assert_eq!(info(&net, path).def, def, "{path}");
        let r = want["resistors"]
            .as_array()
            .unwrap()
            .iter()
            .find(|r| r["path"] == path)
            .unwrap();
        // `rc` is 1, 2, 3, 4 in `cell`, `outer>cell`, `mid>cell`,
        // `mid2>cell`
        let value = ["cell", "outer>cell", "mid>cell", "mid2>cell"]
            .iter()
            .position(|d| *d == def)
            .unwrap() as f64
            + 1.0;
        assert_eq!(r["value"].as_f64(), Some(value), "{path}");
    }
    assert_eq!(copies(&net, "cell"), Some(0));
    assert_eq!(copies(&net, "mid>cell"), Some(2));
}

#[test]
fn golden_hier_unused_caller_reach() {
    // `spare` (no instances) calls `t`, whose `xn` resolves only under an
    // `outer`. On the instance paths of `t` it resolves, and HSPICE runs
    // the deck: no diagnostic, and the bindings of `t` are those of its
    // instance paths
    let net = load(repo("golden/cases/hier_unused_caller_reach/deck.sp"));
    assert!(problems(&net).is_empty(), "{:#?}", problems(&net));
    assert_eq!(
        info(&net, "x1.xt.xn").binds_to.as_deref(),
        Some("outer>only")
    );
    let t = net.subckt_info("t", &all_page()).unwrap();
    assert_eq!(binds(&t.children[0]), ["outer>only"]);
    assert_eq!(t.children[0].unresolved, Some(false));
    assert_eq!(copies(&net, "t"), Some(1));
    // `xt` in `outer`, and `xs` in `spare` (as if at the top level)
    assert_eq!(row(&net, "t").x_lines, Some(2));
    assert_eq!(row(&net, "outer>only").x_lines, Some(1));
    // three `outer` instances: still no diagnostic
    let text = std::fs::read_to_string(repo("golden/cases/hier_unused_caller_reach/deck.sp"))
        .unwrap()
        .replace(
            "x1 1 0 outer\n",
            "x1 1 0 outer\nx2 1 0 outer\nx3 1 0 outer\n",
        );
    let (_deck, net) = load_text("unused_caller_reach3", &text);
    assert!(problems(&net).is_empty(), "{:#?}", problems(&net));
    assert_eq!(copies(&net, "t"), Some(3));
}

#[test]
fn bindings_of_unused_callers_stay_out_of_reached_definitions() {
    // `t` binds `cell` to `outer>cell` on its one instance path. The
    // unused `spare` calls `t` too: checked as if at the top level, where
    // `cell` would be the top-level one. That imagined binding is not on
    // an instance path of `t`, so the answers about `t` and `cell` leave
    // it out
    let (_deck, net) = load_text(
        "imagined",
        "* t\n\
         .subckt cell a\nrc a 0 1\n.ends\n\
         .subckt t a\nxc a cell\n.ends\n\
         .subckt outer a\n.subckt cell a\nrc a 0 2\n.ends\nxt a t\n.ends\n\
         .subckt spare a\nxs a t\n.ends\n\
         x1 1 outer\n",
    );
    assert!(problems(&net).is_empty(), "{:#?}", problems(&net));
    assert_eq!(row(&net, "cell").x_lines, Some(0));
    assert_eq!(copies(&net, "cell"), Some(0));
    assert_eq!(row(&net, "outer>cell").x_lines, Some(1));
    let t = net.subckt_info("t", &all_page()).unwrap();
    assert_eq!(binds(&t.children[0]), ["outer>cell"]);
    assert_eq!(net.instances_of("cell", &all_page()).unwrap().total, 0);
    let nested = net.instances_of("outer>cell", &all_page()).unwrap();
    assert_eq!(nested.total, 1);
    assert_eq!(nested.items[0].copies, Some(1));
    // `t` is called by `outer` (1 copy) and by `spare` (no instances)
    let callers: Vec<(String, Option<u64>)> = net
        .instances_of("t", &all_page())
        .unwrap()
        .items
        .into_iter()
        .map(|r| (r.parent, r.copies))
        .collect();
    assert_eq!(
        callers,
        [("outer".to_owned(), Some(1)), ("spare".to_owned(), Some(0))]
    );
    assert_eq!(row(&net, "t").x_lines, Some(2));
}

#[test]
fn uncalled_nested_definitions_add_no_contexts() {
    // 26 levels of two definitions, each with a nested helper that no line
    // calls, each calling both definitions of the next level: the helpers
    // change no lookup, so the definitions keep one context each
    let levels = 26;
    let mut text = String::from("* t\n");
    for l in 0..levels {
        for x in ["a", "b"] {
            text.push_str(&format!(
                ".subckt {x}{l} p\n.subckt help p\n.ends\nxa p a{n}\nxb p b{n}\n.ends\n",
                n = l + 1
            ));
        }
    }
    text.push_str(&format!(
        ".subckt a{levels} p\nr1 p 0 1\n.ends\n.subckt b{levels} p\nr1 p 0 1\n.ends\nx0 1 a0\n"
    ));
    let (_deck, net) = load_text("uncalled_nested", &text);
    assert!(
        with_code(&net, "hierarchy_too_large").is_empty(),
        "{:#?}",
        all_diags(&net)
    );
    assert_eq!(copies(&net, &format!("a{levels}")), Some(1 << (levels - 1)));
    assert_eq!(copies(&net, "a0>help"), Some(0));
    assert_eq!(expanded(&net, "resistor"), 1 << levels);
}

#[test]
fn golden_hier_dup_nested() {
    // two nested definitions with one name in one parent: HSPICE rejects
    // the deck at the second one
    let want = expected("hier_dup_nested");
    let rejected = want["extra"]["rejected"].as_str().unwrap();
    assert!(
        rejected.contains("(deck.sp:6) duplicated subckt definition 'cell'"),
        "{rejected}"
    );
    let net = load(repo("golden/cases/hier_dup_nested/deck.sp"));
    let dups = with_code(&net, "duplicate_subckt");
    assert_eq!(dups.len(), 1, "{dups:#?}");
    assert_eq!(dups[0].level, Level::Error);
    assert_eq!(dups[0].loc.as_ref().unwrap().line, 6);
    let m = &dups[0].message;
    assert!(m.contains("HSPICE rejects this deck"), "{m}");
    assert!(m.contains("hier_dup_nested"), "{m}");
    assert!(!m.contains("not tested"), "{m}");
    // the first definition is used
    assert_eq!(info(&net, "x1.xc.rc").def, "outer>cell");
}
