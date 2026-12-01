//! The lowering of the dot statements: `.model` cards, `.param` functions,
//! `.option` items (with `parhier`, `tnom` and the bin options), and the
//! analysis and output commands (`.temp`, `.hdl`, the sweeps).

use super::{Lower, kv_param, range32, sweeps::SWEEPING, tref, value_param};
use crate::{
    api::Level,
    intern::Sym,
    model::{BinOptions, CardParam, DefId, Diag, FuncDef, LocIdx, ModelDef, ParamDef, Parhier},
    show::plural,
    text::{has_braces, line_at, next_token, value_start},
};
use netlist_db::{
    Span,
    ast::{
        ModelBuilder, ModelTypeBuilder, ParamFuncBuilder, TokenBuilder, UnknownBuilder,
        ValueBuilder,
    },
    models::options::{OptionItem, bin_number, wnflag_item},
    parser::canonical_cmd,
};

/// The analysis and output commands that the parser keeps without an
/// error. The queries do not use them (except `.temp`).
const ANALYSIS: [&str; 15] = [
    "tran", "op", "dc", "ac", "temp", "print", "probe", "meas", "measure", "hdl", "save", "tf",
    "noise", "sens", "four",
];

/// The model types that the parser knows (see [`model_type`]).
pub(super) const MODEL_TYPES: [&str; 16] = [
    "amp", "c", "core", "d", "l", "njf", "nmos", "npn", "opt", "pjf", "pmos", "pnp", "r", "u", "w",
    "s",
];

/// The bin options read so far (see [`BinOptions`]): the last plain number
/// of `scale`, `scalm`, `defl` and `defw`, and the last `wnflag`, of the
/// top level of the first run.
#[derive(Default)]
pub(super) struct BinOptionReader {
    scale: Option<f64>,
    scalm: Option<f64>,
    defl: Option<f64>,
    defw: Option<f64>,
    wnflag: Option<bool>,
}

impl BinOptionReader {
    /// Reads the top-level first-run `.option` item `key` (with `value`, in
    /// file `text`) with the rules of the model selector
    /// (`netlist_db::models::options`): only a plain number sets `scale`,
    /// `scalm`, `defl` and `defw`, and `wnflag` is set by a bare item, a
    /// number, or a number in quotes.
    fn read(&mut self, key: &str, value: Option<&ValueBuilder>, text: &str) {
        let numbers = [
            ("scale", &mut self.scale),
            ("scalm", &mut self.scalm),
            ("defl", &mut self.defl),
            ("defw", &mut self.defw),
        ];
        if let Some((_, number)) = numbers
            .into_iter()
            .find(|(k, _)| k.eq_ignore_ascii_case(key))
        {
            if let Some(&ValueBuilder::Num(x)) = value {
                *number = Some(x);
            }
        } else if key.eq_ignore_ascii_case("wnflag") {
            let flag = wnflag_item(option_item(value, text));
            if flag.is_some() {
                self.wnflag = flag;
            }
        }
    }

    /// The bin options of the deck: a last number of 0 or less gives the
    /// default back.
    pub(super) fn options(&self) -> BinOptions {
        let d = BinOptions::default();
        BinOptions {
            scale: bin_number(self.scale, d.scale),
            scalm: bin_number(self.scalm, d.scalm),
            defl: bin_number(self.defl, d.defl),
            defw: bin_number(self.defw, d.defw),
            wnflag: self.wnflag.unwrap_or(d.wnflag),
        }
    }
}

/// The value of an `.option` item (in file `text`) as the option rules of
/// the model selector read it.
pub(super) fn option_item<'t>(value: Option<&ValueBuilder>, text: &'t str) -> OptionItem<'t> {
    match value {
        None => OptionItem::Bare,
        Some(&ValueBuilder::Num(x)) => OptionItem::Number(x),
        Some(&ValueBuilder::Expr(sp)) => OptionItem::Text(&text[sp.start..sp.end()]),
    }
}

/// The analysis and output commands of the reported lines, each with one
/// diagnostic at its first line that gives the count.
#[derive(Default)]
pub(super) struct AnalysisCounts {
    commands: Vec<AnalysisCount>,
}

/// One command of [`AnalysisCounts`].
struct AnalysisCount {
    /// The command, one of [`ANALYSIS`].
    cmd: &'static str,
    count: usize,
    /// The first line.
    loc: LocIdx,
    /// The place of its diagnostic: the number of load diagnostics before
    /// the first line.
    at: usize,
}

