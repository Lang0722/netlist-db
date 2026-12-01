//! The output of one call: a graph of the definitions that took part in
//! the values, the frames of the evaluations in progress, and the answer
//! (value, chain, caveats) read from them.

use super::{
    fail::{Fail, Taint},
    reasons::OUT_OF_RANGE,
};
use crate::api::{ChainStep, MAX_LIMIT, Resolved};
use std::collections::HashSet;

/// A definition that took part in a value: one for each winning
/// definition and level of evaluation, each function call and `temper`.
/// The nodes of one call form a graph with no cycle; a chain is a walk of
/// it ([`Graph::answer`]), so a name used many times costs one node.
#[derive(Debug)]
struct Node {
    step: ChainStep,
    /// The caveats of this definition's own text.
    caveats: Vec<String>,
    /// The nodes that its text uses, in order.
    deps: Vec<u32>,
    /// Neither this node nor a node it depends on has a caveat.
    quiet: bool,
}

/// A value and the node that gave it (`None`: no definition, or a cycle),
/// and what its computation met.
#[derive(Debug, Clone)]
pub(super) struct Val {
    pub(super) value: Result<f64, Fail>,
    pub(super) node: Option<u32>,
    pub(super) taint: Taint,
}

impl Val {
    /// A value with no node, whose computation met nothing.
    pub(super) fn plain(value: Result<f64, Fail>) -> Self {
        Val {
            value,
            node: None,
            taint: Taint::default(),
        }
    }

    /// The value as a memo gives it again: its computation is not done
    /// again, so it meets nothing.
    pub(super) fn memoized(&self) -> Self {
        Val {
            taint: Taint::default(),
            ..self.clone()
        }
    }
}

/// What one evaluation collects: the nodes of the names and functions that
/// its text uses, and the caveats of the text itself.
#[derive(Debug, Default)]
pub(super) struct Frame {
    pub(super) deps: Vec<u32>,
    pub(super) caveats: Vec<String>,
    /// The notes of the function lookup (by id) already in `caveats`.
    pub(super) notes: HashSet<u32>,
    /// What the values it read met.
    pub(super) taint: Taint,
    /// The failure of the value of a name or a call that stopped the
    /// evaluation (the evaluator stops at the first one).
    pub(super) failed: Option<Fail>,
}

impl Frame {
    /// The frame of an evaluation that read `v`: its node, what it met
    /// and its failure. The reason of the failure, for the evaluator.
    pub(super) fn read(&mut self, v: Val) -> Result<f64, String> {
        self.deps.extend(v.node);
        self.taint.merge(v.taint);
        v.value.map_err(|fail| {
            let why = fail.reason().to_owned();
            self.failed = Some(fail);
            why
        })
    }

    /// A frame with only these caveats.
    pub(super) fn with_caveats(caveats: Vec<String>) -> Self {
        Frame {
            caveats,
            ..Frame::default()
        }
    }
}

/// The nodes of one call, and the frames of the evaluations in progress.
#[derive(Debug, Default)]
pub(super) struct Graph {
    nodes: Vec<Node>,
    frames: Vec<Frame>,
}

impl Graph {
    /// Adds the node of `step`, whose text's evaluation collected `frame`.
    pub(super) fn add(&mut self, step: ChainStep, frame: Frame) -> u32 {
        let id = u32::try_from(self.nodes.len()).expect("fewer than 2^32 nodes");
        let quiet =
            frame.caveats.is_empty() && frame.deps.iter().all(|&d| self.nodes[d as usize].quiet);
        self.nodes.push(Node {
            step,
            caveats: frame.caveats,
            deps: frame.deps,
            quiet,
        });
        id
    }

    /// An evaluation starts: its frame collects what it uses.
    pub(super) fn open(&mut self) {
        self.frames.push(Frame::default());
    }

    /// The evaluation started by the last [`Graph::open`] ends.
    pub(super) fn close(&mut self) -> Frame {
        self.frames.pop().expect("an open frame")
    }

    /// The frame of the evaluation in progress.
    pub(super) fn top(&mut self) -> &mut Frame {
        self.frames.last_mut().expect("inside an evaluation")
    }

    /// The answer for `name`: its value, the chain (`root`, then the nodes
    /// `frame.deps` use, depth first, each once, at most [`MAX_LIMIT`]
    /// steps) and the caveats (those of `frame`, then those of the nodes).
    pub(super) fn answer(
        &self,
        name: String,
        value: Result<f64, String>,
        root: Option<ChainStep>,
        frame: &Frame,
    ) -> Resolved {
        let mut chain: Vec<ChainStep> = root.into_iter().collect();
        let mut caveats: Vec<&str> = Vec::new();
        let mut known: HashSet<&str> = HashSet::new();
        for c in &frame.caveats {
            if known.insert(c) {
                caveats.push(c);
            }
        }
        let mut truncated = false;
        let mut seen: HashSet<u32> = HashSet::new();
        let mut todo: Vec<u32> = frame.deps.iter().rev().copied().collect();
        while let Some(id) = todo.pop() {
            if !seen.insert(id) {
                continue;
            }
            let node = &self.nodes[id as usize];
            if chain.len() < MAX_LIMIT {
                chain.push(node.step.clone());
            } else {
                truncated = true;
            }
            for c in &node.caveats {
                if known.insert(c) {
                    caveats.push(c);
                }
            }
            todo.extend(node.deps.iter().rev());
        }
        let mut caveats: Vec<String> = caveats.into_iter().map(str::to_owned).collect();
        if truncated {
            caveats.push(format!(
                "the chain has more than {MAX_LIMIT} steps: only the first {MAX_LIMIT} are listed"
            ));
        }
        let (value, unresolved) = match value {
            Ok(v) if v.is_finite() => (Some(v), None),
            Ok(_) => (None, Some(OUT_OF_RANGE.to_owned())),
            Err(why) => (None, Some(why)),
        };
        Resolved {
            name,
            value,
            unresolved,
            chain,
            caveats,
        }
    }

    /// The caveats of the node `id` and of the nodes it depends on, as
    /// [`Graph::answer`] lists them, without the chain; the walk passes
    /// over the nodes with no caveat below them.
    pub(super) fn node_caveats(&self, id: Option<u32>) -> Vec<String> {
        let mut out: Vec<String> = Vec::new();
        let mut known: HashSet<&str> = HashSet::new();
        let mut seen: HashSet<u32> = HashSet::new();
        let mut todo: Vec<u32> = id.into_iter().collect();
        while let Some(id) = todo.pop() {
            if self.nodes[id as usize].quiet || !seen.insert(id) {
                continue;
            }
            let node = &self.nodes[id as usize];
            for c in &node.caveats {
                if known.insert(c) {
                    out.push(c.clone());
                }
            }
            todo.extend(node.deps.iter().rev());
        }
        out
    }
}
