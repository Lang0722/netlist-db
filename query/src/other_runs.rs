//! The caveats of the runs other than the first: the `.alter` blocks that
//! change a definition, an element, an option, the temperature or the
//! nodes that `.connect` joins, and the analyses that sweep a name. The
//! answers describe the first run, with these caveats: parameter
//! resolution (`crate::params`), `crate::element_info`, `crate::subckts`
//! and the net queries (`crate::nets`) add them.

use crate::{
    Netlist,
    intern::Sym,
    model::{ConnectDef, DefId, ElemRef, Parhier, ROOT},
    netkey::DefNets,
    paths::Walk,
};

impl Netlist {
    /// The caveats of `.alter` blocks that set `.option parhier`, or that
    /// redefine a definition of the path `w`, an `X` line of the path or
    /// the element at its end.
    pub(crate) fn alter_caveats(&self, w: &Walk) -> Vec<String> {
        let mut out = Vec::new();
        if self.alters.is_empty() {
            return out;
        }
        let parhier = self.syms.get("parhier");
        for p in self.options.iter().filter(|p| Some(p.name) == parhier) {
            if let Some(a) = p.alter {
                out.push(format!(
                    "`.option parhier` is set again by .alter #{a} at {}: this answer uses the first run's parhier ({}), and a later run can take other definitions (golden `alter`: the changes of the `.alter` blocks accumulate over the runs)",
                    self.loc_string(p.loc),
                    match self.parhier {
                        Parhier::Local => "local",
                        Parhier::Global => "global",
                    }
                ));
            }
        }
        out.extend(self.path_alter_caveats(w));
        out
    }

    /// The caveats of `.alter` blocks that redefine a definition of the
    /// path `w`, an `X` line of the path or the element at its end.
    pub(crate) fn path_alter_caveats(&self, w: &Walk) -> Vec<String> {
        let mut out = Vec::new();
        for level in w.instances() {
            out.extend(self.def_alter_caveats(level.def()));
        }
        for (holder, i) in w.elements() {
            out.extend(self.elem_alter_caveats(holder, i));
        }
        out
    }

    /// The caveat of each `.alter` block that defines `d` again.
    pub(crate) fn def_alter_caveats(&self, d: DefId) -> Vec<String> {
        if self.alters.is_empty() || d == ROOT {
            return Vec::new();
        }
        let def = &self.defs[d.idx()];
        let parent = def.parent.unwrap_or(ROOT);
        self.defs[parent.idx()]
            .nested
            .iter()
            .map(|&other| &self.defs[other.idx()])
            .filter(|o| o.name == def.name)
            .filter_map(|o| {
                o.alter.map(|a| {
                    format!(
                        "subckt `{}` is defined again by .alter #{a} at {}: this answer describes the first run",
                        self.def_display(d),
                        self.loc_string(o.loc)
                    )
                })
            })
            .collect()
    }

    /// The caveat of each `.alter` line that changes element `i` of
    /// `holder`.
    pub(crate) fn elem_alter_caveats(&self, holder: DefId, i: ElemRef) -> Vec<String> {
        if self.alters.is_empty() {
            return Vec::new();
        }
        let elements = &self.defs[holder.idx()].elements;
        let name = self.element(holder, i).name;
        elements
            .iter()
            .filter(|o| o.name == name)
            .filter_map(|o| {
                o.alter.map(|a| {
                    format!(
                        "`{}` is changed by .alter #{a} at {}: this answer describes the first run (golden `alter`: the changes of the `.alter` blocks accumulate over the runs)",
                        self.syms.name(name),
                        self.loc_string(o.loc)
                    )
                })
            })
            .collect()
    }

    /// The caveats of the analyses of the first run that sweep the name
    /// `n` (a parameter, a source, `temp`): the answer gives the value of
    /// the deck, the nominal one, which is the `.op` value (golden
    /// `sweep_op`).
    pub(crate) fn swept_caveats(&self, n: Sym) -> Vec<String> {
        // `swept` is sorted by name
        let at = self.swept.partition_point(|s| s.name < n);
        self.swept[at..]
            .iter()
            .take_while(|s| s.name == n)
            .map(|s| {
                let via = s.data.map_or(String::new(), |block| {
                    format!(
                        " (a parameter of the `.data` block `{}` at {})",
                        self.syms.name(block.name),
                        self.loc_string(block.loc)
                    )
                });
                format!(
                    "`{}` is swept by .{} at {}{via}; this is the nominal value, the one of the deck, which is the `.op` value",
                    self.syms.name(n),
                    s.cmd,
                    self.loc_string(s.loc)
                )
            })
            .collect()
    }

    /// The caveats of the `.temp` lines of `.alter` blocks: they set the
    /// temperature of the later runs.
    pub(crate) fn temp_alter_caveats(&self) -> Vec<String> {
        self.temps
            .iter()
            .filter_map(|p| {
                p.alter.map(|a| {
                    format!(
                        "the temperature is set again by .alter #{a} at {}: this is the first run's temperature",
                        self.loc_string(p.loc)
                    )
                })
            })
            .collect()
    }

    /// The caveats of the `.connect` statements of `.alter` blocks of the
    /// definition of `nets` that name a node of net `key` (asked with the
    /// key `asked`, before `.connect`): they are not applied (see
    /// `crate::netkey`).
    pub(crate) fn connect_alter_caveats(
        &self,
        nets: &DefNets<'_>,
        key: u32,
        asked: u32,
    ) -> Vec<String> {
        let on_net = |c: &ConnectDef| {
            [c.node1, c.node2].iter().any(|&s| {
                let k = self.net_key(s);
                k == asked || nets.joined(k) == key
            })
        };
        self.defs[nets.def().idx()]
            .connects
            .iter()
            .filter(|c| on_net(c))
            .filter_map(|c| {
                let a = c.alter?;
                Some(format!(
                    "`.connect {} {}` of .alter #{a} at {} joins these nodes in the later runs: this answer describes the first run",
                    self.syms.name(c.node1),
                    self.syms.name(c.node2),
                    self.loc_string(c.loc)
                ))
            })
            .collect()
    }

    /// The caveats of the `.option <name>` items of `.alter` blocks.
    pub(crate) fn option_alter_caveats(&self, name: &str) -> Vec<String> {
        let Some(sym) = self.syms.get(name) else {
            return Vec::new();
        };
        self.options
            .iter()
            .filter(|p| p.name == sym)
            .filter_map(|p| {
                p.alter.map(|a| {
                    format!(
                        "`.option {name}` is set again by .alter #{a} at {}: this is the first run's value",
                        self.loc_string(p.loc)
                    )
                })
            })
            .collect()
    }
}
