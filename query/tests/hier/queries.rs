//! The answers of `element_info`, `element_pins`, `instances_of`,
//! `subckt_info`, `subckt_ports` and `list_subckts`: their fields, paging,
//! sorting, suggestions, caps and caveats.

use crate::common::{all_page, load, load_text, owned, repo};
use crate::{binds, copies, expanded, info, load_top, row, rows};
use netlist_query::{Netlist, Page, QueryError, SubcktRow, SubcktSort};

#[test]
fn element_info_pins_and_params() {
    let (_deck, net) = load_text(
        "einfo",
        "* t\n\
         .model nch nmos level=1\n\
         .subckt inv in out vdd vss wn=1u\n\
         mn out in vss vss nch w=wn l=0.1u\n\
         e1 out 0 in 0 2\n\
         .ends\n\
         xi a y vdd 0 inv wn=2u\n",
    );
    let m = info(&net, "xi.mn");
    assert_eq!(m.kind, "mosfet");
    assert_eq!(m.def, "inv");
    assert_eq!(m.model.as_deref(), Some("nch"));
    let pins: Vec<(&str, &str)> = m
        .pins
        .iter()
        .map(|p| (p.role.as_str(), p.net.as_str()))
        .collect();
    assert_eq!(
        pins,
        [("d", "out"), ("g", "in"), ("s", "vss"), ("b", "vss")]
    );
    let params: Vec<(&str, &str)> = m
        .params
        .iter()
        .map(|p| (p.name.as_str(), p.text.as_str()))
        .collect();
    assert_eq!(params, [("w", "wn"), ("l", "0.1u")]);
    assert!(m.caveats.is_empty(), "{:?}", m.caveats);
    let x = info(&net, "xi");
    let ports: Vec<&str> = x.pins.iter().map(|p| p.role.as_str()).collect();
    assert_eq!(ports, ["in", "out", "vdd", "vss"]);
    assert_eq!(x.binds_to.as_deref(), Some("inv"));
    // an element letter the parser does not read
    let e = info(&net, "xi.e1");
    assert_eq!(e.kind, "e");
    assert!(
        e.caveats.iter().any(|c| c.contains("not parsed")),
        "{:?}",
        e.caveats
    );
    // unparsed letters count by their letter name
    assert_eq!(expanded(&net, "e"), 1);
    assert_eq!(expanded(&net, "mosfet"), 1);
    let v = serde_json::to_value(&m).unwrap();
    assert_eq!(v["pins"][0]["role"], "d");
}

#[test]
fn instances_of_lists_overrides() {
    let (_deck, net) = load_text(
        "instances",
        "* t\n\
         .param w=1u\n\
         .subckt INV a b wn=1u\n\
         r1 a b 1\n\
         .ends\n\
         .subckt buf a b\n\
         Xi a b inv WN='w*2'\n\
         .ends\n\
         X1 a b inv wn=2u M=3\n\
         x2 c d Inv\n\
         x3 c d buf\n",
    );
    let refs = net.instances_of("inv", &all_page()).unwrap();
    assert_eq!(refs.total, 3);
    // `parent | instance | overrides | m`
    let got: Vec<String> = refs
        .items
        .iter()
        .map(|r| {
            let overrides: Vec<String> = r
                .overrides
                .iter()
                .map(|o| format!("{}={}", o.name, o.text))
                .collect();
            format!(
                "{} | {} | {} | {}",
                r.parent,
                r.instance,
                overrides.join(" "),
                r.m.as_deref().unwrap_or("-")
            )
        })
        .collect();
    assert_eq!(
        got,
        [
            "(top level) | X1 | wn=2u | 3",
            "(top level) | x2 |  | -",
            "buf | Xi | wn=w*2 | -",
        ]
    );
    assert_eq!(refs.items[0].loc.line, 9);
    assert_eq!(refs.items[0].copies, Some(1));
    // paged
    let first = net
        .instances_of(
            "INV",
            &Page {
                limit: 2,
                cursor: None,
            },
        )
        .unwrap();
    assert_eq!(first.items.len(), 2);
    assert_eq!(first.next_cursor.as_deref(), Some("2"));
    assert_eq!(row(&net, "INV").x_lines, Some(3));
    assert_eq!(copies(&net, "INV"), Some(3));
}

