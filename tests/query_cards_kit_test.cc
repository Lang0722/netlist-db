// The HSPICE kit of the card values (`scripts/hspice_kit/cards/kit`) holds
// netlist-db's answers to its probes, which an HSPICE run is compared with.
// This test checks that they are still `resolve_model`'s answers: after a
// change of the query, make the kit again (see
// `scripts/hspice_kit/cards/README.md`).
#include <gtest/gtest.h>

#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "query_kit.h"

using namespace query_kit;
using std::string;

namespace {

const char* const kStale =
    "the answers of the card kit are not resolve_model's: run `cargo build --release -p "
    "netlist-query --example resolve_model && python3 scripts/hspice_kit/cards/make_cards_kit.py "
    "scripts/hspice_kit/cards/kit`";

string shown(const std::vector<std::optional<double>>& values) {
    std::ostringstream out;
    for (const auto& v : values) {
        if (v) {
            out << *v << " ";
        } else {
            out << "none ";
        }
    }
    return out.str();
}

} // namespace

TEST(CardsKit, KitAnswersAreCurrent) {
    const string kit = repo("scripts/hspice_kit/cards/kit");
    const Json expected = json_file(kit + "/expected.json");
    const std::vector<const Json*> decks = expected["decks"].array();
    EXPECT_GE(decks.size(), 20u);
    std::size_t probes = 0;
    std::vector<string> failures;
    for (const Json* deck : decks) {
        const string name = (*deck)["deck"].string().value_or("");
        Net net = load(kit + "/decks/" + name + ".sp");
        for (const Json* p : (*deck)["probes"].array()) {
            ++probes;
            const string path = (*p)["path"].string().value_or("");
            const string param = (*p)["param"].string().value_or("");
            const Json& want = (*p)["netlist_db"];
            const Reply<ModelParams> got = net.resolve_model(path, {param}, all_page());
            if (!got.ok) {
                if (want["error"].string() != got.error.message) {
                    failures.push_back(name + " " + path + ": error " + got.error.message);
                }
                continue;
            }
            const ModelParams& m = got.answer;
            const std::optional<string> card = opt(m.has_card, m.card.name);
            const std::optional<string> scope = opt(m.has_card, m.card.scope);
            std::vector<std::optional<double>> values;
            for (const Resolved& item : m.params.items) {
                if (same_letters(item.name, param)) values.push_back(value_of(item));
            }
            std::vector<std::optional<double>> kit_values;
            for (const Json* v : want["values"].array())
                kit_values.push_back(v->number());
            bool same_values = values.size() == kit_values.size();
            for (std::size_t k = 0; same_values && k < values.size(); ++k) {
                const auto& a = values[k];
                const auto& b = kit_values[k];
                same_values = (a && b) ? close(*a, *b) : (!a && !b);
            }
            if (card != want["card"].string() || scope != want["scope"].string() || !same_values) {
                failures.push_back(name + " " + path + ": card " + card.value_or("none") +
                                   " scope " + scope.value_or("none") + " values " + shown(values) +
                                   ", kit values " + shown(kit_values));
            }
        }
    }
    EXPECT_GE(probes, 35u);
    EXPECT_TRUE(failures.empty()) << kStale << "\n" << joined(failures, "\n");
}