impl AnalysisCounts {
    /// Counts command `cmd` at `loc`, where the load has `diags` diagnostics
    /// so far.
    fn count(&mut self, cmd: &'static str, loc: LocIdx, diags: usize) {
        match self.commands.iter_mut().find(|c| c.cmd == cmd) {
            Some(c) => c.count += 1,
            None => self.commands.push(AnalysisCount {
                cmd,
                count: 1,
                loc,
                at: diags,
            }),
        }
    }

    /// Puts the diagnostic of each command into `diags`, the diagnostics of
    /// the load, at its first line.
    pub(super) fn write_into(self, diags: &mut Vec<Diag>) {
        // the commands are in the order of their first lines, and each
        // diagnostic before goes in first
        for (k, c) in self.commands.into_iter().enumerate() {
            let lines = plural(c.count, "line", "lines");
            let note = if c.cmd == "temp" {
                " (its first value is the temperature that `temper` gives)"
            } else {
                ""
            };
            let diag = Diag {
                level: Level::Info,
                code: "analysis_commands",
                message: format!(
                    "{} `.{}` {lines}: analysis and output commands are not simulated by the queries{note}",
                    c.count, c.cmd
                ),
                loc: Some(c.loc),
            };
            diags.insert(c.at + k, diag);
        }
    }
}

impl<'p> Lower<'p> {
    /// Lowers the `.model` card `m` of file `pid` into `def`, with its
    /// `key=value` items in `Def::card_params`. A second card with the name
    /// of one in the same scope is an error: HSPICE aborts on the same card
    /// read twice (a file included twice, golden `inc_twice_params`). Two
    /// cards on different lines were not probed; they get the same error.
    pub(super) fn model(&mut self, m: &ModelBuilder, pid: usize, def: DefId) {
        let text: &'p str = &self.texts[pid];
        let first = self.net.defs[def.idx()].card_params.len();
        for kv in &m.params {
            let p = kv_param(&mut self.net.syms, text, pid as u32, kv, self.alter);
            self.net.defs[def.idx()]
                .card_params
                .push(CardParam::new(&p));
        }
        let params = range32(first, self.net.defs[def.idx()].card_params.len());
        let syms = &mut self.net.syms;
        let kind = match m.model_type {
            ModelTypeBuilder::Unknown(sp) => syms.intern(&text[sp.start..sp.end()]),
            ref known => {
                // the type as the deck spells it: the token after the name
                let ty = model_type(known, text);
                let spelled = next_token(text.as_bytes(), m.name.end())
                    .and_then(|at| text.get(at..at + ty.len()))
                    .filter(|w| w.eq_ignore_ascii_case(ty));
                match spelled {
                    Some(w) => syms.intern(w),
                    None => syms.builtin(ty),
                }
            }
        };
        let model = ModelDef {
            name: syms.intern(&text[m.name.start..m.name.end()]),
            kind,
            loc: LocIdx {
                file: pid as u32,
                line: m.name.line_num.get(),
            },
            alter: self.alter,
            // the last `level` key wins (golden `ind_level_twice`)
            level: m
                .params
                .iter()
                .rfind(|kv| text[kv.k.start..kv.k.end()].eq_ignore_ascii_case("level"))
                .map(|kv| match kv.v {
                    ValueBuilder::Num(x) => Some(x),
                    ValueBuilder::Expr(_) => None,
                }),
            params,
        };
        if self.alter.is_none() {
            self.first_card(def, model.name, model.loc);
        }
        self.net.defs[def.idx()].models.push(model);
    }

    /// Records the first-run card `name` of scope `def` at `loc`, or reports
    /// it as a duplicate of the first card of that name.
    fn first_card(&mut self, def: DefId, name: Sym, loc: LocIdx) {
        let site = self.includes.site();
        match self.model_first.get(&(def, name)) {
            None => {
                self.model_first
                    .insert((def, name), FirstCard { loc, site });
            }
            Some(&first) => {
                let what = self
                    .includes
                    .read_twice(self.paths, first.loc, loc, first.site, site)
                    .unwrap_or_else(|| format!("the first is at {}", self.loc_str(first.loc)));
                let message = format!(
                    "duplicated model definition `{}` ({what}): HSPICE rejects this deck. Queries use the first definition",
                    self.net.syms.name(name)
                );
                self.diag(Level::Error, "duplicate_model", message, Some(loc));
            }
        }
    }

