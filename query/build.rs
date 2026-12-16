//! Builds the C++ engine (`../cpp/src`) into this crate.
//!
//! Every `.cc` file under `cpp/src` is compiled, as the CMake build of
//! `cpp/` does, so there is no second list of files. The `cc` crate
//! compiles one file at a time (its `parallel` feature needs a crate that
//! is not vendored), so the files are shared among a few threads here.

use std::{
    path::{Path, PathBuf},
    thread,
};

fn main() {
    let cpp = Path::new(env!("CARGO_MANIFEST_DIR")).join("../cpp");
    println!("cargo:rerun-if-changed={}", cpp.join("src").display());
    println!("cargo:rerun-if-changed={}", cpp.join("include").display());
    let mut sources = Vec::new();
    add_sources(&cpp.join("src"), &mut sources);
    sources.sort();

    let threads = thread::available_parallelism().map_or(1, |n| n.get());
    let share = sources.len().div_ceil(threads).max(1);
    let cpp = &cpp;
    let objects: Vec<PathBuf> = thread::scope(|scope| {
        let jobs: Vec<_> = sources
            .chunks(share)
            .map(|files| scope.spawn(move || compiler(cpp).files(files).compile_intermediates()))
            .collect();
        jobs.into_iter()
            .flat_map(|job| job.join().expect("the C++ compiler"))
            .collect()
    });
    compiler(cpp).objects(objects).compile("spice");
}

/// The C++ compiler with the options of the engine.
fn compiler(cpp: &Path) -> cc::Build {
    let mut build = cc::Build::new();
    build
        .cpp(true)
        .std("c++17")
        .include(cpp.join("include"))
        .include(cpp.join("src"));
    // (as the release build of CMake: the checks of `assert` are for the
    // debug build)
    if std::env::var("OPT_LEVEL").is_ok_and(|level| level != "0") {
        build.define("NDEBUG", None);
    }
    build
}

/// Adds the `.cc` files of `dir` and of the directories in it.
fn add_sources(dir: &Path, sources: &mut Vec<PathBuf>) {
    for entry in std::fs::read_dir(dir).expect("cpp/src") {
        let path = entry.expect("cpp/src").path();
        if path.is_dir() {
            add_sources(&path, sources);
        } else if path.extension().is_some_and(|e| e == "cc") {
            sources.push(path);
        }
    }
}
