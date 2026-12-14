// cargo run --release --example dump_eval -- deck.sp [more files...]
//
// Prints the value of each top-level parameter of a netlist, one a line, in
// the order of the netlist: `name = value`, or `name = error: why`. The
// parameters of the `.if` blocks come last, those of every branch. A value
// is written in the shortest form that reads back the same. The C++ front
// end in `cpp/` has the same tool, `spice_eval`: `cpp/tests/parity.py`
// compares the two.
use netlist_db::{AST, FileId, eval::ParHier, parser::parse_top_multi};
use std::{collections::HashSet, env, path::PathBuf};

/// Adds the parameters that the `.if` blocks of `ast` define, in every branch,
/// active or not.
fn branch_names<'s>(ast: &AST<'s>, names: &mut Vec<&'s str>) {
    for block in &ast.cond {
        for branch in &block.branches {
            names.extend(branch.ast.param.iter().map(|kv| kv.k));
            branch_names(&branch.ast, names);
        }
    }
}

#[tokio::main]
async fn main() {
    let paths: Vec<String> = env::args().skip(1).collect();
    if paths.is_empty() {
        eprintln!("usage: dump_eval deck.sp [more files...]");
        std::process::exit(2);
    }
    let ids = paths.iter().map(|path| FileId::Include {
        path: PathBuf::from(path),
    });
    let (parsed, files) = parse_top_multi(ids).await;
    let (ast, has_err) = files.build(parsed);
    let scope = ast.scope();
    println!("errors = {has_err}");
    let parhier = match scope.parhier() {
        ParHier::Global => "global",
        ParHier::Local => "local",
    };
    println!("parhier = {parhier}");
    let mut seen = HashSet::new();
    let mut names = vec!["temper"];
    names.extend(ast.param.iter().map(|kv| kv.k));
    branch_names(&ast, &mut names);
    for name in names {
        if !seen.insert(name.to_ascii_lowercase()) {
            continue;
        }
        match scope.get(name) {
            Ok(v) => println!("{name} = {v:e}"),
            Err(e) => println!("{name} = error: {e}"),
        }
    }
    for far in scope.far_reads() {
        println!("far read: {far}");
    }
}
