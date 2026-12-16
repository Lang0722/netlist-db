#include "query/dspf/back_annotated/attach.h"

#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "deck/paths.h"
#include "query/defs.h"
#include "query/dspf/back_annotated/names.h"
#include "query/dspf/diags.h"
#include "query/dspf/format/scanner.h"
#include "query/netkey.h"
#include "query/paths/walk.h"
#include "query/show.h"
#include "text/chars.h"

namespace spice::query::dspf {

namespace {

using std::string;
using std::string_view;

// One `.option sim_dspf`: the file and the scope as written (no scope:
// empty), and its line
struct SimDspfOption {
    string file;
    string scope;
    LocIdx loc;
};

// The scopes of a `.option sim_dspf`, and the instance that the X lines
// below them bind in: the instance of an instance path, else an instance
// of the definition that sees the definitions it is written inside.
struct Scoped {
    Target target;
    BindScope bind;
};

// The items named `name` of the first run, in order
std::vector<const ParamDef*> options_named(const Database& db, string_view name) {
    std::vector<const ParamDef*> found;
    Sym sym;
    if (!db.names.find(name, sym)) return found;
    for (const ParamDef& p : db.options) {
        if (p.alter == 0 && p.name == sym) found.push_back(&p);
    }
    return found;
}

// `.option sim_dspf_rail=on` (the last one of the first run)
bool sim_dspf_rail(const Database& db) {
    const std::vector<const ParamDef*> items = options_named(db, "sim_dspf_rail");
    if (items.empty()) return false;
    const ParamDef& p = *items.back();
    if (p.has_num && p.num != 0) return true;
    if (!p.has_text) return false;
    const string text = span_text(db, p.text);
    string_view value = trim_end(trim_start(text));
    const auto is_quote = [](char c) { return c == '\'' || c == '"'; };
    while (!value.empty() && is_quote(value.front())) value.remove_prefix(1);
    while (!value.empty() && is_quote(value.back())) value.remove_suffix(1);
    for (const string_view on : {"on", "1", "yes", "true"}) {
        if (equals_ignore_case(value, on)) return true;
    }
    return false;
}

// Each `.option sim_dspf` of the first run that names a file
std::vector<SimDspfOption> sim_dspf_options(const Database& db) {
    std::vector<SimDspfOption> options;
    for (const ParamDef* p : options_named(db, "sim_dspf")) {
        if (!p->has_text) continue;
        const string text = span_text(db, p->text);
        string_view rest = text;
        string_view first;
        string_view second;
        if (!next_word(rest, first)) continue;
        SimDspfOption option;
        option.loc = p->loc;
        if (next_word(rest, second)) {
            option.scope = string(first);
            option.file = string(second);
        } else {
            option.file = string(first);
        }
        options.push_back(std::move(option));
    }
    return options;
}

// The scope of an instance of `def` that sees the definitions that `def`
// is written inside
BindScope definition_scope(const Database& db, DefId def) {
    return BindScope{def, root_context(db, def)};
}

// The instance that the scope `scope` of a `.option sim_dspf` names: its
// path as written (`/` or `.` between the names), else, for one name, the
// instance whose name is that name with an `X` in front. HSPICE reads the
// scope `top` as the instance `xtop` when there is one, also when `top`
// is a subckt (kit `scripts/hspice_kit/dspf_hier`: `hier_scope_twice`,
// `hier_scope_x_dropped`).
bool instance_scope(const Database& db, string_view scope, Scoped& scoped) {
    string path = ascii_lower(scope);
    for (char& c : path) {
        if (c == '/') c = '.';
    }
    std::vector<string> readings = {path};
    if (path.find('.') == string::npos) readings.push_back("x" + path);
    for (const string& reading : readings) {
        Walk walked;
        QueryError ignored;
        if (!walk(db, reading, Want::Instance, walked, ignored)) continue;
        if (walked.end != Walk::End::Instance) continue;
        scoped.target = Target{Target::Kind::Instance, walked.path, walked.end_instance.def()};
        scoped.bind = walked.end_instance.scope;
        return true;
    }
    return false;
}

// The scopes that the scope `scope` of a `.option sim_dspf` names: the
// root with no scope, else an instance path, else a definition. False
// when it names neither.
bool sim_dspf_target(const Database& db, string_view scope, Scoped& scoped) {
    if (scope.empty()) {
        const DefId root = db.root.kind == Root::Kind::Subckt ? db.root.subckt : kRoot;
        scoped.target = Target{Target::Kind::Instance, "", root};
        scoped.bind = definition_scope(db, root);
        return true;
    }
    if (instance_scope(db, scope, scoped)) return true;
    const DefLookup found = find_def(db, scope);
    if (found.kind != DefLookup::Kind::Found) return false;
    scoped.target = Target{Target::Kind::Def, "", found.def};
    scoped.bind = definition_scope(db, found.def);
    return true;
}

// The sink of a back-annotated file: the blocks, with their `*|I` records
// resolved as they come
class BackAnnotSink : public Sink {
  public:
    // A sink for a file of `blocks` blocks
    BackAnnotSink(Resolver& resolver, std::size_t blocks) : resolver_(resolver) {
        nets.reserve(blocks);
    }

