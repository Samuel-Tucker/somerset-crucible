#pragma once
namespace s5 {
using U = unsigned;
static_assert(sizeof(U)==4,"32-bit ABI");
// Each bank has sixteen packed 16-bit inherited instructions. Slot 16..23 is the reusable macro table.
enum Field { Tx=0, Rx=8, Macro=16, Ring=24, Tick=56, Age, Energy, Reserve, Deaths,
    Rule, Random, Reg, Progress, Hits, Lures, Shock, Surprises, Adopted, Cand, Parent,
    PendingBase, Trials, ChallEpoch, Incumbent, Receiver, Vaults, Births, Live, Paired, Partner, Comparator=Partner+16, CandidateHits, ControlHits, Comparable, Promotions, Shadow, OldLo, OldHi, OldHits, OldLive, Reverts, Upkeep, Words };
constexpr U Tiles=2432, Half=1216, Workers=6, M=16, K=8;
}