#[test]
fn unknown_name_suggests() {
    let (_deck, net) = load_text(
        "suggest",
        "* t\n\
         .subckt inv a\n.ends\n\
         .subckt nand2 a\n.ends\n\
         .subckt p1 a\n.subckt cell a\n.ends\n.ends\n\
         .subckt p2 a\n.subckt cell a\n.ends\n.ends\n\
         x1 1 inv\n",
    );
    match net.subckt_info("invv", &Page::default()) {
        Err(QueryError::NotFound {
            what,
            name,
            suggestions,
        }) => {
            assert_eq!(what, "subckt");
            assert_eq!(name, "invv");
            assert_eq!(suggestions.first().map(String::as_str), Some("inv"));
        }
        other => panic!("{other:?}"),
    }
    // two nested `cell`: the qualified candidates
    match net.instances_of("cell", &Page::default()) {
        Err(QueryError::NotFound { suggestions, .. }) => {
            assert_eq!(suggestions, ["p1>cell", "p2>cell"]);
        }
        other => panic!("{other:?}"),
    }
    assert!(net.subckt_info("p2>cell", &Page::default()).is_ok());
    assert!(net.subckt_info("INV", &Page::default()).is_ok());
}

#[test]
fn subckt_info_contents() {
    let (_deck, net) = load_text(
        "sinfo",
        "* t\n\
         .model nch nmos level=1\n\
         .model pch pmos level=1\n\
         .subckt leaf a b\n\
         r1 a b 1\n\
         .ends\n\
         .subckt top a b vdd wn=1u wp='wn*2'\n\
         .param k=3\n\
         mn a b 0 0 nch w=wn\n\
         mp a b vdd vdd pch w=wp\n\
         mn2 a b 0 0 nch w=wn\n\
         r1 a b 1k\n\
         x1 a b leaf\n\
         x2 a b LEAF\n\
         x3 a b nosuch\n\
         .ends\n\
         xt 1 2 3 top\n",
    );
    let s = net
        .subckt_info(
            "top",
            &Page {
                limit: 3,
                cursor: None,
            },
        )
        .unwrap();
    assert_eq!(s.name, "top");
    assert_eq!(s.ports, ["a", "b", "vdd"]);
    let defaults: Vec<(&str, &str)> = s
        .defaults
        .iter()
        .map(|p| (p.name.as_str(), p.text.as_str()))
        .collect();
    assert_eq!(defaults, [("wn", "1u"), ("wp", "wn*2")]);
    assert_eq!(s.params.len(), 1);
    assert_eq!(
        (s.params[0].name.as_str(), s.params[0].text.as_str()),
        ("k", "3")
    );
    let devs: Vec<(&str, usize, Vec<&str>)> = s
        .devices_by_type
        .iter()
        .map(|d| {
            (
                d.r#type.as_str(),
                d.count,
                d.models.iter().map(String::as_str).collect(),
            )
        })
        .collect();
    assert_eq!(
        devs,
        [("mosfet", 3, vec!["nch", "pch"]), ("resistor", 1, vec![])]
    );
    let kids: Vec<(&str, usize, Vec<&str>)> = s
        .children
        .iter()
        .map(|c| (c.subckt.as_str(), c.x_lines, binds(c)))
        .collect();
    assert_eq!(kids, [("leaf", 2, vec!["leaf"]), ("nosuch", 1, vec![])]);
    assert_eq!(s.children[1].unresolved, Some(true));
    assert_eq!(s.copies, Some(1));
    assert_eq!(s.x_lines, Some(1));
    assert_eq!(s.loc.line, 7);
    // the elements are paged
    assert_eq!(s.elements.total, 7);
    assert_eq!(s.elements.items.len(), 3);
    assert_eq!(s.elements.next_cursor.as_deref(), Some("3"));
    assert_eq!(s.elements.items[0].name, "mn");
    assert_eq!(s.elements.items[0].model.as_deref(), Some("nch"));
    let v = serde_json::to_value(&s).unwrap();
    assert_eq!(v["devices_by_type"][0]["type"], "mosfet");
    assert_eq!(row(&net, "top").devices, 4);
    assert_eq!(row(&net, "top").ports, 3);
}

