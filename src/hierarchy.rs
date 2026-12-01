//! The internal nodes of a subckt and the subckts it uses, walked through its
//! hierarchy ([`Subckt::append`]).

use crate::{Subckt, instance::InstanceCtx};
use indexmap::IndexMap;
use itertools::Itertools as _;
use std::{collections::HashMap, iter::once, ptr};

/// [`Subckt::append`] follows the instance hierarchy at most this deep
pub const MAX_HIERARCHY_DEPTH: usize = 256;

impl<'s> Subckt<'s> {
    /// Walk the hierarchy under the subckt `cktname`: collect its internal
    /// nodes (with their instance paths) and the top-level subckts it uses.
    /// This walk does not look inside `.if` blocks.
    ///
    /// Errors: the instance path of a subckt that is not defined, or of a
    /// subckt that instantiates itself (directly or through other subckts),
    /// which used to recurse until the stack overflowed.
    pub fn append<'a>(
        cktname: &str,
        need_skip: impl Copy + Fn(&str) -> bool,
        inst_path: &mut Vec<&'a &'s str>,
        include_subckts: &mut Vec<&'a IndexMap<String, Self>>,
        internal_nodes: &mut Vec<String>,
        append_subckts: &mut Vec<&'a Self>,
    ) -> Result<(), String> {
        Appender {
            need_skip,
            inst_path,
            include_subckts,
            internal_nodes,
            append_subckts,
            expanding: Vec::new(),
        }
        .visit(cktname)
    }
}

/// The walk of [`Subckt::append`], with what it collects
struct Appender<'r, 'a, 's, F> {
    need_skip: F,
    /// the instances above the current subckt
    inst_path: &'r mut Vec<&'a &'s str>,
    /// the subckts that the current level sees, the top level's first
    include_subckts: &'r mut Vec<&'a IndexMap<String, Subckt<'s>>>,
    internal_nodes: &'r mut Vec<String>,
    /// the subckts of the top level that the walk reached
    append_subckts: &'r mut Vec<&'a Subckt<'s>>,
    /// the subckts being expanded, from the top down
    expanding: Vec<&'a Subckt<'s>>,
}

impl<'a, 's, F: Fn(&str) -> bool> Appender<'_, 'a, 's, F> {
    /// Walks the instance of the subckt `cktname` at the end of `inst_path`
    fn visit(&mut self, cktname: &str) -> Result<(), String> {
        if (self.need_skip)(cktname) {
            return Ok(());
        }
        let Some((idx, ckt)) = self.find(cktname) else {
            return Err(self.path(cktname));
        };
        if let Some(pos) = self.expanding.iter().position(|s| ptr::eq(*s, ckt)) {
            let cycle = self.expanding[pos..]
                .iter()
                .map(|s| s.name)
                .chain(once(ckt.name))
                .join(" -> ");
            return Err(format!(
                "{}: subckt `{}` instantiates itself ({cycle})",
                self.path(cktname),
                ckt.name
            ));
        }
        if self.expanding.len() >= MAX_HIERARCHY_DEPTH {
            return Err(format!(
                "{}: the hierarchy is more than {MAX_HIERARCHY_DEPTH} levels deep",
                self.path(cktname)
            ));
        }
        self.collect_nodes(ckt);
        // (index 0: the top level)
        if idx == 0 {
            self.append_subckts.push(ckt);
        }
        self.include_subckts.push(&ckt.ast.subckt);
        self.expanding.push(ckt);
        for inst in &ckt.ast.instance {
            if let InstanceCtx::Subckt(x) = &inst.ctx {
                self.inst_path.push(&inst.name);
                self.visit(x.cktname)?;
                self.inst_path.pop();
            }
        }
        self.expanding.pop();
        self.include_subckts.pop();
        Ok(())
    }

    /// The subckt `cktname` that the current level sees, and the index of the
    /// list in `include_subckts` that holds it: the nearest one
    fn find(&self, cktname: &str) -> Option<(usize, &'a Subckt<'s>)> {
        let key = cktname.to_lowercase();
        self.include_subckts
            .iter()
            .enumerate()
            .rev()
            .find_map(|(idx, include)| include.get(&key).map(|ckt| (idx, ckt)))
    }

    /// The instance path of the subckt `cktname` (`X1.X2.cktname`)
    fn path(&self, cktname: &str) -> String {
        self.inst_path
            .iter()
            .map(|inst| **inst)
            .chain(once(cktname))
            .join(".")
    }

    /// Adds the nodes of the lines of `ckt` that are not its ports, with their
    /// instance paths, to `internal_nodes`
    fn collect_nodes(&mut self, ckt: &'a Subckt<'s>) {
        let mut nodes_map = ckt
            .ast
            .instance
            .iter()
            .fold(HashMap::new(), |mut nodes_map, inst| {
                inst.ctx.append_nodes(&mut nodes_map);
                nodes_map
            });
        for port in &ckt.ports {
            _ = nodes_map.remove(&port.to_lowercase());
        }
        let inst_path = &*self.inst_path;
        self.internal_nodes.extend(
            nodes_map
                .into_values()
                .map(|n| inst_path.iter().copied().chain(once(n)).join(".")),
        );
    }
}

#[cfg(test)]
pub(crate) mod test {
    use std::path::PathBuf;

    use crate::{FileId, Subckt, parser::parse_top_multi};

    pub(crate) fn init_logger() {
        #[cfg(not(feature = "tracing"))]
        {
            _ = simple_logger::SimpleLogger::new().init();
        }
        #[cfg(feature = "tracing")]
        {
            let subscriber = tracing_subscriber::FmtSubscriber::builder()
                // .with_ansi(colored::control::SHOULD_COLORIZE.should_colorize())
                .with_max_level(tracing::Level::DEBUG)
                .with_target(false)
                .with_file(true)
                .with_line_number(true)
                .with_timer(tracing_subscriber::fmt::time::ChronoLocal::new(
                    "%FT%T".to_owned(),
                ))
                .finish();
            _ = tracing::subscriber::set_global_default(subscriber);
        }
    }

    #[tokio::test]
    async fn test_append() {
        init_logger();
        let (parsed, files) = parse_top_multi(
            [FileId::Include {
                path: PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("tests/async_sync_dff.cdl"),
            }]
            .into_iter(),
        )
        .await;
        let (ast, has_err) = files.build(parsed);
        assert!(!has_err);
        let mut internal_nodes = Vec::new();
        let mut append_subckts = Vec::new();
        Subckt::append(
            "ASYNC_SYNC_DFF",
            |_s| false,
            &mut Vec::new(),
            &mut vec![&ast.subckt],
            &mut internal_nodes,
            &mut append_subckts,
        )
        .unwrap();
        dbg!(internal_nodes);
        for append_subckt in append_subckts {
            println!("{append_subckt}");
        }
    }
}