    /// Lowers the `.param` function `f` of file `pid` into `def`. `report`
    /// is false on a later visit of the file.
    pub(super) fn func(&mut self, f: &ParamFuncBuilder, pid: usize, def: DefId, report: bool) {
        let text: &'p str = &self.texts[pid];
        let file = pid as u32;
        let syms = &mut self.net.syms;
        let func = FuncDef {
            name: syms.intern(&text[f.name.start..f.name.end()]),
            args: f
                .args
                .iter()
                .map(|a| syms.intern(&text[a.start..a.end()]))
                .collect(),
            body: tref(file, f.body.start, f.body.end()),
            loc: LocIdx {
                file,
                line: f.name.line_num.get(),
            },
            alter: self.alter,
        };
        if report {
            self.quote_check(func.body, func.loc);
            if func.args.is_empty() {
                let message = format!(
                    "the `.param` function `{}` has no arguments: HSPICE P-2019.06 gives a syntax error at the empty `()` and rejects the deck (golden `func_zero_args`). Write a `.param` with no `()`",
                    self.net.syms.name(func.name)
                );
                self.diag(Level::Error, "func_no_args", message, Some(func.loc));
            }
        }
        self.net.defs[def.idx()].funcs.push(func);
    }

    /// Lowers one `.option` item. `report` is false on a later visit of
    /// the file. `top`: the item is at the top level, the only place where
    /// `parhier` sets the mode (deck `oph_sub`). `tnom` is read there only
    /// too, as the model selector reads it (not probed).
    pub(super) fn option(
        &mut self,
        key: &Span,
        value: Option<&ValueBuilder>,
        pid: usize,
        top: bool,
        report: bool,
    ) {
        let texts = self.texts;
        let text: &'p str = &texts[pid];
        let file = pid as u32;
        let name = self.net.syms.intern(&text[key.start..key.end()]);
        let loc = LocIdx {
            file,
            line: key.line_num.get(),
        };
        let p = match value {
            Some(v) => value_param(
                name,
                v,
                text,
                file,
                key.line_num.get(),
                value_start(text, key.end()),
                self.alter,
            ),
            None => ParamDef {
                name,
                text: None,
                num: None,
                loc,
                alter: self.alter,
            },
        };
        let first_run_top = top && self.alter.is_none();
        if first_run_top && self.net.syms.name(name).eq_ignore_ascii_case("parhier") {
            self.parhier(&p, text, loc, report);
        }
        if first_run_top && self.net.syms.name(name).eq_ignore_ascii_case("tnom") && p.num.is_some()
        {
            self.net.tnom = Some(p.clone());
        }
        if first_run_top {
            self.bins.read(&text[key.start..key.end()], value, text);
        }
        self.net.options.push(p);
    }

    /// Reads the top-level first-run `.option parhier` item `p` of file
    /// `text`, on line `loc`.
    fn parhier(&mut self, p: &ParamDef, text: &str, loc: LocIdx, report: bool) {
        let value = p
            .text
            .map(|t| text[t.start as usize..t.end as usize].trim())
            .unwrap_or_default();
        // `.option parhier` alone means `local` (deck `oph_flag`)
        if value.is_empty() || value.eq_ignore_ascii_case("local") {
            self.net.parhier = Parhier::Local;
        } else if value.eq_ignore_ascii_case("global") {
            self.net.parhier = Parhier::Global;
        } else if report {
            let message = format!(
                "`.option parhier={value}`: the value is not `local` or `global`, so it is ignored"
            );
            self.diag(Level::Warning, "bad_option_value", message, Some(loc));
        }
    }

    /// Lowers an analysis or output command (an unknown command has an
    /// error of its own).
    pub(super) fn command(&mut self, cmd: &UnknownBuilder, pid: usize, report: bool) {
        let texts = self.texts;
        let text: &'p str = &texts[pid];
        let name = &text[cmd.cmd.start..cmd.cmd.end()];
        let loc = LocIdx {
            file: pid as u32,
            line: cmd.cmd.line_num.get(),
        };
        if self.alter.is_none()
            && let Some(&swept) = SWEEPING.iter().find(|c| c.eq_ignore_ascii_case(name))
        {
            self.record_sweeps(swept, &cmd.tokens, text, loc);
        }
        // HSPICE reads the short and long forms of some commands:
        // `.te` and `.temperature` are `.temp` (decks `ab_temp_*`)
        let canonical = canonical_cmd(&name.to_ascii_lowercase()).to_owned();
        let Some(&known) = ANALYSIS.iter().find(|c| **c == canonical) else {
            return;
        };
        // a `.hdl` line of an `.alter` block is not in the first run
        self.net.hdl |= known == "hdl" && self.alter.is_none();
        if known == "temp" {
            self.temp(cmd, text, loc, report);
        }
        if report && matches!(known, "print" | "probe") {
            self.braces_output(name, text, cmd.cmd.start, loc);
        }
        if report {
            self.analysis.count(known, loc, self.net.diags.len());
        }
    }

