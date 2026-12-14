//! The language server on standard input and output; or, as
//! `netlist-lsp split <file>`, the copy of a long file in parts.
use netlist_lsp::{server::Server, split};
use std::io::{self, BufReader};
use std::process::ExitCode;

fn main() -> io::Result<ExitCode> {
    let args: Vec<String> = std::env::args().skip(1).collect();
    if args.first().is_some_and(|arg| arg == "split") {
        return Ok(match split::command(&args[1..]) {
            Ok(done) => {
                print!("{done}");
                ExitCode::SUCCESS
            }
            Err(error) => {
                eprintln!("{error}");
                ExitCode::FAILURE
            }
        });
    }
    Server::new()?.run(BufReader::new(io::stdin()), &mut io::stdout().lock())?;
    Ok(ExitCode::SUCCESS)
}
