#include "query/hier/messages.h"

#include <filesystem>

#include "query/show.h"
#include "text/chars.h"

namespace spice::query {

namespace {

using std::string;
using std::to_string;

// `name` between backticks, as the messages name things
string ticked(std::string_view name) { return "`" + string(name) + "`"; }

// "`x1` in subckt `a` calls subckt `c`, which has no visible definition":
// the start of the messages of an X line with no visible definition
string no_definition(const Database& db, const UnresolvedLine& line) {
    const Element& x = db.def(line.def).elements[line.elem];
    const std::string_view callee = x.callee == kNoSym ? "" : db.name(x.callee);
    return ticked(db.name(x.name)) + " " + def_place(db, line.def) + " calls subckt " +
           ticked(callee) + ", which has no visible definition";
}

// "`x1` in subckt `a` calls `c`: no subckt; can be Verilog-A": short, as a
// deck loaded without its cell library has one for each X line
string can_be_verilog_a(const Database& db, const UnresolvedLine& line) {
    const Element& x = db.def(line.def).elements[line.elem];
    const std::string_view callee = x.callee == kNoSym ? "" : db.name(x.callee);
    return ticked(db.name(x.name)) + " " + def_place(db, line.def) + " calls " + ticked(callee) +
           ": no subckt; can be Verilog-A";
}

// On which of the instance paths of its definition `line` has no
// definition: " on 2 of the 3 instance paths of `a`", or nothing to say
string paths_without_definition(const Database& db, const UnresolvedLine& line) {
    const string shown = ticked(def_name(db, line.def));
    if (line.missing.has_count() && line.total.has_count()) {
        if (line.def == kRoot) return "";
        const std::uint64_t missing = line.missing.count;
        const std::uint64_t total = line.total.count;
        if (missing == 1 && total == 1) return " on the one instance path of " + shown;
        if (missing == total) return " on all " + to_string(total) + " instance paths of " + shown;
        return " on " + to_string(missing) + " of the " + to_string(total) +
               " instance paths of " + shown;
    }
    if (line.contexts > 1) {
        return " in " + to_string(line.failing_contexts) + " of the " + to_string(line.contexts) +
               " lookup contexts of " + shown;
    }
    return "";
}

} // namespace

Diag cycle_diag(const Database& db, const std::vector<CycleStep>& steps, bool reached) {
    string chain;
    for (const CycleStep& step : steps) {
        const Element& x = db.def(step.def).elements[step.elem];
        chain += ticked(def_name(db, step.def)) + " (" + ticked(db.name(x.name)) + ") -> ";
    }
    const string first = ticked(def_name(db, steps[0].def));
    chain += first;
    const CycleStep& last = steps.back();

    const string rule =
        "HSPICE rejects a deck where an instance path goes through such a cycle (\"defined "
        "recursively\"), also when the inner instance binds its `X` lines to other definitions, "
        "so that the expansion would end (golden `hier_reentry`)";
    Level level = Level::Warning;
    string effect;
    if (db.root.kind == Root::Kind::None) {
        effect = rule + ". The deck has no top-level instances, so the copies of these "
                        "definitions are unknown";
    } else if (reached) {
        level = Level::Error;
        effect = rule + ". The copies of these definitions and of the definitions below them, "
                        "and the expanded totals, are unknown";
    } else {
        effect = "No instance path from the root goes through it, so it makes no instances, and "
                 "HSPICE runs the deck (golden `hier_unused_cycle_unres`). " +
                 rule;
    }
    return diag(level, "subckt_cycle",
                "call cycle: " + chain + ": an instance of " + first +
                    " is inside an instance of " + first + ". " + effect,
                db.def(last.def).elements[last.elem].loc);
}

bool is_builtin_model_type(std::string_view type) {
    return is_one_of(type, {"amp", "c",   "core", "csw", "d",    "l",   "lpnp", "nmf",
                            "njf", "nmos", "npn", "opt", "pjf",  "plot", "pmf",  "pmos",
                            "pnp", "r",   "s",    "sp",  "sw",   "u",   "w"});
}

Diag unresolved_on_path(const Database& db, const UnresolvedLine& line, OtherDefinition other,
                        Sym model_type) {
    const LocIdx loc = db.def(line.def).elements[line.elem].loc;
    switch (other) {
    case OtherDefinition::Protected:
        return diag(Level::Warning, "unresolved_subckt",
                    no_definition(db, line) + paths_without_definition(db, line) +
                        ": a `.prot` region, which is not parsed, can define it (golden "
                        "`prot_subckt`: HSPICE runs the deck)",
                    loc);
    case OtherDefinition::Model:
        return diag(Level::Warning, "unresolved_subckt",
                    can_be_verilog_a(db, line) + " (`.model` type " +
                        ticked(db.name(model_type)) + ")",
                    loc);
    case OtherDefinition::Hdl:
        return diag(Level::Warning, "unresolved_subckt",
                    can_be_verilog_a(db, line) + " (`.hdl` line)", loc);
    case OtherDefinition::None:
        break;
    }
    return diag(Level::Error, "unresolved_subckt",
                no_definition(db, line) + paths_without_definition(db, line) +
                    ": HSPICE rejects the deck",
                loc);
}

Diag unresolved_imagined(const Database& db, const UnresolvedLine& line, bool alone) {
    const Def& d = db.def(line.def);
    string why;
    if (db.root.kind == Root::Kind::None) {
        why = "the deck has no top-level instances";
    } else if (line.def == kRoot) {
        why = "the top level is not on the instance paths: `top` names the root";
    } else {
        why = ticked(def_name(db, line.def)) + " has no instances";
    }
    string own; // the context of its own
    if (line.def == kRoot) {
        own = "at the top level";
    } else if (d.parent == kNoDef) {
        own = "as if instantiated at the top level";
    } else {
        own = "as if instantiated inside an instance of " + ticked(def_name(db, d.parent)) +
              ", the definition it is written in";
    }
    const string callers = "as called from definitions with no instances";
    const string some_contexts = "in " + to_string(line.failing_contexts) + " of the " +
                                 to_string(line.contexts) + " contexts where it was checked";
    string checked;
    if (alone) {
        checked = line.contexts == 1 ? "when checked " + own
                                     : some_contexts + " (" + own + ", and " + callers + ")";
    } else {
        checked = line.contexts == 1 ? "when checked as called from a definition with no instances"
                                     : some_contexts + " (" + callers + ")";
    }
    return diag(Level::Warning, "unresolved_subckt",
                no_definition(db, line) + " " + checked + " (" + why +
                    "). HSPICE does not check a line that no instance path reaches",
                d.elements[line.elem].loc);
}

Diag port_diag(const Database& db, DefId def, std::uint32_t elem, DefId callee, bool on_path) {
    const Def& d = db.def(def);
    const Element& x = d.elements[elem];
    const string head = ticked(db.name(x.name)) + " " + def_place(db, def) + " has " +
                        to_string(d.pins_of(x).size()) + " nodes, but subckt " +
                        ticked(def_name(db, callee)) + " has " +
                        to_string(db.def(callee).ports.size()) + " ports";
    if (on_path) {
        return diag(Level::Error, "port_count_mismatch", head + ": HSPICE rejects the deck",
                    x.loc);
    }
    return diag(Level::Warning, "port_count_mismatch",
                head + "; no instance path reaches it, so HSPICE runs the deck", x.loc);
}

Diag m_diag(const Database& db, DefId def, const Element& e, const string& text, bool on_path) {
    const string head = ticked(db.name(e.name)) + " " + def_place(db, def) + " has `m=" + text +
                        "`: HSPICE rejects an element or `X` line whose multiplier is zero or "
                        "less (\"Multiplication factor(M) ... cannot be < or = zero\", golden "
                        "`elem_m_zero`, `hier_m_zero`)";
    if (on_path) {
        return diag(Level::Error, "m_not_positive",
                    head + ". The counts still count it once per instance", e.loc);
    }
    return diag(Level::Warning, "m_not_positive",
                head + ", but only on an instance path, and no instance path from the root "
                       "reaches this line, so HSPICE runs the deck (golden `elem_m_zero_unused`)",
                e.loc);
}

Diag dup_element_diag(const Database& db, DefId def, const Element& e, const Element& earlier,
                      bool on_path) {
    // (shorter than `def_place`: a file included twice gives one
    // diagnostic for each of its lines)
    const string place = def == kRoot ? "at the top level" : "in " + ticked(def_name(db, def));
    string what;
    if (earlier.loc == e.loc) {
        what = "is read twice"; // a file included twice
    } else if (earlier.loc.file == e.loc.file) {
        what = "repeats the name of line " + to_string(earlier.loc.line);
    } else {
        const std::filesystem::path path(db.files[earlier.loc.file].path);
        what = "repeats the name of " + file_line(path.filename().string(), earlier.loc.line);
    }
    const string head = ticked(db.name(e.name)) + " " + place + " " + what;
    if (on_path && db.def(def).has_if) {
        return diag(Level::Warning, "duplicate_element",
                    head + ": the lines can be in different `.if` branches, which the query "
                           "layer does not tell apart; HSPICE rejects the deck only when one run "
                           "reads both",
                    e.loc);
    }
    if (on_path) {
        return diag(Level::Error, "duplicate_element", head + ": HSPICE rejects the deck", e.loc);
    }
    return diag(Level::Warning, "duplicate_element",
                head + "; no instance path reaches it, so HSPICE runs the deck", e.loc);
}

} // namespace spice::query
