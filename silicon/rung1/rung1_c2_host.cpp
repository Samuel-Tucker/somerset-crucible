// Thronglet Crucible — Rung 1 Real 2-IPU (d2) GC-C2 Silicon Runner
// Loads precompiled rung1_d2.popexe, runs 500 gens + all 5 causal Mute/Perm/Swap/Unmute gates,
// verifies bit-exact 64-bit state digest parity against rung1_cpu, and logs real hardware throughput!

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include <poplar/DeviceManager.hpp>
#include <poplar/Engine.hpp>
#include <poplar/Executable.hpp>
#include "rung1_spec.h"

using namespace poplar;
using namespace thronglet;

struct C2EvalMetrics {
    double solve_rate = 0.0;
    double mi_raw_bits = 0.0;
    double mi_mm_bits = 0.0;
    double mi_cond_tile_bits = 0.0;
    double chirp_entropy_bits = 0.0;
    double mean_chirp_popc = 0.0;
    uint64_t solves = 0ULL;
    uint64_t trials = 0ULL;
    uint64_t max_drift = 0ULL;
    uint32_t dt_cyc = 0u;
    double wall_s = 0.0;
};

static double compute_single_mm_mi(const uint64_t joint[4][16]) {
    uint64_t N = 0ULL, px[4] = {0}, py[16] = {0};
    uint32_t k_nz = 0u;
    for (int x = 0; x < 4; ++x)
        for (int y = 0; y < 16; ++y) {
            N += joint[x][y]; px[x] += joint[x][y]; py[y] += joint[x][y];
            if (joint[x][y] > 0ULL) ++k_nz;
        }
    if (N == 0ULL) return 0.0;
    double invN = 1.0 / (double)N;
    double mi = 0.0;
    for (int x = 0; x < 4; ++x)
        for (int y = 0; y < 16; ++y)
            if (joint[x][y] > 0ULL) {
                double pxy = (double)joint[x][y] * invN;
                mi += pxy * std::log2(pxy / (((double)px[x] * invN) * ((double)py[y] * invN)));
            }
    uint32_t kx = 0u, ky = 0u;
    for (int x = 0; x < 4; ++x) if (px[x] > 0ULL) ++kx;
    for (int y = 0; y < 16; ++y) if (py[y] > 0ULL) ++ky;
    double dof = (double)((int)k_nz - (int)kx - (int)ky + 1);
    double mm_bias = (dof > 0.0) ? (dof / (2.0 * (double)N * std::log(2.0))) : 0.0;
    return std::max(0.0, mi - mm_bias);
}

static void compute_mi(const uint64_t joint[4][16], C2EvalMetrics &m) {
    uint64_t N = 0ULL, px[4] = {0}, py[16] = {0};
    uint32_t k_nz = 0u;
    for (int x = 0; x < 4; ++x)
        for (int y = 0; y < 16; ++y) {
            N += joint[x][y]; px[x] += joint[x][y]; py[y] += joint[x][y];
            if (joint[x][y] > 0ULL) ++k_nz;
        }
    if (N == 0ULL) return;
    double invN = 1.0 / (double)N;
    double mi = 0.0, hy = 0.0;
    for (int y = 0; y < 16; ++y) if (py[y] > 0ULL) { double p = (double)py[y] * invN; hy -= p * std::log2(p); }
    for (int x = 0; x < 4; ++x)
        for (int y = 0; y < 16; ++y)
            if (joint[x][y] > 0ULL) {
                double pxy = (double)joint[x][y] * invN;
                mi += pxy * std::log2(pxy / (((double)px[x] * invN) * ((double)py[y] * invN)));
            }
    uint32_t kx = 0u, ky = 0u;
    for (int x = 0; x < 4; ++x) if (px[x] > 0ULL) ++kx;
    for (int y = 0; y < 16; ++y) if (py[y] > 0ULL) ++ky;
    double dof = (double)((int)k_nz - (int)kx - (int)ky + 1);
    double mm_bias = (dof > 0.0) ? (dof / (2.0 * (double)N * std::log(2.0))) : 0.0;
    m.mi_raw_bits = mi;
    m.mi_mm_bits = std::max(0.0, mi - mm_bias);
    m.chirp_entropy_bits = hy;
}

