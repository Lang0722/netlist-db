//! What the analyses of the first run sweep: the names that a `.dc` line, a
//! `sweep` of `.tran`/`.ac`/`.noise` or a `data=` names, and the parameters
//! of the `.data` blocks. Parameter resolution gives such a name its deck
//! value, which is the `.op` value (golden `sweep_op`), and names it in a
//! caveat (`Netlist::swept`).

use super::Lower;
use crate::{
    intern::Sym,
    model::{LocIdx, Swept, SweptBlock},
};
use netlist_db::{
    Span,
    ast::{DataValuesBuilder, TokenBuilder, ValueBuilder},
    parse_tree::LocalAST,
};
use std::collections::{HashMap, HashSet};

/// The analysis commands whose sweeps parameter resolution names in a
/// caveat (golden `sweep_op`). Not `.step`: HSPICE P-2019.06 ignores it (golden
/// `step_param`, `step_plain`, `step_lin`).
pub(super) const SWEEPING: [&str; 4] = ["dc", "tran", "ac", "noise"];

/// A `.data` block of the first run.
struct DataBlock {
    name: Sym,
    /// The names of its parameters.
    params: Vec<Sym>,
    loc: LocIdx,
}

/// What an analysis line sweeps.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
enum Target {
    /// A name: a parameter, a source or `temp`.
    Name,
    /// The parameters of the `.data` blocks with the name (`data=d1`).
    DataBlock,
}

/// One sweep of an analysis line.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
struct Sweep {
    name: Sym,
    target: Target,
    /// The analysis command, one of [`SWEEPING`].
    cmd: &'static str,
    /// The analysis line.
    loc: LocIdx,
}

/// The sweeps and `.data` blocks read so far.
#[derive(Default)]
pub(super) struct Sweeps {
    data_blocks: Vec<DataBlock>,
    sweeps: Vec<Sweep>,
    /// The items of `sweeps`, for the check that each is there once (a
    /// file included twice is read twice).
    seen: HashSet<Sweep>,
}

impl Sweeps {
    fn add(&mut self, sweep: Sweep) {
        if self.seen.insert(sweep) {
            self.sweeps.push(sweep);
        }
    }

    /// The swept names, also through a `.data` block, sorted by name for
    /// the lookup of `swept_caveats` (stable: in line order for one name).
    pub(super) fn into_swept(self) -> Vec<Swept> {
        let mut blocks: HashMap<Sym, Vec<usize>> = HashMap::new();
        for (k, block) in self.data_blocks.iter().enumerate() {
            blocks.entry(block.name).or_default().push(k);
        }
        let mut swept = Vec::new();
        for Sweep {
            name,
            target,
            cmd,
            loc,
        } in self.sweeps
        {
            if target == Target::Name {
                swept.push(Swept {
                    name,
                    cmd,
                    loc,
                    data: None,
                });
                continue;
            }
            for &k in blocks.get(&name).map_or(&[][..], Vec::as_slice) {
                let block = &self.data_blocks[k];
                swept.extend(block.params.iter().map(|&p| Swept {
                    name: p,
                    cmd,
                    loc,
                    data: Some(SweptBlock {
                        name,
                        loc: block.loc,
                    }),
                }));
            }
        }
        swept.sort_by_key(|s| s.name);
        swept
    }
}

impl Lower<'_> {
    /// Keeps the `.data` blocks of `local` (file `pid`): their names and
    /// parameter names, for the sweeps of the analyses.
    pub(super) fn data_blocks(&mut self, local: &LocalAST, pid: usize) {
        let text: &str = &self.texts[pid];
        for d in &local.data {
            let name = self.net.syms.intern(&text[d.name.start..d.name.end()]);
            let spans: Vec<&Span> = match &d.values {
                DataValuesBuilder::InlineExpr { params, .. }
                | DataValuesBuilder::InlineNum { params, .. } => params.iter().collect(),
                DataValuesBuilder::MER(f) | DataValuesBuilder::LAM(f) => f
                    .files
                    .iter()
                    .flat_map(|file| file.pname_col_num.iter().map(|p| &p.pname))
                    .collect(),
            };
            let params = spans
                .into_iter()
                .map(|sp| self.net.syms.intern(&text[sp.start..sp.end()]))
                .collect();
            let loc = LocIdx {
                file: pid as u32,
                line: d.name.line_num.get(),
            };
            self.sweeps
                .data_blocks
                .push(DataBlock { name, params, loc });
        }
    }

    /// Records what the analysis line `cmd` (one of [`SWEEPING`]) at `loc`
    /// with the tokens `tokens` of file `text` sweeps.
    pub(super) fn record_sweeps(
        &mut self,
        cmd: &'static str,
        tokens: &[TokenBuilder],
        text: &str,
        loc: LocIdx,
    ) {
        let (names, data) = sweep_names(cmd, tokens, text);
        let targets = names
            .into_iter()
            .map(|w| (w, Target::Name))
            .chain(data.into_iter().map(|w| (w, Target::DataBlock)));
        for (w, target) in targets {
            let name = self.net.syms.intern(w);
            self.sweeps.add(Sweep {
                name,
                target,
                cmd,
                loc,
            });
        }
    }
}

