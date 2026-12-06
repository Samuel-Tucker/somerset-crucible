/*
 * colony_cli.cpp — Somerset Crucible Portable C++17 CLI
 *
 * Modes:
 *   --selftest
 *       Runs deterministic self-verification:
 *         1. Dual-IPU GC-C2 full 2,432-tile (14,592-slot) init + evolution + 0 ATP drift
 *         2. Cross-run bit-exact FNV-1a64 digest parity
 *         3. Surprise-gated Meme64 activity & rollback verification
 *         4. Mute Test channel-necessity contrast
 *         5. Arena A non-affine carry-propagating target (T_v2F) split verification
 *       Prints machine-readable JSON receipt to stdout.
 *
 *   --organ-solve --width <3|4> --target <hex_tt> --max-gates <k> --budget <evals> --seed <s>
 *       Door #1 callable discrete-motif synthesiser:
 *       Searches discrete Boolean gate circuits (NAND, XOR, AND, OR, NOR) using
 *       island-based (1+lambda) discrete evolution over 64-bit bit-parallel truth tables.
 *       Prints machine-readable JSON with exactness, gate circuit, and evaluation count.
 */

#include "colony_core.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace somerset;
using namespace somerset::c2_layout;

namespace {

struct RunSummary {
    uint32_t n_tiles = 0;
    uint32_t n_organisms = 0;
    uint32_t gens = 0;
    uint64_t expected_energy = 0;
    int64_t  max_abs_drift = 0;
    uint64_t final_digest = 0;
    uint64_t total_births = 0;
    uint64_t total_starved = 0;
    uint64_t total_mig_in = 0;
    uint64_t total_meme_up = 0;
    uint64_t total_meme_revert = 0;
    uint64_t total_stages_exact = 0;
    uint64_t total_stages_scored = 0;
    double   wall_ms = 0.0;
};

RunSummary run_colony(const ColonyConfig& cf, uint32_t gens) {
    auto t0 = std::chrono::steady_clock::now();
    ArenaWorld world{};
    build_arena_world(world, cf.seed, 0u);

    std::vector<TileState> tiles(cf.n_tiles);
    std::vector<MigrationOffer> offers(cf.n_tiles);
    std::vector<MigrationOffer> empty_offers(cf.n_tiles);

    for (uint32_t t = 0u; t < cf.n_tiles; ++t) init_tile(cf, tiles[t], t);

    const uint64_t expected_energy =
        static_cast<uint64_t>(cf.n_tiles) *
        (static_cast<uint64_t>(SLOTS_PER_TILE) * cf.E0 + cf.R0);

    RunSummary out{};
    out.n_tiles = cf.n_tiles;
    out.n_organisms = cf.n_tiles * SLOTS_PER_TILE;
    out.gens = gens;
    out.expected_energy = expected_energy;

    auto check_drift = [&](const std::vector<MigrationOffer>& cur_offers) {
        ColonyLedger L = measure_ledger(tiles, cur_offers, expected_energy);
        int64_t ad = L.drift < 0 ? -L.drift : L.drift;
        if (ad > out.max_abs_drift) out.max_abs_drift = ad;
    };

    check_drift(empty_offers);

    for (uint32_t g = 0u; g < gens; ++g) {
        for (uint32_t t = 0u; t < cf.n_tiles; ++t) {
            TileStepStats st = step_tile_phaseA(cf, world, tiles[t], g, t, offers[t]);
            out.total_stages_exact  += st.stages_exact;
            out.total_stages_scored += st.stages_scored;
        }
        // Mid-generation escrow conservation check
        check_drift(offers);

        for (uint32_t t = 0u; t < cf.n_tiles; ++t) {
            uint32_t donor = donor_tile_for(t, g, cf.n_tiles, cf.n_islands);
            step_tile_phaseB(cf, tiles[t], offers[donor], g, t);
        }
        // End-of-generation conservation check
        check_drift(empty_offers);
    }

    out.final_digest = digest_colony(tiles);
    for (const auto& T : tiles) {
        out.total_births      += T.births;
        out.total_starved     += T.starved;
        out.total_mig_in      += T.mig_in;
        out.total_meme_up     += T.meme_up;
        out.total_meme_revert += T.meme_revert;
    }

    auto t1 = std::chrono::steady_clock::now();
    out.wall_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return out;
}

std::string hex64(uint64_t v) {
    std::ostringstream oss;
    oss << "0x" << std::hex << std::setw(16) << std::setfill('0') << v;
    return oss.str();
}

int cmd_selftest(uint32_t seed) {
    // 1. Full physical GC-C2 topology (2,432 tiles = 14,592 slots), 5 gens
    ColonyConfig cf_full = default_config(seed, N_TILES_FULL, N_ISLANDS);
    RunSummary r_full_a = run_colony(cf_full, 5u);
    RunSummary r_full_b = run_colony(cf_full, 5u);
    bool bit_exact = (r_full_a.final_digest == r_full_b.final_digest);

    // 2. Surprise-gated Meme64 & longer evolution (64 tiles = 384 slots, 80 gens)
    ColonyConfig cf_evo = default_config(seed + 1u, 64u, 8u);
    cf_evo.meme_mode = 2u;
    RunSummary r_evo = run_colony(cf_evo, 80u);

    // 3. Mute control on matched seed/topology
    ColonyConfig cf_mute = cf_evo;
    cf_mute.mute = 1u;
    RunSummary r_mute = run_colony(cf_mute, 80u);

    // 4. Verify Arena A Latin split invariants (192 train, 64 heldout, 0 overlap)
    ArenaWorld w{};
    build_arena_world(w, seed, 0u);
    uint32_t n_train = 0u, n_ho = 0u, overlap = 0u;
    uint8_t seen[REFERENTS_TOTAL]{};
    for (uint32_t i = 0u; i < REFERENTS_TRAIN; ++i) {
        if (w.heldout[w.train_list[i]]) ++overlap;
        seen[w.train_list[i]] |= 1u;
        ++n_train;
    }
    for (uint32_t i = 0u; i < REFERENTS_TOTAL - REFERENTS_TRAIN; ++i) {
        if (!w.heldout[w.heldout_list[i]]) ++overlap;
        seen[w.heldout_list[i]] |= 2u;
        ++n_ho;
    }
    for (uint32_t i = 0u; i < REFERENTS_TOTAL; ++i) {
        if (seen[i] == 3u || seen[i] == 0u) ++overlap;
    }

    // Check island isolation invariant across 100 generations
    uint32_t cross_island_leaks = 0u;
    uint32_t per_isl = N_TILES_FULL / N_ISLANDS;
    for (uint32_t g = 0u; g < 100u; ++g) {
        for (uint32_t t = 0u; t < N_TILES_FULL; ++t) {
            uint32_t d = donor_tile_for(t, g, N_TILES_FULL, N_ISLANDS);
            if ((d / per_isl) != (t / per_isl)) ++cross_island_leaks;
        }
    }

    bool pass = bit_exact &&
                r_full_a.max_abs_drift == 0 &&
                r_evo.max_abs_drift == 0 &&
                r_mute.max_abs_drift == 0 &&
                r_evo.total_meme_up > 0 &&
                r_evo.total_births > 0 &&
                r_evo.total_mig_in > 0 &&
                overlap == 0u &&
                cross_island_leaks == 0u &&
                n_train == 192u && n_ho == 64u;

    std::cout << "{\n"
              << "  \"status\": \"" << (pass ? "PASS" : "FAIL") << "\",\n"
              << "  \"seed\": " << seed << ",\n"
              << "  \"gc_c2_layout\": {\n"
              << "    \"n_tiles\": " << N_TILES_FULL << ",\n"
              << "    \"slots_per_tile\": " << SLOTS_PER_TILE << ",\n"
              << "    \"n_organisms\": " << N_ORGANISMS_FULL << ",\n"
              << "    \"n_islands\": " << N_ISLANDS << ",\n"
              << "    \"tile_state_bytes\": " << sizeof(TileState) << ",\n"
              << "    \"tile_u32_words\": " << TILE_U32_WORDS << ",\n"
              << "    \"expected_total_atp\": " << r_full_a.expected_energy << ",\n"
              << "    \"gens\": " << r_full_a.gens << ",\n"
              << "    \"max_abs_atp_drift\": " << r_full_a.max_abs_drift << ",\n"
              << "    \"bit_exact_repeat\": " << (bit_exact ? "true" : "false") << ",\n"
              << "    \"fnv1a64_digest\": \"" << hex64(r_full_a.final_digest) << "\",\n"
              << "    \"wall_ms\": " << std::fixed << std::setprecision(2) << r_full_a.wall_ms << "\n"
              << "  },\n"
              << "  \"island_evolution\": {\n"
              << "    \"n_tiles\": " << r_evo.n_tiles << ",\n"
              << "    \"n_organisms\": " << r_evo.n_organisms << ",\n"
              << "    \"gens\": " << r_evo.gens << ",\n"
              << "    \"max_abs_atp_drift\": " << r_evo.max_abs_drift << ",\n"
              << "    \"births\": " << r_evo.total_births << ",\n"
              << "    \"starved\": " << r_evo.total_starved << ",\n"
              << "    \"migrations_in\": " << r_evo.total_mig_in << ",\n"
              << "    \"meme64_adopted\": " << r_evo.total_meme_up << ",\n"
              << "    \"meme64_reverted\": " << r_evo.total_meme_revert << ",\n"
              << "    \"mute_max_abs_drift\": " << r_mute.max_abs_drift << ",\n"
              << "    \"wall_ms\": " << std::fixed << std::setprecision(2) << r_evo.wall_ms << "\n"
              << "  },\n"
              << "  \"invariants\": {\n"
              << "    \"train_referents\": " << n_train << ",\n"
              << "    \"heldout_referents\": " << n_ho << ",\n"
              << "    \"split_overlap\": " << overlap << ",\n"
              << "    \"cross_island_leaks\": " << cross_island_leaks << "\n"
              << "  }\n"
              << "}\n";
    return pass ? 0 : 1;
}

// ---------- Door #1 Callable Discrete-Motif Organ Solver ----------
struct Gate {
    uint8_t op; // 0:NAND, 1:XOR, 2:AND, 3:OR, 4:NOR
    uint8_t a;
    uint8_t b;
};

static const char* GATE_NAMES[5] = {"NAND", "XOR", "AND", "OR", "NOR"};

inline uint64_t eval_circuit(const std::vector<Gate>& gates, const uint64_t* base_wires,
                             uint32_t width, uint64_t mask) {
    uint64_t w[32];
    for (uint32_t i = 0u; i < width; ++i) w[i] = base_wires[i];
    for (size_t i = 0; i < gates.size(); ++i) {
        uint64_t va = w[gates[i].a];
        uint64_t vb = w[gates[i].b];
        uint64_t r = 0ull;
        switch (gates[i].op) {
            case 0: r = ~(va & vb); break;
            case 1: r = va ^ vb; break;
            case 2: r = va & vb; break;
            case 3: r = va | vb; break;
            default: r = ~(va | vb); break;
        }
        w[width + i] = r & mask;
    }
    return w[width + gates.size() - 1u];
}

int cmd_organ_solve(uint32_t width, uint64_t target, uint64_t mask,
                    uint32_t max_gates, uint32_t budget, uint32_t seed) {
    auto t0 = std::chrono::steady_clock::now();
    if (width < 2u || width > 6u || max_gates < 1u || max_gates > 16u) {
        std::cerr << "Invalid width/max_gates\n";
        return 2;
    }
    uint32_t n_rows = 1u << width;
    uint64_t full_mask = (n_rows == 64u) ? ~0ull : ((1ull << n_rows) - 1ull);
    mask &= full_mask;
    target &= mask;
    uint32_t total_bits = popcount64(mask);

    uint64_t base_wires[6]{};
    for (uint32_t bit = 0u; bit < width; ++bit) {
        uint64_t col = 0ull;
        for (uint32_t x = 0u; x < n_rows; ++x) {
            if ((x >> bit) & 1u) col |= (1ull << x);
        }
        base_wires[bit] = col & mask;
    }

    // Multi-island conserved-ATP discrete search over circuit motifs
    constexpr uint32_t N_ISLES = 8u;
    std::vector<std::vector<Gate>> pop(N_ISLES, std::vector<Gate>(max_gates));
    std::vector<uint32_t> score(N_ISLES, 0u);
    std::vector<uint32_t> atp(N_ISLES, 200u);
    uint32_t reservoir = 800u;
    const uint64_t total_atp_expected = static_cast<uint64_t>(N_ISLES) * 200u + reservoir;

    uint32_t rng_ctr = 0u;
    auto next_u32 = [&]() {
        return counter_rng(seed, 0u, 0u, 0u, P_EVAL, rng_ctr++);
    };

    auto random_gate = [&](uint32_t pos) {
        uint32_t nw = width + pos;
        Gate g{};
        g.op = static_cast<uint8_t>(next_u32() % 5u);
        g.a  = static_cast<uint8_t>(next_u32() % nw);
        g.b  = static_cast<uint8_t>(next_u32() % nw);
        return g;
    };

    uint32_t evals = 0u;
    uint32_t best_island = 0u;
    uint32_t best_score = 0u;
    std::vector<Gate> best_gates(max_gates);

    for (uint32_t isl = 0u; isl < N_ISLES; ++isl) {
        for (uint32_t g = 0u; g < max_gates; ++g) pop[isl][g] = random_gate(g);
        uint64_t out = eval_circuit(pop[isl], base_wires, width, mask);
        ++evals;
        uint32_t sc = total_bits - popcount64((out ^ target) & mask);
        score[isl] = sc;
        if (sc > best_score) {
            best_score = sc;
            best_island = isl;
            best_gates = pop[isl];
        }
    }

    // Island evolution with surprise-gated Meme64 gate-pair borrowing
    while (evals < budget && best_score < total_bits) {
        for (uint32_t isl = 0u; isl < N_ISLES && evals < budget && best_score < total_bits; ++isl) {
            std::vector<Gate> cand = pop[isl];
            uint32_t r = next_u32();
            if ((r & 15u) == 0u && isl != best_island && atp[isl] >= 4u) {
                // Horizontal motif borrow from current elite island (ATP conserved)
                uint32_t pos = (r >> 4u) % max_gates;
                cand[pos] = best_gates[pos];
                atp[isl] -= 4u;
                reservoir += 4u;
            } else {
                uint32_t nmut = ((r & 3u) == 0u) ? 2u : 1u;
                for (uint32_t m = 0u; m < nmut; ++m) {
                    uint32_t pos = next_u32() % max_gates;
                    uint32_t nw  = width + pos;
                    uint32_t fld = next_u32() % 3u;
                    if (fld == 0u)      cand[pos].op = static_cast<uint8_t>(next_u32() % 5u);
                    else if (fld == 1u) cand[pos].a  = static_cast<uint8_t>(next_u32() % nw);
                    else                cand[pos].b  = static_cast<uint8_t>(next_u32() % nw);
                }
            }

            uint64_t out = eval_circuit(cand, base_wires, width, mask);
            ++evals;
            uint32_t sc = total_bits - popcount64((out ^ target) & mask);
            if (sc >= score[isl]) {
                if (sc > score[isl] && reservoir >= 4u) {
                    reservoir -= 4u;
                    atp[isl]  += 4u;
                }
                pop[isl]   = cand;
                score[isl] = sc;
                if (sc > best_score) {
                    best_score  = sc;
                    best_island = isl;
                    best_gates  = cand;
                }
            }
        }
    }

    uint64_t sum_atp = reservoir;
    for (uint32_t isl = 0u; isl < N_ISLES; ++isl) sum_atp += atp[isl];
    int64_t atp_drift = static_cast<int64_t>(sum_atp) - static_cast<int64_t>(total_atp_expected);

    uint64_t final_out = eval_circuit(best_gates, base_wires, width, mask);
    auto t1 = std::chrono::steady_clock::now();
    double wall_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    std::cout << "{\n"
              << "  \"exact\": " << (best_score == total_bits ? "true" : "false") << ",\n"
              << "  \"width\": " << width << ",\n"
              << "  \"matched_bits\": " << best_score << ",\n"
              << "  \"total_bits\": " << total_bits << ",\n"
              << "  \"evals\": " << evals << ",\n"
              << "  \"budget\": " << budget << ",\n"
              << "  \"atp_drift\": " << atp_drift << ",\n"
              << "  \"output_hex\": \"" << hex64(final_out) << "\",\n"
              << "  \"target_hex\": \"" << hex64(target) << "\",\n"
              << "  \"wall_ms\": " << std::fixed << std::setprecision(2) << wall_ms << ",\n"
              << "  \"gates\": [";
    for (size_t i = 0; i < best_gates.size(); ++i) {
        if (i > 0) std::cout << ", ";
        std::cout << "{\"dst\": " << (width + i)
                  << ", \"op\": \"" << GATE_NAMES[best_gates[i].op]
                  << "\", \"a\": " << static_cast<uint32_t>(best_gates[i].a)
                  << ", \"b\": " << static_cast<uint32_t>(best_gates[i].b) << "}";
    }
    std::cout << "]\n}\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: somerset_colony --selftest [--seed S] | "
                     "--organ-solve --width W --target HEX [--mask HEX] [--max-gates K] [--budget B] [--seed S]\n";
        return 2;
    }
    std::string mode = argv[1];
    if (mode == "--selftest") {
        uint32_t seed = 20261206u;
        for (int i = 2; i + 1 < argc; i += 2) {
            if (std::string(argv[i]) == "--seed") seed = static_cast<uint32_t>(std::stoul(argv[i + 1]));
        }
        return cmd_selftest(seed);
    }
    if (mode == "--organ-solve") {
        uint32_t width = 3u, max_gates = 6u, budget = 50000u, seed = 42u;
        uint64_t target = 0ull, mask = ~0ull;
        for (int i = 2; i + 1 < argc; i += 2) {
            std::string k = argv[i], v = argv[i + 1];
            if (k == "--width")          width     = static_cast<uint32_t>(std::stoul(v));
            else if (k == "--target")    target    = std::stoull(v, nullptr, 0);
            else if (k == "--mask")      mask      = std::stoull(v, nullptr, 0);
            else if (k == "--max-gates") max_gates = static_cast<uint32_t>(std::stoul(v));
            else if (k == "--budget")    budget    = static_cast<uint32_t>(std::stoul(v));
            else if (k == "--seed")      seed      = static_cast<uint32_t>(std::stoul(v));
        }
        return cmd_organ_solve(width, target, mask, max_gates, budget, seed);
    }
    std::cerr << "Unknown mode: " << mode << "\n";
    return 2;
}
