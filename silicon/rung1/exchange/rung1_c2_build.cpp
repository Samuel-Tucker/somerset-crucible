// Thronglet Crucible — Rung 1 Offline Poplar 2-IPU (d2) Graph Compiler
// Compiles cleanly on CPU with ZERO IPU hardware lock! Emits rung1_d2.popexe (+ optional PVA profile).
// Programs inside rung1_d2.popexe:
//   0: prog_init        (stream cfg -> initialize all 2,432 tiles x 6 workers = 14,592 Thronglets)
//   1: prog_evolve_100  (run 100 generations of 32 trials + static Exchange + evolution, stamped with scount_l)
//   2: prog_evolve_2    (run 2 generations — used for 2-gen Mute + 2-gen Unmute recovery test!)
//   3: prog_snapshot    (snapshot live energy/mem/chemostat on every tile)
//   4: prog_restore     (restore live energy/mem/chemostat before next causal probe)
//   5: prog_eval        (stream cfg -> run 64 eval trials in cfg[2] mode -> stream out stats + 4x16 joint)
//   6: prog_dump_state  (stream out final genomes, energy, chemostat for exact 64-bit CPU<->C2 digest check!)

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <poplar/Engine.hpp>
#include <poplar/Graph.hpp>
#include <poplar/Program.hpp>
#include <poplar/Target.hpp>
#include "rung1_spec.h"

using namespace poplar;
using namespace poplar::program;
using namespace thronglet;

