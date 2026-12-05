//! The language server on standard input and output.
use netlist_lsp::server::Server;
use std::io::{self, BufReader};

fn main() -> io::Result<()> {
    Server::new()?.run(BufReader::new(io::stdin()), &mut io::stdout().lock())
}
