// Include this graph fragment in an offline Mk1 builder. A row is one tile's payload.
#pragma once
#include <poplar/Graph.hpp>
#include <poplar/Program.hpp>
#include <stdexcept>
#include <vector>
namespace redqueen {
constexpr unsigned island = 1216, tiles = 2 * island, workers = 6;
constexpr unsigned next(unsigned t) {
    return t == island-1 || t == tiles-1 ? t+1-island : t+1;
}
constexpr unsigned opposite(unsigned t) {
    return t < island ? t+island : t-island;
}
inline poplar::Tensor ringSources(const poplar::Tensor &rows) {
    if (rows.dim(0) != tiles) throw std::invalid_argument("two complete islands required");
    std::vector<poplar::Tensor> ordered;
    ordered.reserve(tiles);
    for (unsigned t=0; t<tiles; ++t) ordered.push_back(rows[next(t)].expand({0}));
    return poplar::concat(ordered,0);
}
// Sparse link between island gateways. All reads occur before either destination is consumed.
// The caller includes this sequence solely at a migration epoch or in a separate swap assay.
inline poplar::program::Sequence gatewayPair(const poplar::Tensor &outbox,
                                            const poplar::Tensor &inbox) {
    poplar::program::Sequence seq;
    for (unsigned t : {0u, island}) {
        seq.add(poplar::program::Copy(outbox[opposite(t)],inbox[t]));
    }
    return seq;
}
static_assert(next(1215)==0 && next(2431)==1216, "ring seam");
static_assert(opposite(0)==1216 && opposite(1216)==0, "gateway pair");
} // namespace redqueen