#[test]
fn list_subckts_sort_filter_page() {
    let (_deck, net) = load_text(
        "list",
        "* t\n\
         .subckt Inv a\nr1 a 0 1\n.ends\n\
         .subckt nand a\nr1 a 0 1\nr2 a 0 1\nr3 a 0 1\n.ends\n\
         .subckt big a\nxi1 a inv\nxi2 a inv\nxn a nand\n.ends\n\
         .subckt unused a\nr1 a 0 1\nr2 a 0 1\n.ends\n\
         x1 1 big\nx2 1 big\n\
         .alter\n\
         .subckt late a\n.ends\n\
         x9 1 late\n",
    );
    let names = |sort: SubcktSort, filter: Option<&str>| -> Vec<String> {
        net.list_subckts(filter, sort, &all_page())
            .unwrap()
            .items
            .into_iter()
            .map(|r| r.name)
            .collect()
    };
    // `.alter` definitions are not listed; names in any letter case
    assert_eq!(
        names(SubcktSort::Name, None),
        ["big", "Inv", "nand", "unused"]
    );
    assert_eq!(
        names(SubcktSort::Copies, None),
        ["Inv", "big", "nand", "unused"]
    );
    assert_eq!(
        names(SubcktSort::Devices, None),
        ["nand", "unused", "Inv", "big"]
    );
    // a substring, or a glob with `*` and `?`
    assert_eq!(
        names(SubcktSort::Name, Some("N")),
        ["Inv", "nand", "unused"]
    );
    assert_eq!(names(SubcktSort::Name, Some("n*")), ["nand"]);
    assert_eq!(names(SubcktSort::Name, Some("?nv")), ["Inv"]);
    let p = net
        .list_subckts(
            None,
            SubcktSort::Name,
            &Page {
                limit: 3,
                cursor: None,
            },
        )
        .unwrap();
    assert_eq!(p.total, 4);
    assert_eq!(p.next_cursor.as_deref(), Some("3"));
    assert_eq!(copies(&net, "Inv"), Some(4));
    assert_eq!(copies(&net, "unused"), Some(0));
    assert!(matches!(
        net.list_subckts(
            None,
            SubcktSort::Name,
            &Page {
                limit: 3,
                cursor: Some("x".to_owned())
            }
        ),
        Err(QueryError::BadArgument(_))
    ));
    assert_eq!("copies".parse::<SubcktSort>(), Ok(SubcktSort::Copies));
    assert!("size".parse::<SubcktSort>().is_err());
    // the X line of the `.alter` block is not counted
    assert_eq!(net.summary().expanded_instances, Some(8));
}

#[test]
fn duplicate_subckt_caveats() {
    let net = load(repo("golden/cases/dup_subckt/deck.sp"));
    let all = rows(&net);
    let invs: Vec<&SubcktRow> = all.iter().filter(|r| r.name == "inv").collect();
    assert_eq!(invs.len(), 2, "{all:#?}");
    // the first is used, with a caveat; the second is not used
    assert!(invs[0].copies.is_some());
    assert!(
        invs[0]
            .copies_note
            .as_deref()
            .is_some_and(|n| n.contains("HSPICE rejects")),
        "{:?}",
        invs[0]
    );
    assert_eq!(invs[1].copies, None);
    assert!(
        invs[1]
            .copies_note
            .as_deref()
            .is_some_and(|n| n.contains("duplicate")),
        "{:?}",
        invs[1]
    );
    // the row of the duplicate counts its own devices
    assert_eq!(invs[1].devices, 1);
    let info = net.subckt_info("inv", &Page::default()).unwrap();
    assert!(
        info.caveats.iter().any(|c| c.contains("HSPICE rejects")),
        "{:?}",
        info.caveats
    );
    // the X lines and copies come from the first definition
    let refs = net.instances_of("inv", &Page::default()).unwrap();
    assert_eq!(refs.total, 1);
    assert!(
        refs.items[0]
            .caveats
            .iter()
            .any(|c| c.contains("HSPICE rejects") && c.contains("first definition")),
        "{:?}",
        refs.items[0].caveats
    );
}