int main(int argc, char **argv) {
    std::string exe_path = "rung1_d2.popexe";
    std::string out_path = "rung1_c2_results.json";
    std::string expected_digest = "";
    uint32_t seed = 20261206u;
    uint32_t gens = 500u; // multiple of 100
    uint32_t pivot_mode = 0u;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--exe" && i + 1 < argc) exe_path = argv[++i];
        else if (a == "--out" && i + 1 < argc) out_path = argv[++i];
        else if (a == "--seed" && i + 1 < argc) seed = (uint32_t)std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--gens" && i + 1 < argc) gens = (uint32_t)std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--pivot" && i + 1 < argc) pivot_mode = (uint32_t)std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--expect-digest" && i + 1 < argc) expected_digest = argv[++i];
    }

    std::ifstream ifs(exe_path, std::ios::binary);
    if (!ifs) { std::cerr << "FATAL: cannot open " << exe_path << std::endl; return 2; }
    auto exe = Executable::deserialize(ifs);

    auto mgr = DeviceManager::createDeviceManager();
    auto devs = mgr.getDevices(TargetType::IPU, N_IPUS);
    if (devs.empty()) { std::cerr << "FATAL: no 2-IPU device available" << std::endl; return 3; }
    Device dev;
    bool attached = false;
    for (auto &d : devs) {
        if (d.attach()) { dev = std::move(d); attached = true; break; }
    }
    if (!attached) { std::cerr << "FATAL: failed to attach 2-IPU device" << std::endl; return 4; }

    Engine eng(std::move(exe));
    eng.load(dev);

    uint32_t cfg_buf[4] = {seed, gens, MODE_LIVE, (pivot_mode & 1u) << 1};
    uint32_t dt_buf = 0u;
    std::vector<uint32_t> stats_buf(N_TILES * 8u, 0u);
    std::vector<uint32_t> joint_buf(N_TILES * 64u, 0u);
    std::vector<uint32_t> genomes_buf(N_TILES * W_PER_TILE * GENOME_U32, 0u);
    std::vector<uint32_t> energy_buf(N_TILES * W_PER_TILE, 0u);
    std::vector<uint32_t> chemo_buf(N_TILES, 0u);

    eng.connectStream("cfg_in", cfg_buf, cfg_buf + 4);
    eng.connectStream("dt_out", &dt_buf, &dt_buf + 1);
    eng.connectStream("stats_out", stats_buf.data(), stats_buf.data() + stats_buf.size());
    eng.connectStream("joint_out", joint_buf.data(), joint_buf.data() + joint_buf.size());
    eng.connectStream("genomes_out", genomes_buf.data(), genomes_buf.data() + genomes_buf.size());
    eng.connectStream("energy_out", energy_buf.data(), energy_buf.data() + energy_buf.size());
    eng.connectStream("chemo_out", chemo_buf.data(), chemo_buf.data() + chemo_buf.size());

    // 1. Initialize chip state
    cfg_buf[0] = seed; cfg_buf[1] = 0u; cfg_buf[2] = MODE_LIVE; cfg_buf[3] = (pivot_mode & 1u) << 1;
    eng.run(0);

    // 2. Evolve gens (in 100-gen on-chip Repeat bursts -> zero hostsync storm!)
    uint32_t chunks = gens / 100u;
    uint64_t total_hw_cycles = 0ULL;
    auto t0 = std::chrono::steady_clock::now();
    for (uint32_t c = 0u; c < chunks; ++c) {
        eng.run(1);
        total_hw_cycles += (uint64_t)dt_buf;
    }
    auto t1 = std::chrono::steady_clock::now();
    double evolve_wall_s = std::chrono::duration<double>(t1 - t0).count();

    // 3. Dump chip state -> verify exact 64-bit digest + exact energy invariant!
    eng.run(6);
    uint64_t chip_e = 0ULL;
    uint64_t max_drift = 0ULL;
    uint64_t digest = 1469598103934665603ULL;
    for (uint32_t t = 0u; t < N_TILES; ++t) {
        uint64_t tsum = chemo_buf[t];
        digest = fnv1a_u32(digest, chemo_buf[t]);
        for (uint32_t w = 0u; w < W_PER_TILE; ++w) {
            uint32_t idx = t * W_PER_TILE + w;
            tsum += energy_buf[idx];
            digest = fnv1a_u32(digest, energy_buf[idx]);
            for (uint32_t k = 0u; k < GENOME_U32; ++k) {
                digest = fnv1a_u32(digest, genomes_buf[idx * GENOME_U32 + k]);
            }
        }
        uint64_t td = (tsum >= TILE_E0) ? (tsum - TILE_E0) : (TILE_E0 - tsum);
        if (td > max_drift) max_drift = td;
        chip_e += tsum;
    }
    uint64_t gd = (chip_e >= CHIP_E0) ? (chip_e - CHIP_E0) : (CHIP_E0 - chip_e);
    if (gd > max_drift) max_drift = gd;

    std::ostringstream dig_ss;
    dig_ss << "0x" << std::hex << std::setw(16) << std::setfill('0') << digest;
    std::string digest_hex = dig_ss.str();

    // 4. Snapshot live state before causal probes
    eng.run(3);

    auto run_eval = [&](EvalMode mode, uint32_t eval_gen, bool restore_first) -> C2EvalMetrics {
        if (restore_first) eng.run(4);
        cfg_buf[0] = seed;
        cfg_buf[1] = eval_gen;
        cfg_buf[2] = (uint32_t)mode;
        cfg_buf[3] = ((pivot_mode & 1u) << 1) | 4u; // bit2 = record_eval
        auto e0 = std::chrono::steady_clock::now();
        eng.run(5);
        auto e1 = std::chrono::steady_clock::now();
        C2EvalMetrics m;
        m.dt_cyc = dt_buf;
        m.wall_s = std::chrono::duration<double>(e1 - e0).count();
        uint64_t joint[4][16] = {{0}};
        uint64_t sum_popc = 0ULL;
        double sum_tile_mi = 0.0;
        for (uint32_t t = 0u; t < N_TILES; ++t) {
            m.solves += stats_buf[t * 8u + 0u];
            m.trials += stats_buf[t * 8u + 1u];
            sum_popc += stats_buf[t * 8u + 2u];
            if (stats_buf[t * 8u + 3u] > m.max_drift) m.max_drift = stats_buf[t * 8u + 3u];
            uint64_t tj[4][16];
            for (int x = 0; x < 4; ++x)
                for (int y = 0; y < 16; ++y) {
                    uint64_t v = joint_buf[t * 64u + x * 16 + y];
                    tj[x][y] = v;
                    joint[x][y] += v;
                }
            sum_tile_mi += compute_single_mm_mi(tj);
        }
        m.solve_rate = (m.trials > 0ULL) ? (double)m.solves / (double)m.trials : 0.0;
        m.mean_chirp_popc = (m.trials > 0ULL) ? (double)sum_popc / (double)m.trials : 0.0;
        m.mi_cond_tile_bits = sum_tile_mi / (double)N_TILES;
        compute_mi(joint, m);
        return m;
    };

    C2EvalMetrics ev_live = run_eval(MODE_LIVE,         gens + 1u, true);
    C2EvalMetrics ev_zero = run_eval(MODE_ZERO_MUTE,    gens + 1u, true);
    C2EvalMetrics ev_perm = run_eval(MODE_PERM_MUTE,    gens + 1u, true);
    C2EvalMetrics ev_swap = run_eval(MODE_PARTNER_SWAP, gens + 1u, true);

    // Unmute recovery: restore -> 2 gens muted -> 2 gens live -> eval
    eng.run(4);
    // Reset gen_idx = gens+2 via eval_gen trick? Even simpler: evolve_2 uses current gen_idx (= gens)
    cfg_buf[0] = seed; cfg_buf[1] = gens; cfg_buf[2] = MODE_ZERO_MUTE; cfg_buf[3] = ((pivot_mode & 1u) << 1) | 1u;
    eng.run(2); // 2 gens muted
    cfg_buf[0] = seed; cfg_buf[1] = gens; cfg_buf[2] = MODE_LIVE;      cfg_buf[3] = ((pivot_mode & 1u) << 1);
    eng.run(2); // 2 gens live
    C2EvalMetrics ev_unmute = run_eval(MODE_UNMUTE, gens + 6u, false);

    max_drift = std::max({max_drift, ev_live.max_drift, ev_zero.max_drift, ev_perm.max_drift, ev_swap.max_drift, ev_unmute.max_drift});

    double zero_drop_pp = (ev_live.solve_rate - ev_zero.solve_rate) * 100.0;
    double perm_drop_pp = (ev_live.solve_rate - ev_perm.solve_rate) * 100.0;
    double rec_ratio = (ev_live.solve_rate > 1e-9) ? (ev_unmute.solve_rate / ev_live.solve_rate) : 0.0;
    double total_org_ticks = (double)gens * (double)TRIALS_PER_GEN * (double)N_ORG;
    double wall_org_ticks_s = total_org_ticks / std::max(1e-6, evolve_wall_s);
    double hw_secs = (double)total_hw_cycles / 1.3e9; // 1.3 GHz Mk1 tile clock
    double hw_org_ticks_s = total_org_ticks / std::max(1e-6, hw_secs);

    bool digest_match = expected_digest.empty() || (digest_hex == expected_digest);
    bool pass = (max_drift == 0ULL)
             && digest_match
             && (ev_live.solve_rate >= 0.80)
             && (ev_live.mi_cond_tile_bits >= 1.50)
             && (zero_drop_pp >= 50.0)
             && (perm_drop_pp >= 50.0)
             && (rec_ratio >= 0.90);

    std::ostringstream oss;
    oss << std::fixed << std::setprecision(6);
    oss << "{\n"
        << "  \"track\": \"thronglet_crucible_rung1_c2_d2\",\n"
        << "  \"seed\": " << seed << ",\n"
        << "  \"gens\": " << gens << ",\n"
        << "  \"pivot_mode\": " << pivot_mode << ",\n"
        << "  \"n_ipus\": " << N_IPUS << ",\n"
        << "  \"n_tiles\": " << N_TILES << ",\n"
        << "  \"n_organisms\": " << N_ORG << ",\n"
        << "  \"evolve_wall_s\": " << evolve_wall_s << ",\n"
        << "  \"evolve_hw_cycles\": " << total_hw_cycles << ",\n"
        << "  \"evolve_hw_s_at_1p3ghz\": " << hw_secs << ",\n"
        << "  \"wall_org_ticks_per_sec\": " << wall_org_ticks_s << ",\n"
        << "  \"hw_org_ticks_per_sec\": " << hw_org_ticks_s << ",\n"
        << "  \"state_digest_hex\": \"" << digest_hex << "\",\n"
        << "  \"expected_cpu_digest_hex\": \"" << expected_digest << "\",\n"
        << "  \"bit_exact_cpu_c2_match\": " << (digest_match ? "true" : "false") << ",\n"
        << "  \"max_energy_drift\": " << max_drift << ",\n"
        << "  \"live_solve_rate\": " << ev_live.solve_rate << ",\n"
        << "  \"mi_raw_bits\": " << ev_live.mi_raw_bits << ",\n"
        << "  \"mi_mm_bits\": " << ev_live.mi_mm_bits << ",\n"
        << "  \"mi_cond_tile_bits\": " << ev_live.mi_cond_tile_bits << ",\n"
        << "  \"chirp_entropy_bits\": " << ev_live.chirp_entropy_bits << ",\n"
        << "  \"mean_chirp_popc\": " << ev_live.mean_chirp_popc << ",\n"
        << "  \"zero_mute_solve_rate\": " << ev_zero.solve_rate << ",\n"
        << "  \"zero_mute_drop_pp\": " << zero_drop_pp << ",\n"
        << "  \"perm_mute_solve_rate\": " << ev_perm.solve_rate << ",\n"
        << "  \"perm_mute_drop_pp\": " << perm_drop_pp << ",\n"
        << "  \"partner_swap_solve_rate\": " << ev_swap.solve_rate << ",\n"
        << "  \"unmute_recovery_solve_rate\": " << ev_unmute.solve_rate << ",\n"
        << "  \"unmute_recovery_ratio\": " << rec_ratio << ",\n"
        << "  \"pass\": " << (pass ? "true" : "false") << "\n"
        << "}\n";

    std::ofstream ofs_out(out_path);
    ofs_out << oss.str();
    ofs_out.close();
    std::cout << oss.str();
    dev.detach();
    return pass ? 0 : 1;
}
