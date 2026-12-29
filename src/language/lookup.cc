// The definitions of what a place asks for, in the contexts of its level.
#include "language/lookup.h"

#include <algorithm>
#include <string>
#include <string_view>

#include "elab/rcl_line.h"
#include "hier/instance.h"
#include "netlist/connect.h"
#include "text/chars.h"

namespace spice::language {

namespace {

using std::string_view;

Target subckt_target(const Reader& reader, const SubcktDef& def) {
    return Target{Target::Kind::Subckt, reader.file_of(def.file), def.def->name};
}

Target card_target(const Reader& reader, const Item<Model>& card) {
    return Target{Target::Kind::Model, reader.file_of(card.file), card->name};
}

// The name of `def`, as it is written
Span span_of(const editor::NameDef& def) { return span_at(def.name.start, def.name.len); }

// The definition that a parameter or function read of `name` finds in `scope`
bool value_target(const Reader& reader, const ParamScope& scope, string_view name,
                  Target& found) {
    Origin origin;
    bool function = false;
    if (!scope.origin_of(name, origin)) {
        const Origin* found_function = scope.function_origin(name);
        if (found_function == nullptr) return false;
        origin = *found_function;
        function = true;
    }
    if (origin.file == nullptr || !origin.key.is_set()) return false;
    switch (origin.kind) {
    case Origin::Kind::Param:
    case Origin::Kind::Default:
    case Origin::Kind::Override:
    case Origin::Kind::Function:
    case Origin::Kind::Sweep: break;
    default: return false; // `temper`: a value of a command or of the engine
    }
    Target::Kind kind = function ? Target::Kind::Function : Target::Kind::Param;
    found = Target{kind, reader.file_of(origin.file), origin.key};
    return true;
}

// The declaration of the parameter `name` of `def`: the last `.param` of its
// body, else its default on the `.subckt` line
bool param_of(const Reader& reader, const SubcktDef& def, string_view name, Target& found) {
    for (auto param = def.body.params.rbegin(); param != def.body.params.rend(); ++param) {
        if (equals_ignore_case(param->text((*param)->key), name)) {
            found = Target{Target::Kind::Param, reader.file_of(param->file), (*param)->key};
            return true;
        }
    }
    for (const KeyValue& param : def.def->params) {
        if (equals_ignore_case(text_of(def.file->text, param.key), name)) {
            found = Target{Target::Kind::Param, reader.file_of(def.file), param.key};
            return true;
        }
    }
    return false;
}

// The cards that a MOSFET at the end of `path` can use for the model `name`: the bins of the
// name in each level, the nearest one first, up to a card of the name itself
// (Selector::select chooses by the size)
std::vector<const Item<Model>*> mosfet_cards(const InstancePath& path, string_view name) {
    const std::string key = ascii_lower(name);
    std::vector<const Item<Model>*> cards;
    for (auto level = path.rbegin(); level != path.rend(); ++level) {
        if (const Item<Model>* card = level->models->mosfet(key)) {
            cards.push_back(card);
            break;
        }
        const auto bins = level->models->bins.find(key);
        if (bins == level->models->bins.end()) continue;
        for (const Bin& bin : bins->second) cards.push_back(bin.model);
    }
    return cards;
}

// The cards that `line` at the end of `path` can use for the model `name`
void model_targets(const Reader& reader, const InstancePath& path, const ElementLine& line,
                   string_view name, std::vector<Target>& found) {
    switch (line.kind()) {
    case RecordKind::Mosfet:
        for (const Item<Model>* card : mosfet_cards(path, name)) {
            found.push_back(card_target(reader, *card));
        }
        return;
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor:
    case RecordKind::Diode:
    case RecordKind::Bjt:
    case RecordKind::Jfet:
    case RecordKind::Multiport: {
        const LineCard found_card = line_card(path, line, name);
        if (found_card.status == LineCard::Status::Found) {
            found.push_back(card_target(reader, *found_card.card));
        }
        return;
    }
    default: return;
    }
}

// Whether the contexts of a level can change what a word of it names
bool reads_contexts(Asked::Kind kind) {
    switch (kind) {
    case Asked::Kind::Include:
    case Asked::Kind::Argument:
    case Asked::Kind::Definition:
    case Asked::Kind::Element:
    case Asked::Kind::Node: return false;
    default: return true;
    }
}

} // namespace

bool depends_on_instance(const Reader& reader, const Asked& asked) {
    if (!reads_contexts(asked.kind)) return false;
    if (asked.kind != Asked::Kind::Callee && asked.kind != Asked::Kind::Subckt) return true;
    const editor::Document& document = reader.document();
    const string_view name = reader.text(asked.file, asked.word);
    const editor::NameDef* only = nullptr;
    for (const editor::NameDef& def : document.defs) {
        if (def.kind != editor::DefKind::Subckt) continue;
        if (!equals_ignore_case(reader.text(def.file, span_of(def)), name)) continue;
        if (only != nullptr) return true;
        only = &def;
    }
    if (only == nullptr) return false; // (no instance sees one)
    const editor::NameLevel& level = document.levels[only->level];
    return level.subckt != nullptr || level.block != nullptr || level.netlist != 0 ||
           level.alter != 0;
}

Target target_of(const Reader& reader, std::uint32_t def) {
    const editor::NameDef& written = reader.document().defs[def];
    Target found;
    switch (written.kind) {
    case editor::DefKind::Subckt: found.kind = Target::Kind::Subckt; break;
    case editor::DefKind::Model: found.kind = Target::Kind::Model; break;
    case editor::DefKind::Param: found.kind = Target::Kind::Param; break;
    case editor::DefKind::Func: found.kind = Target::Kind::Function; break;
    default: found.kind = Target::Kind::Port; break;
    }
    found.file = written.file;
    found.name = span_of(written);
    return found;
}

bool port_named(Reader& reader, std::uint32_t level, string_view name, Target& port) {
    if (level == editor::kNone) return false;
    const SubcktDef* def = reader.document().levels[reader.cell_of(level)].subckt;
    if (def == nullptr) return false;
    const std::string key = node_key(name);
    for (Span written : def->def->ports) {
        if (node_key(text_of(def->file->text, written)) == key) {
            port = Target{Target::Kind::Port, reader.file_of(def->file), written};
            return true;
        }
    }
    return false;
}

const SubcktDef* callee_in(Context& context, const ElementLine& line) {
    const SubcktDef* def = binding(context.path, line);
    CallError error;
    return can_follow(line, def, context.path, error) ? def : nullptr;
}

std::vector<Target> find_in(Reader& reader, Context& context, const Asked& asked) {
    std::vector<Target> found;
    string_view name = reader.text(asked.file, asked.word);
    Target one;
    switch (asked.kind) {
    case Asked::Kind::Callee:
    case Asked::Kind::Subckt:
        if (const SubcktDef* def = find_subckt(context.path, name)) {
            found.push_back(subckt_target(reader, *def));
        }
        break;
    case Asked::Kind::Pin: {
        const SubcktDef* def = callee_in(context, *asked.line);
        if (def != nullptr && asked.pin < def->def->ports.size()) {
            Span port = def->def->ports[asked.pin];
            found.push_back(Target{Target::Kind::Port, reader.file_of(def->file), port});
        }
        break;
    }
    case Asked::Kind::CalleeParam: {
        const Span callee = asked.line->subckt_call().subckt;
        const SubcktDef* def = find_subckt(context.path, asked.line->text(callee));
        if (def != nullptr && param_of(reader, *def, name, one)) found.push_back(one);
        break;
    }
    case Asked::Kind::Model:
        model_targets(reader, reader.model_path(context), *asked.line, name, found);
        break;
    case Asked::Kind::ModelOrValue: {
        const InstancePath& path = reader.model_path(context);
        // (by its place in the text: `r1 a b rx rx` has one model name)
        if (read_rcl_line(*asked.line, path).model.data() == name.data()) {
            model_targets(reader, path, *asked.line, name, found);
        } else if (value_target(reader, context.scope(), name, one)) {
            found.push_back(one);
        }
        break;
    }
    case Asked::Kind::Value:
        if (value_target(reader, context.scope(), name, one)) found.push_back(one);
        break;
    case Asked::Kind::Any: {
        std::size_t level = 0;
        if (port_named(reader, asked.level, name, one) ||
            value_target(reader, context.scope(), name, one)) {
            found.push_back(one);
        } else if (const SubcktDef* def = find_subckt(context.path, name)) {
            found.push_back(subckt_target(reader, *def));
        } else if (const Item<Model>* card = find_card(reader.model_path(context), name, level)) {
            found.push_back(card_target(reader, *card));
        }
        break;
    }
    case Asked::Kind::Node:
        if (port_named(reader, asked.level, name, one)) found.push_back(one);
        break;
    case Asked::Kind::Include:
        if (asked.target != editor::kNone) {
            found.push_back(Target{Target::Kind::File, asked.target, span_at(0, 0)});
        }
        break;
    case Asked::Kind::Argument:
        found.push_back(Target{Target::Kind::Argument, asked.file, asked.argument});
        break;
    case Asked::Kind::Definition: found.push_back(target_of(reader, asked.target)); break;
    case Asked::Kind::Element: break;
    }
    return found;
}

std::vector<const SubcktDef*> callees(Reader& reader, std::uint32_t level,
                                      const ElementLine& line) {
    std::vector<const SubcktDef*> found;
    auto add = [&](const SubcktDef* def) {
        if (def != nullptr && std::find(found.begin(), found.end(), def) == found.end()) {
            found.push_back(def);
        }
    };
    const HierFacts* facts = reader.facts();
    const HierFacts::XLine* x = facts != nullptr ? facts->x_line(&line) : nullptr;
    if (x != nullptr) {
        for (const HierFacts::Binding& binding : x->bindings) add(binding.def);
        return found;
    }
    string_view name = line.text(line.subckt_call().subckt);
    for (std::unique_ptr<Context>& context : reader.contexts(level).list) {
        add(find_subckt(context->path, name));
    }
    return found;
}

namespace {

// The X lines whose callee sites `keep` keeps
template <class Keep>
std::vector<LineAt> x_lines(Reader& reader, Keep keep) {
    std::vector<LineAt> found;
    const editor::Document& document = reader.document();
    for (std::uint32_t file = 0; file < document.files.size(); ++file) {
        const editor::File& f = document.files[file];
        for (const editor::Site& site : f.sites) {
            if (site.kind() != editor::SiteKind::Callee || !keep(file, site)) continue;
            found.push_back(LineAt{site.level, file, f.elements[site.of]});
        }
    }
    return found;
}

} // namespace

std::vector<LineAt> lines_calling(Reader& reader, const SubcktDef& def) {
    string_view name = def.name();
    std::vector<LineAt> found = x_lines(reader, [&](std::uint32_t file, const editor::Site& site) {
        return equals_ignore_case(reader.text(file, span_at(site.start, site.len)), name);
    });
    auto calls_other = [&](const LineAt& at) {
        std::vector<const SubcktDef*> defs = callees(reader, at.level, *at.line);
        return std::find(defs.begin(), defs.end(), &def) == defs.end();
    };
    found.erase(std::remove_if(found.begin(), found.end(), calls_other), found.end());
    return found;
}

std::vector<LineAt> lines_in(Reader& reader, const std::function<bool(std::uint32_t)>& keep) {
    return x_lines(reader,
                   [&](std::uint32_t, const editor::Site& site) { return keep(site.level); });
}

std::vector<Target> definitions(Reader& reader, const Asked& asked) {
    if (!reads_contexts(asked.kind)) {
        Context none;
        return find_in(reader, none, asked);
    }
    std::vector<Target> found;
    if (asked.level == editor::kNone) return found;
    for (std::unique_ptr<Context>& context : reader.contexts(asked.level).list) {
        for (const Target& target : find_in(reader, *context, asked)) {
            if (std::find(found.begin(), found.end(), target) == found.end()) {
                found.push_back(target);
            }
        }
    }
    return found;
}

} // namespace spice::language
