//! The language server on standard input and output.
use netlist_lsp::server::Server;
use std::io::{self, BufReader};

fn main() -> io::Result<()> {
    let stdin = io::stdin();
    let stdout = io::stdout();
    Server::new()?.run(&mut BufReader::new(stdin.lock()), &mut stdout.lock())
}