    /// Lowers the `.temp` line `cmd` (on line `loc` of file `text`): its
    /// first value, or a warning when it has none.
    fn temp(&mut self, cmd: &UnknownBuilder, text: &str, loc: LocIdx, report: bool) {
        let name = &text[cmd.cmd.start..cmd.cmd.end()];
        let first_temp = match cmd.tokens.first() {
            Some(TokenBuilder::Value(v)) => Some(*v),
            // The parser gives no tokens for `.temp 50,75`. As measured, HSPICE
            // splits the values of `.temp` at commas and a `$` right after a
            // number starts a comment (decks `t_comma`, `t_comma_sp`,
            // `t_comma_end`, `t_dollar_tight`). The model selector's
            // `first_temp` holds that rule, so both tools read one value.
            None => {
                let raw = &text[cmd.raw.start..cmd.raw.end()];
                let word = netlist_db::eval::first_temp(raw);
                (!word.is_empty()).then(|| {
                    // `first_temp` gives a slice of `raw`: its place in the
                    // file is the place of `raw` plus its offset in `raw`
                    let start = cmd.raw.start + (word.as_ptr() as usize - raw.as_ptr() as usize);
                    let end = start + word.len();
                    ValueBuilder::Expr(Span::new(start, end, cmd.raw.line_num.get()))
                })
            }
            _ => None,
        };
        if let Some(v) = &first_temp {
            // `.TEMP` spells the name `temp`
            let temp = self.net.syms.intern(name);
            let from = Some(cmd.cmd.end());
            let p = value_param(temp, v, text, loc.file, loc.line, from, self.alter);
            self.net.temps.push(p);
        } else if report {
            // `.temp` with no value: the line is kept, but it gives no
            // temperature (not probed)
            let message = format!(
                "the `.{name}` line has no value that the loader reads, so it gives no temperature. Write `.temp 25`. Line: `{}`",
                line_at(text, cmd.cmd.start)
            );
            self.diag(Level::Warning, "temp_not_read", message, Some(loc));
        }
    }

    /// Warns about the `.print` or `.probe` line `name` at byte `start` of
    /// `text` (on line `loc`) when it has braces (golden `brace_print`,
    /// `brace_probe`, `brace_probe_quoted`; the parser fails the other
    /// commands with braces).
    fn braces_output(&mut self, name: &str, text: &str, start: usize, loc: LocIdx) {
        if !has_braces(text, start) {
            return;
        }
        let message = format!(
            "HSPICE P-2019.06 reads `{{` and `}}` as `[` and `]`: it ignores this `.{name}` output (a syntax error, or an output of a node such as `[a]` that it does not find), with a warning, and runs the deck. Line: `{}`",
            line_at(text, start)
        );
        self.diag(Level::Warning, "braces_output", message, Some(loc));
    }
}

/// The first first-run `.model` card of a name in a scope.
#[derive(Debug, Clone, Copy)]
pub(super) struct FirstCard {
    loc: LocIdx,
    /// The read of its file (see [`super::include::IncludeWalk`]).
    site: Option<u32>,
}

/// The name of a model type, in lowercase.
fn model_type<'t>(t: &ModelTypeBuilder, text: &'t str) -> &'t str {
    match t {
        ModelTypeBuilder::AMP => "amp",
        ModelTypeBuilder::C => "c",
        ModelTypeBuilder::CORE => "core",
        ModelTypeBuilder::D => "d",
        ModelTypeBuilder::L => "l",
        ModelTypeBuilder::NJF => "njf",
        ModelTypeBuilder::NMOS => "nmos",
        ModelTypeBuilder::NPN => "npn",
        ModelTypeBuilder::OPT => "opt",
        ModelTypeBuilder::PJF => "pjf",
        ModelTypeBuilder::PMOS => "pmos",
        ModelTypeBuilder::PNP => "pnp",
        ModelTypeBuilder::R => "r",
        ModelTypeBuilder::U => "u",
        ModelTypeBuilder::W => "w",
        ModelTypeBuilder::S => "s",
        ModelTypeBuilder::Unknown(span) => &text[span.start..span.end()],
    }
}