int main(int argc, char **argv) {
    const char *gp_path  = (argc > 1) ? argv[1] : "rung1_c2_codelets.gp";
    const char *out_path = (argc > 2) ? argv[2] : "rung1_d2.popexe";

    Target target = Target::createIPUTarget(N_IPUS, "ipu1");
    Graph g(target);
    g.addCodelets(gp_path);

    auto cfg        = g.addVariable(UNSIGNED_INT, {4u}, "cfg");
    g.setTileMapping(cfg, 0u);
    auto cfg_tile   = g.addVariable(UNSIGNED_INT, {N_TILES, 4u}, "cfg_tile");

    auto genomes    = g.addVariable(UNSIGNED_INT, {N_TILES, W_PER_TILE * GENOME_U32}, "genomes");
    auto swap_gen   = g.addVariable(UNSIGNED_INT, {N_TILES, W_PER_TILE * GENOME_U32}, "swap_gen");
    auto energy     = g.addVariable(UNSIGNED_INT, {N_TILES, W_PER_TILE}, "energy");
    auto mem        = g.addVariable(UNSIGNED_INT, {N_TILES, W_PER_TILE}, "mem");
    auto gscore     = g.addVariable(UNSIGNED_INT, {N_TILES, W_PER_TILE}, "gscore");
    auto chemostat  = g.addVariable(UNSIGNED_INT, {N_TILES}, "chemostat");
    auto snap_e     = g.addVariable(UNSIGNED_INT, {N_TILES, W_PER_TILE}, "snap_e");
    auto snap_m     = g.addVariable(UNSIGNED_INT, {N_TILES, W_PER_TILE}, "snap_m");
    auto snap_c     = g.addVariable(UNSIGNED_INT, {N_TILES}, "snap_c");

    auto gen_idx    = g.addVariable(UNSIGNED_INT, {N_TILES}, "gen_idx");
    auto tr_idx     = g.addVariable(UNSIGNED_INT, {N_TILES}, "tr_idx");
    auto tr_next    = g.addVariable(UNSIGNED_INT, {N_TILES}, "tr_next");

    auto tx_chirp   = g.addVariable(UNSIGNED_INT, {N_TILES, W_PER_TILE}, "tx_chirp");
    auto rx_chirp   = g.addVariable(UNSIGNED_INT, {N_TILES, W_PER_TILE}, "rx_chirp");
    auto rx_perm    = g.addVariable(UNSIGNED_INT, {N_TILES, W_PER_TILE}, "rx_perm");
    auto obs_buf    = g.addVariable(UNSIGNED_INT, {N_TILES, W_PER_TILE}, "obs_buf");
    auto tx_solved  = g.addVariable(UNSIGNED_INT, {N_TILES, W_PER_TILE}, "tx_solved");
    auto rx_solved  = g.addVariable(UNSIGNED_INT, {N_TILES, W_PER_TILE}, "rx_solved");

    auto best_g     = g.addVariable(UNSIGNED_INT, {N_TILES, GENOME_U32}, "best_g");
    auto best_sc    = g.addVariable(UNSIGNED_INT, {N_TILES}, "best_sc");
    auto part_g     = g.addVariable(UNSIGNED_INT, {N_TILES, GENOME_U32}, "part_g");
    auto part_sc    = g.addVariable(UNSIGNED_INT, {N_TILES}, "part_sc");
    auto ring_g     = g.addVariable(UNSIGNED_INT, {N_TILES, GENOME_U32}, "ring_g");
    auto ring_sc    = g.addVariable(UNSIGNED_INT, {N_TILES}, "ring_sc");
    auto xipu_g     = g.addVariable(UNSIGNED_INT, {N_TILES, GENOME_U32}, "xipu_g");
    auto xipu_sc    = g.addVariable(UNSIGNED_INT, {N_TILES}, "xipu_sc");

    auto joint      = g.addVariable(UNSIGNED_INT, {N_TILES, 64u}, "joint");
    auto stats      = g.addVariable(UNSIGNED_INT, {N_TILES, 8u}, "stats");

    auto t0_cyc     = g.addVariable(UNSIGNED_INT, {}, "t0_cyc");
    auto dt_cyc     = g.addVariable(UNSIGNED_INT, {}, "dt_cyc");
    g.setTileMapping(t0_cyc, 0u);
    g.setTileMapping(dt_cyc, 0u);

    for (unsigned t = 0u; t < N_TILES; ++t) {
        g.setTileMapping(cfg_tile[t], t);
        g.setTileMapping(genomes[t], t);
        g.setTileMapping(swap_gen[t], t);
        g.setTileMapping(energy[t], t);
        g.setTileMapping(mem[t], t);
        g.setTileMapping(gscore[t], t);
        g.setTileMapping(chemostat[t], t);
        g.setTileMapping(snap_e[t], t);
        g.setTileMapping(snap_m[t], t);
        g.setTileMapping(snap_c[t], t);
        g.setTileMapping(gen_idx[t], t);
        g.setTileMapping(tr_idx[t], t);
        g.setTileMapping(tr_next[t], t);
        g.setTileMapping(tx_chirp[t], t);
        g.setTileMapping(rx_chirp[t], t);
        g.setTileMapping(rx_perm[t], t);
        g.setTileMapping(obs_buf[t], t);
        g.setTileMapping(tx_solved[t], t);
        g.setTileMapping(rx_solved[t], t);
        g.setTileMapping(best_g[t], t);
        g.setTileMapping(best_sc[t], t);
        g.setTileMapping(part_g[t], t);
        g.setTileMapping(part_sc[t], t);
        g.setTileMapping(ring_g[t], t);
        g.setTileMapping(ring_sc[t], t);
        g.setTileMapping(xipu_g[t], t);
        g.setTileMapping(xipu_sc[t], t);
        g.setTileMapping(joint[t], t);
        g.setTileMapping(stats[t], t);
    }

    auto cross_due = g.addVariable(BOOL, {}, "cross_due");
    g.setTileMapping(cross_due, 0u);
    auto cs_due = g.addComputeSet("cs_cross_due");
    auto due_v = g.addVertex(cs_due, "CrossDueVertex");
    g.connect(due_v["gen_idx"],gen_idx[0]);
    g.connect(due_v["due"],cross_due);
    g.setTileMapping(due_v,0u);
    auto cs_init    = g.addComputeSet("cs_init");
    auto cs_rgen    = g.addComputeSet("cs_rgen");
    auto cs_reval   = g.addComputeSet("cs_reval");
    auto cs_sensor  = g.addComputeSet("cs_sensor");
    auto cs_actor   = g.addComputeSet("cs_actor");
    auto cs_settle  = g.addComputeSet("cs_settle");
    auto cs_pick    = g.addComputeSet("cs_pick");
    auto cs_evolve  = g.addComputeSet("cs_evolve");
    auto cs_snap    = g.addComputeSet("cs_snap");
    auto cs_rest    = g.addComputeSet("cs_rest");
    auto cs_tstart  = g.addComputeSet("cs_tstart");
    auto cs_tend    = g.addComputeSet("cs_tend");

    {
        auto v0 = g.addVertex(cs_tstart, "StampStartVertex");
        g.connect(v0["t0_cyc"], t0_cyc);
        g.setTileMapping(v0, 0u);
        auto v1 = g.addVertex(cs_tend, "StampEndVertex");
        g.connect(v1["t0_cyc"], t0_cyc);
        g.connect(v1["dt_cyc"], dt_cyc);
        g.setTileMapping(v1, 0u);
    }

    for (unsigned t = 0u; t < N_TILES; ++t) {
        auto vi = g.addVertex(cs_init, "InitTileVertex");
        g.connect(vi["cfg"], cfg_tile[t]);
        g.setInitialValue(vi["tile_id"], t);
        g.connect(vi["genomes"], genomes[t]);
        g.connect(vi["energy"], energy[t]);
        g.connect(vi["mem"], mem[t]);
        g.connect(vi["gscore"], gscore[t]);
        g.connect(vi["chemostat"], chemostat[t]);
        g.connect(vi["gen_idx"], gen_idx[t]);
        g.connect(vi["init_xipu_g"],xipu_g[t]);
        g.connect(vi["init_xipu_sc"],xipu_sc[t]);
        g.connect(vi["tr_idx"], tr_idx[t]);
        g.connect(vi["joint"], joint[t]);
        g.connect(vi["stats"], stats[t]);
        g.setTileMapping(vi, t);

        auto vr = g.addVertex(cs_rgen, "ResetGenVertex");
        g.connect(vr["gscore"], gscore[t]);
        g.connect(vr["tr_idx"], tr_idx[t]);
        g.setTileMapping(vr, t);

        auto vre = g.addVertex(cs_reval, "ResetEvalVertex");
        g.connect(vre["cfg"], cfg_tile[t]);
        g.connect(vre["gen_idx"], gen_idx[t]);
        g.connect(vre["tr_idx"], tr_idx[t]);
        g.connect(vre["joint"], joint[t]);
        g.connect(vre["stats"], stats[t]);
        g.setTileMapping(vre, t);

        auto vs = g.addVertex(cs_sensor, "SensorWorkerVertex");
        g.connect(vs["cfg"], cfg_tile[t]);
        g.connect(vs["gen_idx"], gen_idx[t]);
        g.connect(vs["tr_idx"], tr_idx[t]);
        g.setInitialValue(vs["tile_id"], t);
        g.connect(vs["genomes"], genomes[t]);
        g.connect(vs["mem"], mem[t]);
        g.connect(vs["tx_chirp"], tx_chirp[t]);
        g.connect(vs["obs_buf"], obs_buf[t]);
        g.setTileMapping(vs, t);

        auto va = g.addVertex(cs_actor, "ActorWorkerVertex");
        g.connect(va["cfg"], cfg_tile[t]);
        g.connect(va["gen_idx"], gen_idx[t]);
        g.connect(va["tr_idx"], tr_idx[t]);
        g.setInitialValue(va["tile_id"], t);
        g.connect(va["genomes"], genomes[t]);
        g.connect(va["swap_gen"], swap_gen[t]);
        g.connect(va["rx_chirp"], rx_chirp[t]);
        g.connect(va["rx_perm"], rx_perm[t]);
        g.connect(va["mem"], mem[t]);
        g.connect(va["tx_solved"], tx_solved[t]);
        g.setTileMapping(va, t);

        auto vt = g.addVertex(cs_settle, "TileSettleVertex");
        g.connect(vt["cfg"], cfg_tile[t]);
        g.connect(vt["tr_idx_in"], tr_idx[t]);
        g.connect(vt["tr_idx_out"], tr_next[t]);
        g.setInitialValue(vt["tile_id"], t);
        g.connect(vt["tx_chirp"], tx_chirp[t]);
        g.connect(vt["obs_buf"], obs_buf[t]);
        g.connect(vt["tx_solved"], tx_solved[t]);
        g.connect(vt["rx_solved"], rx_solved[t]);
        g.connect(vt["energy"], energy[t]);
        g.connect(vt["gscore"], gscore[t]);
        g.connect(vt["chemostat"], chemostat[t]);
        g.connect(vt["joint"], joint[t]);
        g.connect(vt["stats"], stats[t]);
        g.setTileMapping(vt, t);

        auto vp = g.addVertex(cs_pick, "PickBestVertex");
        g.connect(vp["genomes"], genomes[t]);
        g.connect(vp["energy"], energy[t]);
        g.connect(vp["gscore"], gscore[t]);
        g.connect(vp["best_g"], best_g[t]);
        g.connect(vp["best_sc"], best_sc[t]);
        g.setTileMapping(vp, t);

        auto ve = g.addVertex(cs_evolve, "EvolveTileVertex");
        g.connect(ve["cfg"], cfg_tile[t]);
        g.connect(ve["gen_idx"], gen_idx[t]);
        g.setInitialValue(ve["tile_id"], t);
        g.connect(ve["genomes"], genomes[t]);
        g.connect(ve["energy"], energy[t]);
        g.connect(ve["mem"], mem[t]);
        g.connect(ve["gscore"], gscore[t]);
        g.connect(ve["chemostat"], chemostat[t]);
        g.connect(ve["my_best_sc"], best_sc[t]);
        g.connect(ve["part_g"], part_g[t]);
        g.connect(ve["part_sc"], part_sc[t]);
        g.connect(ve["ring_g"], ring_g[t]);
        g.connect(ve["ring_sc"], ring_sc[t]);
        g.connect(ve["xipu_g"], xipu_g[t]);
        g.connect(ve["xipu_sc"], xipu_sc[t]);
        g.setTileMapping(ve, t);

        auto vsn = g.addVertex(cs_snap, "SnapshotStateVertex");
        g.connect(vsn["energy"], energy[t]);
        g.connect(vsn["mem"], mem[t]);
        g.connect(vsn["chemostat"], chemostat[t]);
        g.connect(vsn["snap_energy"], snap_e[t]);
        g.connect(vsn["snap_mem"], snap_m[t]);
        g.connect(vsn["snap_chemo"], snap_c[t]);
        g.setTileMapping(vsn, t);

        auto vrs = g.addVertex(cs_rest, "RestoreStateVertex");
        g.connect(vrs["snap_energy"], snap_e[t]);
        g.connect(vrs["snap_mem"], snap_m[t]);
        g.connect(vrs["snap_chemo"], snap_c[t]);
        g.connect(vrs["energy"], energy[t]);
        g.connect(vrs["mem"], mem[t]);
        g.connect(vrs["chemostat"], chemostat[t]);
        g.setTileMapping(vrs, t);
    }

    // Build statically-compiled Exchange Copy permutations (100% static DMA!)
    auto make_perm_tensor = [&](const Tensor &src, auto map_fn) -> Tensor {
        std::vector<Tensor> slices;
        slices.reserve(N_TILES);
        for (unsigned t = 0u; t < N_TILES; ++t) {
            slices.push_back(src[map_fn(t)].expand({0}));
        }
        return concat(slices, 0);
    };

    Tensor chirp_from_part = make_perm_tensor(tx_chirp, partner_tile);
    Tensor chirp_from_perm = make_perm_tensor(tx_chirp, [](unsigned t){ return perm_source_tile(partner_tile(t)); });
    Tensor solv_from_part  = make_perm_tensor(tx_solved, partner_tile);
    Tensor gen_from_swap   = make_perm_tensor(genomes, swap_source_tile);
    Tensor bg_from_part    = make_perm_tensor(best_g, partner_tile);
    Tensor bsc_from_part   = make_perm_tensor(best_sc, partner_tile);
    Tensor bg_from_ring    = make_perm_tensor(best_g, ring_next_tile);
    Tensor bsc_from_ring   = make_perm_tensor(best_sc, ring_next_tile);
    Tensor bg_from_xipu    = make_perm_tensor(best_g, cross_ipu_tile);
    Tensor bsc_from_xipu   = make_perm_tensor(best_sc, cross_ipu_tile);

    // Broadcast cfg (4 u32) from tile 0 -> all 2,432 tiles
    Tensor cfg_bcast = cfg.expand({0}).broadcast(N_TILES, 0);

    // Host streams
    auto st_cfg_in   = g.addHostToDeviceFIFO("cfg_in", UNSIGNED_INT, 4u);
    auto st_dt_out   = g.addDeviceToHostFIFO("dt_out", UNSIGNED_INT, 1u);
    auto st_stat_out = g.addDeviceToHostFIFO("stats_out", UNSIGNED_INT, N_TILES * 8u);
    auto st_jnt_out  = g.addDeviceToHostFIFO("joint_out", UNSIGNED_INT, N_TILES * 64u);
    auto st_gen_out  = g.addDeviceToHostFIFO("genomes_out", UNSIGNED_INT, N_TILES * W_PER_TILE * GENOME_U32);
    auto st_eng_out  = g.addDeviceToHostFIFO("energy_out", UNSIGNED_INT, N_TILES * W_PER_TILE);
    auto st_chm_out  = g.addDeviceToHostFIFO("chemo_out", UNSIGNED_INT, N_TILES);

    auto st_mem_out = g.addDeviceToHostFIFO("mem_out", UNSIGNED_INT, N_ORG);
    auto st_score_out = g.addDeviceToHostFIFO("gscore_out", UNSIGNED_INT, N_ORG);
    auto st_gidx_out = g.addDeviceToHostFIFO("gen_idx_out", UNSIGNED_INT, N_TILES);
    auto st_tidx_out = g.addDeviceToHostFIFO("tr_idx_out", UNSIGNED_INT, N_TILES);
    // Reusable 1-trial sequence
    auto make_trial_seq = [&](bool include_perm) -> Sequence {
        Sequence seq;
        seq.add(Execute(cs_sensor));
        seq.add(Copy(chirp_from_part, rx_chirp));
        if (include_perm) {
            seq.add(Copy(chirp_from_perm, rx_perm));
        }
        seq.add(Execute(cs_actor));
        seq.add(Copy(solv_from_part, rx_solved));
        seq.add(Execute(cs_settle));
        seq.add(Copy(tr_next, tr_idx));
        return seq;
    };

    // 1-generation sequence (32 trials + static partner/ring/cross-IPU Exchange + selection)
    Sequence one_gen;
    one_gen.add(Execute(cs_rgen));
    one_gen.add(Repeat(TRIALS_PER_GEN, make_trial_seq(false)));
    one_gen.add(Execute(cs_pick));
    one_gen.add(Copy(bg_from_part, part_g));
    one_gen.add(Copy(bsc_from_part, part_sc));
    one_gen.add(Copy(bg_from_ring, ring_g));
    one_gen.add(Copy(bsc_from_ring, ring_sc));
    Sequence cross_exchange;
    cross_exchange.add(Copy(bg_from_xipu,xipu_g));
    cross_exchange.add(Copy(bsc_from_xipu,xipu_sc));
    one_gen.add(Execute(cs_due));
    one_gen.add(If(cross_due,cross_exchange,Sequence{}));
    one_gen.add(Execute(cs_evolve));

    // Program 0: init
    Sequence prog_init;
    prog_init.add(Copy(st_cfg_in, cfg));
    prog_init.add(Copy(cfg_bcast, cfg_tile));
    prog_init.add(Execute(cs_init));

    // Program 1: evolve 100 gens (stamped with scount_l on tile 0)
    Sequence prog_evolve_100;
    prog_evolve_100.add(Copy(st_cfg_in, cfg));
    prog_evolve_100.add(Copy(cfg_bcast, cfg_tile));
    prog_evolve_100.add(Execute(cs_tstart));
    prog_evolve_100.add(Repeat(10u, one_gen));
    prog_evolve_100.add(Execute(cs_tend));
    prog_evolve_100.add(Copy(dt_cyc, st_dt_out));

    // Program 2: evolve 2 gens (for 2-gen Mute + 2-gen Unmute recovery test)
    Sequence prog_evolve_2;
    prog_evolve_2.add(Copy(st_cfg_in, cfg));
    prog_evolve_2.add(Copy(cfg_bcast, cfg_tile));
    prog_evolve_2.add(Repeat(2u, one_gen));

    // Program 3: snapshot live state
    Sequence prog_snapshot;
    prog_snapshot.add(Execute(cs_snap));

    // Program 4: restore live state
    Sequence prog_restore;
    prog_restore.add(Execute(cs_rest));

    // Program 5: causal evaluation (64 trials in cfg[2] mode, including perm & partner-swap)
    Sequence prog_eval;
    prog_eval.add(Copy(st_cfg_in, cfg));
    prog_eval.add(Copy(cfg_bcast, cfg_tile));
    prog_eval.add(Copy(gen_from_swap, swap_gen));
    prog_eval.add(Execute(cs_reval));
    prog_eval.add(Execute(cs_tstart));
    prog_eval.add(Repeat(EVAL_TRIALS, make_trial_seq(true)));
    prog_eval.add(Execute(cs_tend));
    prog_eval.add(Copy(dt_cyc, st_dt_out));
    prog_eval.add(Copy(stats, st_stat_out));
    prog_eval.add(Copy(joint, st_jnt_out));

    // Program 6: dump full chip state for bit-exact CPU <-> C2 digest check
    Sequence prog_dump_state;
    prog_dump_state.add(Copy(genomes, st_gen_out));
    prog_dump_state.add(Copy(energy, st_eng_out));
    prog_dump_state.add(Copy(chemostat, st_chm_out));
    prog_dump_state.add(Copy(mem, st_mem_out));
    prog_dump_state.add(Copy(gscore, st_score_out));
    prog_dump_state.add(Copy(gen_idx, st_gidx_out));
    prog_dump_state.add(Copy(tr_idx, st_tidx_out));

    std::cout << "[rung1_c2_build] Compiling 2-IPU (2,432 tiles x 6 workers = 14,592 Thronglets) offline..." << std::endl;
    auto exe = compileGraph(g, {
        prog_init,
        prog_evolve_100,
        prog_evolve_2,
        prog_snapshot,
        prog_restore,
        prog_eval,
        prog_dump_state
    });

    std::ofstream ofs(out_path, std::ios::binary);
    exe.serialize(ofs);
    ofs.close();
    std::cout << "[rung1_c2_build] Wrote " << out_path << " cleanly." << std::endl;
    return 0;
}