    void block(const ReadBlock& read) override {
        const BlockBuf& buf = read.buf;
        const auto index = static_cast<std::uint32_t>(nets.size());
        for (const InstPin& pin : buf.inst_pins) {
            resolver_.record(index, buf.name, buf.written(pin.instance), buf.written(pin.pin));
        }
        nets.push_back(held_net(read));
    }

    std::vector<DspfNet> nets;

  private:
    Resolver& resolver_;
};

// Whether the file `path` can be opened to read it
bool can_open(const string& path) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) return false;
    std::fclose(file);
    return true;
}

// Sets `dspf` to the back-annotated file at `path` (as the load found it:
// `stamp`) of `option`, whose scope is `scoped`: reads its facts, matches
// each `*|NET` name to a net of the scope (as written, else as a path
// below the scope), then reads its blocks, matching each `*|I` record to
// a pin. The diagnostics of the names that do not fit go to `diags`.
bool back_annotate(const Database& db, const SimDspfOption& option, const Scoped& scoped,
                   const string& path, const Stamp& stamp, bool rail, BackAnnotatedDspf& dspf,
                   std::vector<Diag>& diags, ReadError& error) {
    Heads heads;
    if (!read_facts(path, WantWords::No, heads, error.message)) return false;
    Resolver resolver(db, scoped.bind, heads.facts.chars);
    std::vector<std::uint32_t> keys;
    keys.reserve(heads.names.size());
    for (const string& name : heads.names) {
        keys.push_back(asked_key(db, name));
        resolver.block(static_cast<std::uint32_t>(keys.size() - 1), name, keys.back());
    }
    auto source = std::make_shared<Source>();
    source->path = path;
    source->stamp = stamp;
    source->facts = std::move(heads.facts);

    Lines lines;
    if (!lines.open(path, LineStart{}, Ahead::Thread, error.message)) return false;
    BackAnnotSink sink(resolver, keys.size());
    if (!Scanner(source->facts, sink).run(lines)) {
        error.message = lines.error();
        return false;
    }
    // the second pass read the blocks that the first one named: the keys
    // of the first go with them
    if (!stamp.check(path, error)) return false;
    if (sink.nets.size() != keys.size()) {
        error.changed = true;
        return false;
    }
    for (std::size_t k = 0; k < keys.size(); ++k) sink.nets[k].key = keys[k];

    NameFit fit = resolver.finish();
    const DefId def = scoped.target.def;
    const string scope_name = def_name(db, def);
    const FitPlace place{option.file, option.loc, scope_name};
    unmatched_diag(fit.unmatched, sink.nets.size(), place, diags);
    fit_diags(fit, place, diags);
    std::vector<const DspfNet*> big;
    for (const DspfNet& net : sink.nets) {
        if (net.unchecked) big.push_back(&net);
    }
    too_large_diag(big, option.loc, diags);

    dspf.blocks = DspfBlocks(option.file, std::move(source), std::move(sink.nets));
    dspf.scope = option.scope;
    dspf.target = scoped.target;
    dspf.rail = rail;
    dspf.fit.unmatched = fit.unmatched_blocks();
    dspf.fit.below = std::move(fit.below);
    dspf.fit.pins = fit.pins;
    dspf.fit.hierarchical = fit.hierarchical;
    dspf.fit.not_expanded = std::move(fit.not_expanded);
    return true;
}

} // namespace

void attach_sim_dspf(Database& db, std::vector<Diag>& diags) {
    const bool rail = sim_dspf_rail(db);
    for (const SimDspfOption& option : sim_dspf_options(db)) {
        const string path = join_path(folder_of(db.files[option.loc.file].path), option.file);
        Stamp stamp;
        string ignored;
        if (!Stamp::of(path, stamp, ignored) || !can_open(path)) {
            diags.push_back(file_missing(option.file, path, option.loc));
            continue;
        }
        Scoped scoped;
        if (!sim_dspf_target(db, option.scope, scoped)) {
            diags.push_back(scope_unknown(option.scope, option.file, option.loc));
            continue;
        }
        BackAnnotatedDspf dspf;
        std::vector<Diag> found;
        ReadError error;
        if (!back_annotate(db, option, scoped, path, stamp, rail, dspf, found, error)) {
            // (the diagnostics of the names come once the file is read)
            diags.push_back(read_failed(option.file, error, option.loc));
            continue;
        }
        for (Diag& d : found) diags.push_back(std::move(d));
        db.sim_dspf.push_back(std::move(dspf));
    }
}

} // namespace spice::query::dspf
