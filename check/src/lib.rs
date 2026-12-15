//! Static circuit checks on HSPICE netlists: what the topology of a
//! circuit and its supply voltages show, with no simulation.
//!
//! The layers, each on the ones before:
//! - [`design`]: the circuit, as the expanded hierarchy of the netlist,
//!   folded: every instance with the same lines and the same parameter
//!   values is one cell;
//! - [`flow`]: one algorithm that finds a value for every net of the
//!   design without expanding it. [`volts`] is the flow of the voltages
//!   that a net can have;
//! - [`groups`]: the topology. The devices that channels connect are one
//!   group, found through the hierarchy and kept once for the instances
//!   that share it. [`conduct`] reads from a group when each of its nets
//!   is pulled to a supply, and [`structures`] what the group is;
//! - [`checks`]: the checks, which read the voltages and the structures.
//!
//! [`load`] reads a netlist (with the parser, `netlist-db`), and
//! [`checks::run`] checks its design.
pub mod checks;
pub mod conduct;
pub mod design;
pub mod flow;
pub mod groups;
pub mod structures;
pub mod volts;

use design::Design;
use netlist_db::{FileId, parser::parse_top_multi};
use std::path::Path;

/// The design of the netlist in the file `path`: of its top level, or of
/// an instance of its subckt `top`.
pub fn load(path: &Path, top: Option<&str>) -> Result<Design, String> {
    let runtime = tokio::runtime::Builder::new_current_thread()
        .build()
        .map_err(|error| error.to_string())?;
    let file = FileId::Include {
        path: path.to_path_buf(),
    };
    let (parsed, files) = runtime.block_on(parse_top_multi(std::iter::once(file)));
    let (ast, _has_errors) = files.build(parsed);
    if top.is_none() && ast.is_library() {
        return Err(format!(
            "{} has no element at its top level: name the subckt to check",
            path.display()
        ));
    }
    Design::build(&ast, top).ok_or_else(|| {
        let name = top.unwrap_or_default();
        format!("{} has no subckt `{name}`", path.display())
    })
}
