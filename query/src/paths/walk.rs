//! The result of a walk ([`Walk`]): the instances on the path, the root
//! first, and what the path ends at.

use super::ctx::BindScope;
use crate::model::{DefId, ElemIdx, ElemRef};

/// One instance on a walked path.
#[derive(Debug, Clone)]
pub(crate) struct PathLevel {
    pub(crate) scope: BindScope,
    /// The `X` line that makes it: the definition of the instance above it
    /// and the index of the line there. `None` for the root.
    pub(crate) xline: Option<(DefId, ElemIdx)>,
    /// The length of its full name in the path (0 for the root).
    pub(crate) name_len: usize,
}

impl PathLevel {
    pub(crate) fn def(&self) -> DefId {
        self.scope.def
    }
}

/// What a walked path ends at.
#[derive(Debug, Clone)]
pub(super) enum PathEnd {
    /// The path is empty: it names the root.
    Root,
    /// Element `i` of the last level, which makes no instance: a device, or
    /// an `X` line with no visible definition.
    Element(ElemRef),
    /// An `X` line of the last level that binds to a definition, and the
    /// instance it makes.
    Instance(PathLevel),
}

/// A walked instance path.
pub(crate) struct Walk {
    /// The instances on the path that hold its elements, the root first.
    pub(crate) levels: Vec<PathLevel>,
    pub(super) end: PathEnd,
    /// The path, lowercase.
    pub(crate) path: String,
    /// Other instances or elements with a full name on the path.
    pub(crate) caveats: Vec<String>,
}

impl Walk {
    /// The element that the path names: the definition that holds it and
    /// its index there. `None` for the root.
    pub(crate) fn element(&self) -> Option<(DefId, ElemRef)> {
        match &self.end {
            PathEnd::Root => None,
            PathEnd::Element(i) => Some((self.last_level().def(), *i)),
            PathEnd::Instance(end) => end.xline.map(|(d, i)| (d, ElemRef::Line(i))),
        }
    }

    /// The instance that the path names, when it ends at an `X` line with
    /// a visible definition.
    pub(crate) fn end_instance(&self) -> Option<&PathLevel> {
        match &self.end {
            PathEnd::Instance(end) => Some(end),
            _ => None,
        }
    }

    /// The definition that the element at the end binds to, when it is an
    /// `X` line with a visible definition.
    pub(crate) fn binding(&self) -> Option<DefId> {
        self.end_instance().map(PathLevel::def)
    }

    /// The instances on the path, the root first, and the one that the
    /// path names.
    pub(crate) fn instances(&self) -> impl Iterator<Item = &PathLevel> {
        self.levels.iter().chain(self.end_instance())
    }

    /// The elements of the path in order (the `X` lines, then the element
    /// at the end): the definition that holds each and its index there.
    pub(crate) fn elements(&self) -> impl Iterator<Item = (DefId, ElemRef)> + '_ {
        self.lines_with_bindings().map(|(x, _)| x)
    }

    /// The elements of the path in order, each with the definition that it
    /// binds to (`None`: a device, or an `X` line with no visible
    /// definition).
    pub(crate) fn lines_with_bindings(
        &self,
    ) -> impl Iterator<Item = ((DefId, ElemRef), Option<DefId>)> + '_ {
        let line = |(d, i): (DefId, ElemIdx)| (d, ElemRef::Line(i));
        let below = self.levels[1..]
            .iter()
            .map(move |l| (line(l.xline.expect("below the root")), Some(l.def())));
        let last = match &self.end {
            PathEnd::Root => None,
            PathEnd::Element(i) => Some(((self.last_level().def(), *i), None)),
            PathEnd::Instance(end) => {
                Some((line(end.xline.expect("an `X` line")), Some(end.def())))
            }
        };
        below.chain(last)
    }

    fn last_level(&self) -> &PathLevel {
        self.levels.last().expect("the root is on the path")
    }

    /// The definition of the instance (or the root) that the path names:
    /// `None` when it names an element that makes no instance.
    pub(crate) fn scope_def(&self) -> Option<DefId> {
        match &self.end {
            PathEnd::Root => Some(self.last_level().def()),
            PathEnd::Instance(end) => Some(end.def()),
            PathEnd::Element(_) => None,
        }
    }

    /// The walk to element `i` (named `name`) of the instance (or the
    /// root) that this walk names; `None` when it names an element that
    /// makes no instance.
    pub(crate) fn into_element(mut self, i: ElemRef, name: &str) -> Option<Walk> {
        match std::mem::replace(&mut self.end, PathEnd::Root) {
            PathEnd::Root => {}
            PathEnd::Instance(level) => self.levels.push(level),
            PathEnd::Element(_) => return None,
        }
        self.end = PathEnd::Element(i);
        if !self.path.is_empty() {
            self.path.push('.');
        }
        self.path.push_str(&name.to_ascii_lowercase());
        Some(self)
    }
}

/// What a path names when it names more than one element.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Want {
    /// An element (`element_info`, `resolve_element`): HSPICE's element
    /// rule first (the device of that name in the first instance with the
    /// full name before the last `.`), else the instance rule.
    Element,
    /// A scope: the instance rule (the `X` line of the first instance
    /// created with that full name), else a device.
    Instance,
}
