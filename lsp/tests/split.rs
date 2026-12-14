//! The copy of a file in parts (`netlist-lsp split`), read by the parser:
//! it is the same deck as the original.
use netlist_lsp::split::{Size, command, split_file};
use netlist_query::{LoadOptions, Netlist, Page, SubcktSort};
use std::fmt::Write as _;
use std::fs;
use std::path::{Path, PathBuf};

/// A new folder for the files of the test `name`
fn folder(name: &str) -> PathBuf {
    let dir = std::env::temp_dir().join(format!("netlist_lsp_split_{name}_{}", std::process::id()));
    let _ = fs::remove_dir_all(&dir);
    fs::create_dir_all(&dir).unwrap();
    dir
}

fn lines(lines: usize) -> Size {
    Size {
        bytes: usize::MAX,
        lines,
    }
}

/// What the queries say of the deck `path`, without the names of its
/// files: the totals, each definition, and the diagnostics.
fn read(path: &Path) -> String {
    let net = Netlist::load(&LoadOptions::new(path)).unwrap();
    let all = Page {
        limit: 500,
        cursor: None,
    };
    let mut summary = net.summary();
    summary.files = 0;
    let mut out = format!("{summary:?}\n");
    let subckts = net.list_subckts(None, SubcktSort::Name, &all).unwrap();
    assert!(subckts.next_cursor.is_none());
    for row in subckts.items {
        let numbers = (row.ports, row.devices, row.x_lines, row.copies);
        writeln!(out, "{} {numbers:?}", row.name).unwrap();
    }
    for found in net.diagnostics(None, &all).unwrap().items {
        writeln!(out, "{:?} {}", found.level, found.code).unwrap();
    }
    out
}

/// A cell library with one section: 30 cells of two devices
fn library() -> String {
    let mut text = String::from(".lib tt\n.model nch nmos level=1\n");
    for cell in 0..30 {
        writeln!(text, "* cell {cell}").unwrap();
        writeln!(text, ".subckt cell{cell} a y").unwrap();
        writeln!(text, "m1 y a 0 0 nch\n+ w=1u l=0.1u\nr1 a y 1k\n.ends").unwrap();
    }
    text.push_str(".endl\n");
    text
}

/// A deck that reads the library `cells.l` beside it: a long subckt (with
/// a definition inside it), short ones, and what a split leaves whole.
fn deck() -> String {
    let mut text = String::from("the title\n.param vdd=1.8\n.lib 'cells.l' tt\n");
    text.push_str(".subckt long in out\n.subckt local a y\nx1 a y cell3\n.ends\n");
    for row in 0..60 {
        writeln!(text, "x{row} in n{row} local").unwrap();
        writeln!(text, "* the load of row {row}\nc{row} n{row} 0\n+ 1f").unwrap();
    }
    text.push_str(".ends long\n");
    for cell in 0..20 {
        writeln!(text, ".subckt wrap{cell} a y\nx1 a y cell{cell}\n.ends").unwrap();
    }
    text.push_str(".if (vdd > 1)\nr9 a b 1\n.else\nr9 a b 2\n.endif\n");
    text.push_str("xl a b long\nxw a b wrap7\nv1 a 0 vdd\n");
    text.push_str(".alter\n.param vdd=1.2\n.end\n");
    text
}

#[test]
fn the_parser_reads_the_copy_as_the_original() {
    let dir = folder("deck");
    fs::write(dir.join("cells.l"), library()).unwrap();
    fs::write(dir.join("big.sp"), deck()).unwrap();
    let original = read(&dir.join("big.sp"));
    assert!(original.contains("definitions: 52"), "{original}");
    for limit in [5, 12, 40, 150] {
        let done = split_file(&dir.join("big.sp"), lines(limit), true).unwrap();
        assert_eq!(done.top, dir.join("big.split.sp"));
        assert_eq!(done.long, [], "{limit} lines");
        assert_eq!(read(&done.top), original, "{limit} lines");
    }
    assert_eq!(fs::read_to_string(dir.join("big.sp")).unwrap(), deck());
    fs::remove_dir_all(dir).unwrap();
}

#[test]
fn a_long_section_of_a_library_is_read_through_its_parts() {
    let dir = folder("library");
    fs::write(dir.join("cells.l"), library()).unwrap();
    let done = split_file(&dir.join("cells.l"), lines(20), false).unwrap();
    assert_eq!(done.top, dir.join("cells.split.l"));
    assert!(done.parts > 5, "{}", done.parts);
    let calls = |library: &str| format!("t\n.lib '{library}' tt\nx1 a b cell29\nx2 a b cell0\n");
    fs::write(dir.join("a.sp"), calls("cells.l")).unwrap();
    fs::write(dir.join("b.sp"), calls("cells.split.l")).unwrap();
    let original = read(&dir.join("a.sp"));
    assert!(original.contains("definitions: 30"), "{original}");
    assert_eq!(read(&dir.join("b.sp")), original);
    fs::remove_dir_all(dir).unwrap();
}

#[test]
fn the_command_writes_a_copy_once() {
    let dir = folder("command");
    let file = dir.join("big.sp");
    fs::write(&file, deck()).unwrap();
    fs::write(dir.join("big.split.old.sp"), "kept\n").unwrap();
    let run = |more: &[&str]| {
        let mut args = vec![file.to_str().unwrap().to_owned()];
        args.extend(more.iter().map(|arg| (*arg).to_owned()));
        command(&args)
    };
    // the path of the file that includes the parts, then what was done
    let out = run(&["--lines", "100"]).unwrap();
    let top = dir.join("big.split.sp");
    assert_eq!(out.lines().next(), top.to_str());
    assert!(out.contains("5 parts beside big.sp"), "{out}");
    // a copy that is there stays, unless it is to be replaced
    let again = run(&["--lines", "30"]).unwrap_err();
    assert!(again.contains("is there already"), "{again}");
    assert!(dir.join("big.split.005.sp").exists());
    let out = run(&["--lines", "150", "--replace"]).unwrap();
    assert!(out.contains("4 parts beside big.sp"), "{out}");
    assert!(!dir.join("big.split.005.sp").exists());
    assert_eq!(
        fs::read_to_string(dir.join("big.split.old.sp")).unwrap(),
        "kept\n"
    );
    // a file within the limit, and arguments that are wrong
    let small = run(&["--replace"]).unwrap_err();
    assert!(small.contains("nothing to split"), "{small}");
    assert!(
        run(&["--lines", "0"])
            .unwrap_err()
            .contains("--lines needs a number")
    );
    assert!(
        command(&[])
            .unwrap_err()
            .starts_with("netlist-lsp split <file>")
    );
    fs::remove_dir_all(dir).unwrap();
}
