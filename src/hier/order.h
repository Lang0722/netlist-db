// The order in which HSPICE creates the instances of a netlist, for the
// creation-order rule of `.param` functions (spice/eval.h): breadth-first,
// level by level, in a level by the order of the parents, and in a parent by
// X-line order (golden `hier_dotted_collision_order`,
// `hier_dotted_collision_xline_order`, `func_sticky_more_local`).
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "hier/count/memo.h"
#include "spice/eval.h"
#include "spice/levels.h"
#include "spice/netlist.h"

namespace spice {

// The most X lines that one search of the instances reads. Past it, the
// search gives EarlierCalls::Unknown and a call takes the nearest definition,
// as the old query engine did (golden/NOTES.md, "`.param` functions").
constexpr std::size_t kMaxOrderLines = 4000000;

class InstanceOrder final : public CreationOrder {
  public:
    // `netlist` must outlive the order.
    InstanceOrder(const Netlist& netlist, ParHier parhier);
    ~InstanceOrder() override;

    // Whether the rule can concern a call in this netlist: else a walk does
    // not give the order to its levels.
    bool any() const { return !concerned_.empty(); }
    bool concerns(std::string_view name) const override;
    EarlierCalls earlier(const std::vector<InstanceStep>& path, const TextUnit& unit,
                         std::string_view name) override;
    // How many times `earlier` was asked: a value computed with it depends on
    // where its instance is created.
    std::uint64_t asked() const { return asked_; }

  private:
    static constexpr std::uint32_t kNone = UINT32_MAX;

    struct Instance {
        std::uint32_t parent = kNone; // in the same Search; kNone below the top level
        const ElementLine* line = nullptr;
        const SubcktDef* def = nullptr;
    };
    // The instances in creation order, without those of the definitions in
    // `hidden` and below them. The instances of a definition below the first
    // one with its list of visible definitions are created after those below
    // the first one, so each is entered once.
    struct Search {
        std::unordered_set<const SubcktDef*> hidden;
        std::vector<Instance> instances;
        std::unordered_map<const SubcktDef*, std::vector<std::uint32_t>> of_def;
        std::unordered_map<const ElementLine*, std::uint32_t> of_line; // the first one
        // The first instance of a Named unit, by definition and name
        std::unordered_map<const SubcktDef*, std::unordered_map<std::string, std::uint32_t>> named;
        bool over = false; // past kMaxOrderLines
    };

    Search& search(std::string_view name);
    void run(Search& search);
    std::uint32_t first(Search& search, const std::vector<InstanceStep>& path,
                        const TextUnit& unit);
    std::vector<const ElementLine*> lines_of(const Search& search, std::uint32_t instance) const;
    bool created_before(const std::vector<const ElementLine*>& a,
                        const std::vector<InstanceStep>& b);
    std::uint32_t rank(const Level& level, const ElementLine* line);

    const Netlist& netlist_;
    // Defined below the top level, and a built-in or (under LOCAL) defined at
    // the top level too, in lower case
    std::unordered_set<std::string> concerned_;
    // The definitions of each of these that define it
    std::unordered_map<std::string, std::unordered_set<const SubcktDef*>> definers_;
    // By function name; "" for no hidden definition
    std::unordered_map<std::string, std::unique_ptr<Search>> searches_;
    // The parameters of the instances that the searches enter: the walk's
    // own, without the rule
    std::unique_ptr<TopLevel> top_;
    Lists lists_;
    // The place of each element line in its level, all `.if` branches included
    std::unordered_map<const Level*, std::unordered_map<const ElementLine*, std::uint32_t>> ranks_;
    std::uint64_t asked_ = 0;
};

} // namespace spice
