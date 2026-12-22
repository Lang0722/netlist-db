// The definitions of what a place asks for, in the contexts of its level.
#include "language/lookup.h"

#include <algorithm>
#include <string_view>

#include "elab/rcl_line.h"
#include "hier/instance.h"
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

// The definition that a parameter or function read of `name` finds in `scope`
bool value_target(const Reader& reader, const ParamScope& scope, string_view name,
                  Target& found) {
    Origin origin;
    bool function = false;
    if (!scope.origin_of(name, false, origin)) {
        if (!scope.origin_of(name, true, origin)) return false;
        function = true;
    }
    if (origin.file == nullptr || !origin.key.is_set()) return false;
    switch (origin.kind) {
    case Origin::Kind::Param:
    case Origin::Kind::Default:
    case Origin::Kind::Override:
    case Origin::Kind::Function: break;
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

// The card of the type of `line` named `name` in `context`
bool line_card(Reader& reader, Context& context, const ElementLine& line, string_view name,
               Target& found) {
    LineCard card = reader.line_card(context.path, line.kind(), name);
    if (card.status != LineCard::Status::Found) return false;
    found = card_target(reader, *card.card);
    return true;
}

void model_targets(Reader& reader, Context& context, const Asked& asked, const ElementLine& line,
                   std::vector<Target>& found) {
    string_view name = reader.text(asked.file, asked.word);
    Target card;
    switch (line.kind()) {
    case RecordKind::Mosfet:
        for (const Item<Model>* bin : reader.mos_cards(context, asked.level, name)) {
            found.push_back(card_target(reader, *bin));
        }
        return;
    case RecordKind::Resistor:
    case RecordKind::Capacitor:
    case RecordKind::Inductor:
    case RecordKind::Diode:
    case RecordKind::Bjt:
        if (line_card(reader, context, line, name, card)) found.push_back(card);
        return;
    default: return;
    }
}

} // namespace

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
    found.name = span_at(written.name.start, written.name.len);
    return found;
}

bool port_named(Reader& reader, std::uint32_t level, string_view name, Target& port) {
    if (level == editor::kNone) return false;
    const SubcktDef* def = reader.document().sources[reader.cell_of(level)].subckt;
    if (def == nullptr) return false;
    for (Span written : def->def->ports) {
        if (equals_ignore_case(text_of(def->file->text, written), name)) {
            port = Target{Target::Kind::Port, reader.file_of(def->file), written};
            return true;
        }
    }
    return false;
}

const SubcktDef* callee_in(Context& context, const ElementLine& line) {
    const SubcktCall& call = line.subckt_call();
    const SubcktDef* def = find_subckt(context.path, line.text(call.subckt));
    SelectError error;
    return def != nullptr && can_follow(call, def, context.defs(), error) ? def : nullptr;
}

std::vector<Target> find_in(Reader& reader, Context& context, const Asked& asked) {
    std::vector<Target> found;
    string_view name = reader.text(asked.file, asked.word);
    Target one;
    auto element = [&] { return reader.element_at(asked.level, asked.file, asked.word.start); };
    switch (asked.kind) {
    case Asked::Kind::Callee:
    case Asked::Kind::Subckt:
        if (const SubcktDef* def = find_subckt(context.path, name)) {
            found.push_back(subckt_target(reader, *def));
        }
        break;
    case Asked::Kind::Pin: {
        const ElementLine* line = element();
        const SubcktDef* def = line != nullptr ? callee_in(context, *line) : nullptr;
        if (def != nullptr && asked.pin < def->def->ports.size()) {
            Span port = def->def->ports[asked.pin];
            found.push_back(Target{Target::Kind::Port, reader.file_of(def->file), port});
        }
        break;
    }
    case Asked::Kind::CalleeParam: {
        const SubcktDef* def = find_subckt(context.path, reader.text(asked.file, asked.callee));
        if (def != nullptr && param_of(reader, *def, name, one)) found.push_back(one);
        break;
    }
    case Asked::Kind::Model:
        if (const ElementLine* line = element()) {
            model_targets(reader, context, asked, *line, found);
        }
        break;
    case Asked::Kind::ModelOrValue: {
        const ElementLine* line = element();
        if (line == nullptr) break;
        auto is_card = [&](string_view card) {
            return reader.line_card(context.path, line->kind(), card).status ==
                   LineCard::Status::Found;
        };
        RclReading reading = read_rcl_line(*line, is_card);
        if (!reading.model.empty() && equals_ignore_case(reading.model, name)) {
            if (line_card(reader, context, *line, name, one)) found.push_back(one);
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
        } else if (const Item<Model>* card = reader.find_card(context.path, name, level)) {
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

const ElementLine* x_line_at(Reader& reader, std::uint32_t file, const editor::Site& site) {
    const editor::SiteLine& statement = reader.document().files[file].statements[site.of];
    const ElementLine* line = reader.element_at(site.level, file, statement.element_start);
    return line != nullptr && line->kind() == RecordKind::SubcktCall ? line : nullptr;
}

namespace {

// The X lines whose callee sites `keep` keeps
template <class Keep>
std::vector<LineAt> x_lines(Reader& reader, Keep keep) {
    std::vector<LineAt> found;
    const editor::Document& document = reader.document();
    for (std::uint32_t file = 0; file < document.files.size(); ++file) {
        for (const editor::Site& site : document.files[file].sites) {
            if (site.kind() != editor::SiteKind::Callee || !keep(file, site)) continue;
            const ElementLine* line = x_line_at(reader, file, site);
            if (line != nullptr) found.push_back(LineAt{site.level, file, line});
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
    switch (asked.kind) {
    case Asked::Kind::Include:
    case Asked::Kind::Argument:
    case Asked::Kind::Definition:
    case Asked::Kind::Element:
    case Asked::Kind::Node: {
        // (no context changes them)
        Context none;
        return find_in(reader, none, asked);
    }
    default: break;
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
