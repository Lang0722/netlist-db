// The names that an extraction gives the nets of a cell. It cuts a net into pieces, and each piece
// is a node with a name of its own:
//   - a DSPF file that the deck includes lists the nodes of each net in a `*|NET` block;
//   - Calibre puts the net and a pin into the name of a piece. `N_out_M1_d` is the one of `out` at
//     the drain of `M1`, and no node needs to have the name `out`.
// A net that has a piece with a name of another kind, or a port, has that name.
#pragma once

#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "dspf/files.h"
#include "elab/circuit_names.h"
#include "query/session.h"
#include "signal/cell_tables.h"
#include "spice/circuit.h"
#include "text/name_table.h"

namespace spice::query {

class NetNames {
  public:
    explicit NetNames(const Session& session);

    // By CellId and node: the one that stands for its net in the DSPF of the cell. What the
    // CellTables are made of
    std::vector<std::vector<NodeId>> joined_nodes() const;
    // Reads the names of the pieces. `tables` must outlive this.
    void read_pieces(const signal::CellTables& tables, CircuitNames& names);

    // That of the net of a node; empty: the net has the name of the node that stands for it
    std::string_view of(CellId id, NodeId node) const;
    // The node that stands for the net which has its name from a piece; kNoId for none
    NodeId find(CellId id, std::string_view name) const;

    // A net with a name from a piece, and the piece, for the answers to tell of it
    struct Piece {
        std::string_view net, node;
    };
    const Piece& first_piece() const { return first_piece_; }

  private:
    struct Named {
        NodeId node = kNoId; // that stands for the net
        std::string_view name;
        std::string_view piece;
    };
    // Of one cell, in the order of the nodes
    struct FromPieces {
        std::vector<Named> nets;
        NameTable names;
    };

    static std::vector<Named> named_in(const signal::CellTables& tables, CellId id);
    static NameTable table_of(const std::vector<Named>& nets);

    const Circuit& circuit_;
    std::vector<const dspf::IncludedDspf*> files_; // by CellId; null, or no list: none
    const signal::CellTables* tables_ = nullptr;
    std::unordered_map<CellId, FromPieces> pieces_;
    Piece first_piece_;
};

} // namespace spice::query