#[test]
fn answer_lists_are_whole() {
    // a list inside an answer holds all its items, however many
    let n = 600;
    let names: Vec<String> = (0..n).map(|k| format!("p{k}")).collect();
    let kv = |prefix: &str| -> String {
        names
            .iter()
            .map(|p| format!("{prefix}{p}=1"))
            .collect::<Vec<_>>()
            .join(" ")
    };
    let mut text = format!("* t\n.subckt big a {}\n", kv(""));
    for k in 0..n {
        text.push_str(&format!(".param q{k}=1\n.param f{k}(x)='x+{k}'\n"));
    }
    for k in 0..70 {
        text.push_str(&format!("rm{k} a 0 rmod{k} 1\n.model rmod{k} r\n"));
    }
    text.push_str(&format!("r1 a 0 1 {}\n.ends\n", kv("e")));
    text.push_str(&format!("x1 1 big {}\n", kv("")));
    let (_deck, net) = load_text("whole", &text);
    let big = net.subckt_info("big", &Page::default()).unwrap();
    assert_eq!(big.defaults.len(), n);
    assert_eq!(big.defaults[n - 1].name, "p599");
    assert_eq!(big.params.len(), n);
    assert_eq!(big.params[n - 1].name, "q599");
    assert_eq!(big.funcs.len(), n);
    assert_eq!(big.funcs[n - 1].name, "f599(x)");
    let resistors = &big.devices_by_type[0];
    assert_eq!(resistors.r#type, "resistor");
    assert_eq!(resistors.models.len(), 70);
    let x = net.instances_of("big", &Page::default()).unwrap().items;
    assert_eq!(x[0].overrides.len(), n);
    let r1 = info(&net, "x1.r1");
    assert_eq!(r1.params.len(), n + 1);
    assert_eq!(net.resolve_element("x1.r1").unwrap().params.len(), n + 1);
    assert_eq!(net.resolve_element("x1").unwrap().params.len(), n);
}

#[test]
fn ports_and_pins_come_whole_and_in_pages() {
    // `subckt_info` and `element_info` give all the ports and pins; the
    // paged queries give the same, in pages
    let n = 1300;
    let list = |prefix: &str| -> String {
        (0..n)
            .map(|k| format!("{prefix}{k}"))
            .collect::<Vec<_>>()
            .join(" ")
    };
    let text = format!(
        "* t\n.subckt big {}\nm1 p0 p1 p2 p3 nch\n.ends\nx1 {} big\n.connect n700 n701\n",
        list("p"),
        list("n")
    );
    let (_deck, net) = load_text("many_ports", &text);
    let big = net.subckt_info("big", &Page::default()).unwrap();
    assert_eq!(big.ports.len(), n);
    let x1 = info(&net, "x1");
    assert_eq!(x1.pins.len(), n);

    // every page of 500
    let mut ports = Vec::new();
    let mut pins = Vec::new();
    let mut cursor = None;
    let mut pages = 0;
    // (`.connect` moves one pin of the second page to another net)
    let mut moved = Vec::new();
    loop {
        let page = Page {
            limit: 500,
            cursor: cursor.clone(),
        };
        let answer = net.subckt_ports("BIG", &page).unwrap();
        assert_eq!((answer.name.as_str(), answer.ports.total), ("big", n));
        ports.extend(answer.ports.items);
        let answer = net.element_pins("X1", &page).unwrap();
        assert_eq!((answer.path.as_str(), answer.pins.total), ("x1", n));
        moved.push(answer.caveats.iter().any(|c| c.contains("`.connect`")));
        pins.extend(answer.pins.items);
        pages += 1;
        cursor = answer.pins.next_cursor;
        if cursor.is_none() {
            break;
        }
    }
    assert_eq!(pages, 3);
    assert_eq!(moved, [false, true, false]);
    let expected: Vec<String> = (0..n).map(|k| format!("p{k}")).collect();
    assert_eq!(ports, expected);
    assert_eq!(ports, big.ports);
    // a pin of an `X` line has the name of its port, and its own net
    assert_eq!(pins.len(), n);
    for (k, pin) in pins.iter().enumerate() {
        assert_eq!(
            (pin.role.as_str(), &pin.net),
            (expected[k].as_str(), &format!("n{k}"))
        );
    }
    let joined: Vec<usize> = (0..n).filter(|&k| pins[k].joined_net.is_some()).collect();
    assert_eq!(joined.len(), 1, "{joined:?}");
    assert!(joined[0] == 700 || joined[0] == 701, "{joined:?}");
    // the pins of `element_info`
    assert_eq!(pins, x1.pins);
    // one page can hold them all
    let all = Page {
        limit: usize::MAX,
        cursor: None,
    };
    let whole = net.element_pins("x1", &all).unwrap().pins;
    assert_eq!((whole.items.len(), whole.next_cursor), (n, None));

    // a page in the middle, and the pins of a device
    let some = |limit, cursor: &str| Page {
        limit,
        cursor: Some(cursor.to_owned()),
    };
    let middle = net.subckt_ports("big", &some(2, "698")).unwrap().ports;
    assert_eq!(middle.items, ["p698", "p699"]);
    assert_eq!(middle.next_cursor.as_deref(), Some("700"));
    let m1 = net.element_pins("x1.m1", &Page::default()).unwrap();
    let roles: Vec<(&str, &str)> = m1
        .pins
        .items
        .iter()
        .map(|p| (p.role.as_str(), p.net.as_str()))
        .collect();
    assert_eq!(roles, [("d", "p0"), ("g", "p1"), ("s", "p2"), ("b", "p3")]);
    assert_eq!(m1.pins.next_cursor, None);

    // the caveats of an element are in each page
    let (_deck, net) = load_text(
        "pins_caveat",
        "* t\n.subckt cell a b\nr1 a b 1\n.ends\nx1 1 2 3 cell\n",
    );
    let x1 = net.element_pins("x1", &Page::default()).unwrap();
    assert_eq!(x1.pins.items[2].role, "n3");
    assert!(
        x1.caveats.iter().any(|c| c.contains("port_count_mismatch")),
        "{:?}",
        x1.caveats
    );

    // what cannot be answered
    let bad = net.subckt_ports("cell", &some(5, "x"));
    assert!(matches!(bad, Err(QueryError::BadArgument(_))), "{bad:?}");
    let none = net.subckt_ports("nosuch", &Page::default());
    assert!(matches!(none, Err(QueryError::NotFound { .. })), "{none:?}");
    let root = net.element_pins("", &Page::default());
    assert!(matches!(root, Err(QueryError::BadArgument(_))), "{root:?}");
}

#[test]
fn alter_changes_have_caveats_in_every_query() {
    let (_deck, net) = load_text(
        "alter_caveats",
        "* t\n.subckt cell a b\nr1 a b 1k\n.ends\nx1 1 0 cell\nr2 1 0 2k\nv1 1 0 1\n.op\n.alter\nr2 1 0 5k\n.alter\n.subckt cell a b\nr1 a b 9k\n.ends\n.alter\nx1 1 0 cell\n.end\n",
    );
    let has = |caveats: &[String], part: &str| caveats.iter().any(|c| c.contains(part));
    let r2 = net.element_info("r2").unwrap();
    assert!(has(&r2.caveats, "changed by .alter #1"), "{:?}", r2.caveats);
    let r1 = net.element_info("x1.r1").unwrap();
    assert!(
        has(&r1.caveats, "defined again by .alter #2"),
        "{:?}",
        r1.caveats
    );
    let info = net.subckt_info("cell", &all_page()).unwrap();
    assert!(
        has(&info.caveats, "defined again by .alter #2"),
        "{:?}",
        info.caveats
    );
    let text = net.subckt_text("cell", &all_page()).unwrap();
    assert!(
        has(&text.caveats, "defined again by .alter #2"),
        "{:?}",
        text.caveats
    );
    let inst = net.instances_of("cell", &all_page()).unwrap();
    assert!(
        has(&inst.items[0].caveats, "changed by .alter #3"),
        "{:?}",
        inst.items[0].caveats
    );
    // no `.alter` block: no such caveat
    let plain = load(repo("golden/cases/hier_counts/deck.sp"));
    assert!(!has(
        &plain.element_info("x1.rmk_blk").unwrap().caveats,
        ".alter"
    ));
}

#[test]
fn subckt_names_with_angle_brackets() {
    let (deck, net) = load_text(
        "angle_subckt",
        "* t\n.subckt bus<1> a b\nr1 a b 3\n.ends\n.subckt outer a b\n.subckt in<2> a b\nr2 a b 4\n.ends\nxi a b in<2>\n.ends\nxb 1 0 bus<1>\nxo 1 0 outer\nv1 1 0 1\n.end\n",
    );
    assert_eq!(
        net.subckt_info("bus<1>", &all_page()).unwrap().name,
        "bus<1>"
    );
    assert_eq!(
        net.subckt_text("BUS<1>", &all_page()).unwrap().lines.total,
        3
    );
    assert_eq!(net.instances_of("bus<1>", &all_page()).unwrap().total, 1);
    assert_eq!(
        net.subckt_info("outer>in<2>", &all_page()).unwrap().name,
        "outer>in<2>"
    );
    assert_eq!(
        net.subckt_info("in<2>", &all_page()).unwrap().name,
        "outer>in<2>"
    );
    let top = load_top(&deck.main, "bus<1>");
    assert_eq!(top.summary().root, "subckt:bus<1>");
    // a qualified name still works, and a wrong one is not found
    assert!(matches!(
        net.subckt_info("outer>nope", &all_page()),
        Err(QueryError::NotFound { .. })
    ));
}

#[test]
fn element_info_pin_roles_match_net_info() {
    let (_deck, net) = load_text(
        "pin_roles",
        "* t\n.subckt cell a b c\nr1 a b 1k\nr2 b c 1k\n.ends\nx1 n1 n2 cell\nx2 n1 n2 n3 n4 cell\nx3 n1 n2 n3 cell\nx4 n1 n2 nowhere\nr9 n1 0 1\n.end\n",
    );
    let roles = |p: &str| -> Vec<String> {
        net.element_info(p)
            .unwrap()
            .pins
            .into_iter()
            .map(|p| p.role)
            .collect()
    };
    assert_eq!(roles("x1"), ["n1", "n2"]);
    assert_eq!(roles("x2"), ["n1", "n2", "n3", "n4"]);
    assert_eq!(roles("x3"), ["a", "b", "c"]);
    assert_eq!(roles("x4"), ["n1", "n2"]);
    let x1 = net.element_info("x1").unwrap();
    assert!(
        x1.caveats.iter().any(|c| c.contains("listed as n1, n2")),
        "{:?}",
        x1.caveats
    );
    let x4 = net.element_info("x4").unwrap();
    assert!(
        x4.caveats.iter().any(|c| c.contains("listed as n1, n2")),
        "{:?}",
        x4.caveats
    );
    // net_info names the same pins in the same way
    let on_n1 = net
        .net_info("", "n1", netlist_query::NetView::Logical, &all_page())
        .unwrap();
    for c in on_n1
        .connections
        .items
        .iter()
        .filter(|c| c.kind == "instance")
    {
        let want = if c.element == "x3" { "a" } else { "n1" };
        assert_eq!(c.pin_role, want, "{}", c.element);
    }
}

/// (name, text) of the parameters of an `element_info` answer.
fn param_texts(net: &Netlist, path: &str) -> Vec<(String, String)> {
    net.element_info(path)
        .unwrap()
        .params
        .into_iter()
        .map(|p| (p.name, p.text))
        .collect()
}

#[test]
fn rcl_lines_read_as_hspice_reads_them() {
    // `r1 1 0 rval 0.004` with `.param rval=2k` and no `.model rval`: the
    // value, then TC1 (golden `rcl_param_tc`)
    let net = load(repo("golden/cases/rcl_param_tc/deck.sp"));
    let r1 = net.element_info("r1").unwrap();
    assert_eq!(r1.model, None);
    assert_eq!(
        param_texts(&net, "r1"),
        owned(&[("r", "rval"), ("tc1", "0.004")])
    );
    assert_eq!(
        param_texts(&net, "r3"),
        owned(&[("r", "rval"), ("tc1", "0.004"), ("tc2", "1e-5")])
    );
    assert_eq!(param_texts(&net, "r2"), owned(&[("r", "rval")]));
    // `l2 1 12 lval lmod`: the value, then the model (golden `ind_name_model`)
    let net = load(repo("golden/cases/ind_name_model/deck.sp"));
    let l2 = net.element_info("l2").unwrap();
    assert_eq!(l2.model.as_deref(), Some("lmod"));
    assert_eq!(param_texts(&net, "l2"), owned(&[("l", "lval")]));
    // subckt_info gives the same models
    let (_deck, net) = load_text(
        "rcl_models",
        "* t\n.param rval=2k\n.model rmod r\n.subckt cell a b\nr1 a b rval 0.004\nr2 a b rval r=5k\nr3 a b rmod 1k\n.ends\nx1 1 0 cell\nv1 1 0 1\n.end\n",
    );
    let info = net.subckt_info("cell", &all_page()).unwrap();
    let models: Vec<Option<String>> = info
        .elements
        .items
        .iter()
        .map(|e| e.model.clone())
        .collect();
    assert_eq!(models, [None, None, Some("rmod".to_owned())]);
    assert_eq!(info.devices_by_type[0].models, ["rmod"]);
    assert_eq!(param_texts(&net, "x1.r2"), owned(&[("r", "rval")]));
    assert_eq!(
        net.element_info("x1.r3").unwrap().model.as_deref(),
        Some("rmod")
    );
}