/// What the analysis line `cmd` (one of [`SWEEPING`]) with the tokens
/// `tokens` sweeps: the names (a parameter, a source, `temp`)
/// and the `.data` blocks (`data=d1`). `.dc` sweeps its first word and a
/// second word after the values of the first sweep: three values
/// (`.dc v1 0 1 0.1 v2 0 1 0.5`), a type and three values (`lin`, `dec`,
/// `oct`: `.dc v1 lin 11 0 1 v2 lin 3 1k 3k`), `poi`, the count and that
/// many values (`.dc v1 poi 2 0 1 v2 ...`), or `start=`, `stop=` and
/// `step=`. Each analysis sweeps the word after `sweep`. Not probed.
fn sweep_names<'t>(
    cmd: &str,
    tokens: &[TokenBuilder],
    text: &'t str,
) -> (Vec<&'t str>, Vec<&'t str>) {
    const KEYWORDS: [&str; 12] = [
        "sweep", "data", "monte", "optimize", "lin", "dec", "oct", "poi", "param", "list",
        "results", "model",
    ];
    let word = |t: Option<&TokenBuilder>| match t {
        Some(TokenBuilder::Value(ValueBuilder::Expr(sp))) => {
            let w = text[sp.start..sp.end()].trim();
            let ident = matches!(netlist_expr::parse(w), Ok(netlist_expr::Expr::Ident(_)));
            (ident && !KEYWORDS.iter().any(|k| k.eq_ignore_ascii_case(w))).then_some(w)
        }
        _ => None,
    };
    let is = |t: Option<&TokenBuilder>, k: &str| match t {
        Some(TokenBuilder::Value(ValueBuilder::Expr(sp))) => {
            text[sp.start..sp.end()].trim().eq_ignore_ascii_case(k)
        }
        _ => false,
    };
    let mut names = Vec::new();
    if cmd == "dc" {
        let mut i = 0;
        for _ in 0..2 {
            let Some(w) = word(tokens.get(i)) else { break };
            names.push(w);
            i += 1;
            if ["lin", "dec", "oct"].iter().any(|k| is(tokens.get(i), k)) {
                i += 4;
            } else if is(tokens.get(i), "poi") {
                match tokens.get(i + 1) {
                    Some(TokenBuilder::Value(ValueBuilder::Num(n)))
                        if n.fract() == 0.0 && (0.0..=tokens.len() as f64).contains(n) =>
                    {
                        i += 2 + *n as usize;
                    }
                    _ => break,
                }
            } else if matches!(tokens.get(i), Some(TokenBuilder::KV(_))) {
                while matches!(tokens.get(i), Some(TokenBuilder::KV(_))) {
                    i += 1;
                }
            } else {
                i += 3;
            }
        }
    }
    for (i, _) in tokens
        .iter()
        .enumerate()
        .filter(|(_, t)| is(Some(t), "sweep"))
    {
        names.extend(word(tokens.get(i + 1)));
    }
    let data = tokens
        .iter()
        .filter_map(|t| match t {
            TokenBuilder::KV(kv) if text[kv.k.start..kv.k.end()].eq_ignore_ascii_case("data") => {
                match kv.v {
                    ValueBuilder::Expr(sp) => Some(text[sp.start..sp.end()].trim()),
                    ValueBuilder::Num(_) => None,
                }
            }
            _ => None,
        })
        .collect();
    (names, data)
}
