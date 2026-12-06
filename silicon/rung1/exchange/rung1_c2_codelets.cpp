// Thronglet Crucible — Rung 1 Colossus Mk1 Poplar Codelets (2x IPU = 2,432 tiles x 6 barrel workers)
// Bit-exact match to rung1_cpu.cpp! ZERO integer division/modulo (DIV_SYMS == 0 verified via pop-objdump).

#include <poplar/Vertex.hpp>
#include "rung1_spec.h"

using namespace poplar;
using namespace thronglet;

class InitTileVertex : public Vertex {
public:
    Input<Vector<unsigned>> cfg;      // [0]=seed, [1]=gens, [2]=eval_mode, [3]=flags(bit0=zero_chirp, bit1=pivot1)
    unsigned tile_id;
    Output<Vector<unsigned>> genomes; // 6 * 16 = 96 u32
    Output<Vector<unsigned>> energy;  // 6 u32
    Output<Vector<unsigned>> mem;     // 6 u32
    Output<Vector<unsigned>> gscore;  // 6 u32
    Output<unsigned> chemostat;
    Output<Vector<unsigned>> init_xipu_g;
    Output<unsigned> init_xipu_sc;
    Output<unsigned> gen_idx;
    Output<unsigned> tr_idx;
    Output<Vector<unsigned>> joint;   // 64 u32 (4 x 16)
    Output<Vector<unsigned>> stats;   // 8 u32: [0]=solves, [1]=trials, [2]=sum_popc, [3]=max_drift, [4]=dig_lo, [5]=dig_hi, [6]=e_lo, [7]=e_hi

    bool compute() {
        unsigned seed = cfg[0];
        *chemostat = INIT_CHEMO_E;
        for(unsigned k=0;k<GENOME_U32;k++) init_xipu_g[k]=0u;
        *init_xipu_sc=0u;
        *gen_idx = 0u;
        *tr_idx = 0u;
        for (unsigned w = 0u; w < W_PER_TILE; ++w) {
            energy[w] = INIT_ORG_E;
            mem[w] = 0u;
            gscore[w] = 0u;
            unsigned gtmp[GENOME_U32];
            init_genome(gtmp, seed, tile_id, w);
            for (unsigned k = 0u; k < GENOME_U32; ++k) {
                genomes[w * GENOME_U32 + k] = gtmp[k];
            }
        }
        for (unsigned i = 0u; i < 64u; ++i) joint[i] = 0u;
        for (unsigned i = 0u; i < 8u; ++i) stats[i] = 0u;
        return true;
    }
};

class ResetGenVertex : public Vertex {
public:
    Output<Vector<unsigned>> gscore;
    Output<unsigned> tr_idx;
    bool compute() {
        for (unsigned w = 0u; w < W_PER_TILE; ++w) gscore[w] = 0u;
        *tr_idx = 0u;
        return true;
    }
};

class ResetEvalVertex : public Vertex {
public:
    Input<Vector<unsigned>> cfg; // [1]=eval_gen
    Output<unsigned> gen_idx;
    Output<unsigned> tr_idx;
    Output<Vector<unsigned>> joint;
    Output<Vector<unsigned>> stats;
    bool compute() {
        *gen_idx = cfg[1];
        *tr_idx = 0u;
        for (unsigned i = 0u; i < 64u; ++i) joint[i] = 0u;
        for (unsigned i = 0u; i < 4u; ++i) stats[i] = 0u;
        return true;
    }
};

// Wave 1 (6x Mk1 Barrel MultiVertex): All 6 workers on Sensor tiles execute eval_sensor concurrently!
class SensorWorkerVertex : public MultiVertex {
public:
    Input<Vector<unsigned>> cfg;     // [0]=seed, [2]=eval_mode, [3]=flags
    Input<unsigned> gen_idx;
    Input<unsigned> tr_idx;
    unsigned tile_id;
    Input<Vector<unsigned>> genomes; // 96 u32
    InOut<Vector<unsigned>> mem;     // 6 u32
    Output<Vector<unsigned>> tx_chirp; // 6 u32
    Output<Vector<unsigned>> obs_buf;  // 6 u32

    bool compute(unsigned wid) {
        unsigned tr = *tr_idx;
        unsigned role_flip = tr & 1u;
        if ((tile_id & 1u) != role_flip) {
            tx_chirp[wid] = 0u;
            obs_buf[wid] = 0u;
            return true;
        }
        unsigned pair_even = tile_id & ~1u;
        unsigned Z, M, obsA;
        gen_vault_trial(cfg[0], pair_even, wid, *gen_idx, tr, Z, M, obsA);
        unsigned enc[8];
        unsigned base = wid * GENOME_U32;
        for (unsigned k = 0u; k < 8u; ++k) enc[k] = genomes[base + k];
        unsigned mloc = mem[wid];
        unsigned mA = eval_sensor(enc, obsA, 0u, mloc);
        mem[wid] = mloc;
        unsigned eval_mode = cfg[2];
        unsigned force_zero = (cfg[3] & 1u) || (eval_mode == MODE_ZERO_MUTE);
        if (force_zero) mA = 0u;
        tx_chirp[wid] = mA;
        obs_buf[wid] = obsA;
        return true;
    }
};

// Wave 2 (6x Mk1 Barrel MultiVertex): All 6 workers on Actor tiles execute eval_actor concurrently!
class ActorWorkerVertex : public MultiVertex {
public:
    Input<Vector<unsigned>> cfg;      // [0]=seed, [2]=eval_mode
    Input<unsigned> gen_idx;
    Input<unsigned> tr_idx;
    unsigned tile_id;
    Input<Vector<unsigned>> genomes;  // 96 u32 (own tile genomes)
    Input<Vector<unsigned>> swap_gen; // 96 u32 (island partner-swap tile genomes for MODE_PARTNER_SWAP)
    Input<Vector<unsigned>> rx_chirp; // 6 u32 (from partner_tile)
    Input<Vector<unsigned>> rx_perm;  // 6 u32 (from perm_source_tile for MODE_PERM_MUTE)
    InOut<Vector<unsigned>> mem;      // 6 u32
    Output<Vector<unsigned>> tx_solved; // 6 u32

    bool compute(unsigned wid) {
        unsigned tr = *tr_idx;
        unsigned role_flip = tr & 1u;
        if ((tile_id & 1u) == role_flip) {
            tx_solved[wid] = 0u;
            return true;
        }
        unsigned pair_even = tile_id & ~1u;
        unsigned Z, M, obsA;
        gen_vault_trial(cfg[0], pair_even, wid, *gen_idx, tr, Z, M, obsA);

        unsigned eval_mode = cfg[2];
        unsigned mA = rx_chirp[wid];
        if (eval_mode == MODE_ZERO_MUTE) mA = 0u;
        else if (eval_mode == MODE_PERM_MUTE) mA = rx_perm[wid];

        unsigned dec[8];
        unsigned base = wid * GENOME_U32 + ENC_CODONS; // True two-bank DD: actor executes second half.
        if (eval_mode == MODE_PARTNER_SWAP) {
            for (unsigned k = 0u; k < 8u; ++k) dec[k] = swap_gen[base + k];
        } else {
            for (unsigned k = 0u; k < 8u; ++k) dec[k] = genomes[base + k];
        }
        unsigned mloc = mem[wid];
        unsigned actB = eval_actor(dec, mA, M, 0u, mloc);
        if (eval_mode != MODE_PARTNER_SWAP) {
            mem[wid] = mloc;
        }
        tx_solved[wid] = (actB == Z) ? 1u : 0u;
        return true;
    }
};

// Wave 3 (Tile Supervisor): Strictly conserved intra-tile energy settlement (bit-exact with CPU!)
class TileSettleVertex : public Vertex {
public:
    Input<Vector<unsigned>> cfg;       // [2]=eval_mode, [3]=flags (bit2=record_eval)
    Input<unsigned> tr_idx_in;
    Output<unsigned> tr_idx_out;
    unsigned tile_id;
    Input<Vector<unsigned>> tx_chirp;  // 6 u32 (valid if Sensor)
    Input<Vector<unsigned>> obs_buf;   // 6 u32 (valid if Sensor)
    Input<Vector<unsigned>> tx_solved; // 6 u32 (valid if Actor)
    Input<Vector<unsigned>> rx_solved; // 6 u32 (valid if Sensor, from partner Actor)
    InOut<Vector<unsigned>> energy;    // 6 u32
    InOut<Vector<unsigned>> gscore;    // 6 u32
    InOut<unsigned> chemostat;
    InOut<Vector<unsigned>> joint;     // 64 u32
    InOut<Vector<unsigned>> stats;     // 8 u32

    bool compute() {
        unsigned tr = *tr_idx_in;
        unsigned role_flip = tr & 1u;
        unsigned is_sensor = ((tile_id & 1u) == role_flip) ? 1u : 0u;
        unsigned rec_eval = (cfg[3] >> 2) & 1u;
        unsigned chemo = *chemostat;

        if (is_sensor) {
            // CPU charges every sensor before paying any sensor bounty.
            for (unsigned w = 0u; w < W_PER_TILE; ++w) {
                unsigned e = energy[w];
                transfer_org_to_chemo(e, chemo, BASAL_COST + popc4(tx_chirp[w]));
                energy[w] = e;
            }
            for (unsigned w = 0u; w < W_PER_TILE; ++w) {
                unsigned mA = tx_chirp[w] & 0xFu;
                unsigned e = energy[w];
                if (rx_solved[w]) {
                    gscore[w] = gscore[w] + 1u;
                    transfer_chemo_to_org(chemo, e, LOCK_BOUNTY);
                }
                energy[w] = e;
                if (rec_eval) {
                    unsigned jidx = ((obs_buf[w] & 3u) << 4) | mA;
                    joint[jidx] = joint[jidx] + 1u;
                    stats[2] = stats[2] + popc4(mA);
                }
            }
        } else {
            for (unsigned w = 0u; w < W_PER_TILE; ++w) {
                unsigned e = energy[w];
                transfer_org_to_chemo(e, chemo, BASAL_COST);
                if (tx_solved[w]) {
                    gscore[w] = gscore[w] + 1u;
                    transfer_chemo_to_org(chemo, e, LOCK_BOUNTY);
                    if (rec_eval) stats[0] = stats[0] + 1u;
                }
                if (rec_eval) stats[1] = stats[1] + 1u;
                energy[w] = e;
            }
        }
        *chemostat = chemo;

        // Verify local tile energy invariant every trial!
        unsigned tsum = chemo;
        for (unsigned w = 0u; w < W_PER_TILE; ++w) tsum += energy[w];
        unsigned drift = (tsum >= TILE_E0) ? (tsum - TILE_E0) : (TILE_E0 - tsum);
        if (drift > stats[3]) stats[3] = drift;

        *tr_idx_out = tr + 1u;
        return true;
    }
};

// Wave 4a: Pick best local genome & score on this tile for static Exchange export
class PickBestVertex : public Vertex {
public:
    Input<Vector<unsigned>> genomes; // 96 u32
    Input<Vector<unsigned>> energy;  // 6 u32
    Input<Vector<unsigned>> gscore;  // 6 u32
    Output<Vector<unsigned>> best_g; // 16 u32
    Output<unsigned> best_sc;

    bool compute() {
        unsigned bw = 0u;
        unsigned bs = 0u;
        for (unsigned w = 0u; w < W_PER_TILE; ++w) {
            unsigned sc = (gscore[w] << 8) + (energy[w] & 0xFFu);
            if (w == 0u || sc > bs) { bs = sc; bw = w; }
        }
        *best_sc = bs;
        unsigned base = bw * GENOME_U32;
        for (unsigned k = 0u; k < GENOME_U32; ++k) best_g[k] = genomes[base + k];
        return true;
    }
};

// Wave 4b: Conserved local tile selection + mutation + ring/cross-IPU migration (bit-exact with CPU!)
class EvolveTileVertex : public Vertex {
public:
    Input<Vector<unsigned>> cfg;      // [0]=seed, [3]=flags (bit1=pivot1)
    InOut<unsigned> gen_idx;
    unsigned tile_id;
    InOut<Vector<unsigned>> genomes;  // 96 u32
    InOut<Vector<unsigned>> energy;   // 6 u32
    InOut<Vector<unsigned>> mem;      // 6 u32
    Input<Vector<unsigned>> gscore;   // 6 u32
    InOut<unsigned> chemostat;
    Input<unsigned> my_best_sc;
    Input<Vector<unsigned>> part_g;   // 16 u32 from partner_tile
    Input<unsigned> part_sc;
    Input<Vector<unsigned>> ring_g;   // 16 u32 from ring_next_tile
    Input<unsigned> ring_sc;
    Input<Vector<unsigned>> xipu_g;   // 16 u32 from cross_ipu_tile
    Input<unsigned> xipu_sc;

    bool compute() {
        unsigned seed = cfg[0];
        unsigned gen = *gen_idx;
        unsigned pivot_mode = (cfg[3] >> 1) & 1u;

        unsigned old_g[W_PER_TILE * GENOME_U32];
        for (unsigned i = 0u; i < W_PER_TILE * GENOME_U32; ++i) old_g[i] = genomes[i];

        unsigned order[W_PER_TILE] = {0u, 1u, 2u, 3u, 4u, 5u};
        unsigned wscore[W_PER_TILE];
        for (unsigned w = 0u; w < W_PER_TILE; ++w) {
            wscore[w] = (gscore[w] << 10) + (energy[w] & 0x3FFu);
        }
        for (unsigned i = 1u; i < W_PER_TILE; ++i) {
            unsigned key = order[i];
            unsigned ks = wscore[key];
            int j = (int)i - 1;
            while (j >= 0 && wscore[order[j]] < ks) {
                order[j + 1] = order[j];
                --j;
            }
            order[j + 1] = key;
        }

        unsigned top0 = order[0];
        unsigned top1 = order[1];
        const unsigned *g_top0 = &old_g[top0 * GENOME_U32];
        const unsigned *g_top1 = &old_g[top1 * GENOME_U32];

        unsigned use_xipu = ((gen & 15u) == 15u) ? 1u : 0u;
        unsigned rt_sc = use_xipu ? (*xipu_sc) : (*ring_sc);
        unsigned g_ring[GENOME_U32], g_part[GENOME_U32];
        for (unsigned k = 0u; k < GENOME_U32; ++k) {
            g_ring[k] = use_xipu ? xipu_g[k] : ring_g[k];
            g_part[k] = part_g[k];
        }

        const unsigned *g_dom  = (rt_sc > *my_best_sc) ? g_ring : g_top0;
        const unsigned *g_sync = (*part_sc >= *my_best_sc) ? g_part : g_top0;

        unsigned mut_base = seed ^ (gen * 0x27d4eb2du) ^ (tile_id * 0x165667b1u);
        unsigned tmp[GENOME_U32];

        // order[2]
        mutate_genome(tmp, g_dom, mut_base ^ 0x11111111u, 0u);
        for (unsigned k = 0u; k < GENOME_U32; ++k) genomes[order[2] * GENOME_U32 + k] = tmp[k];

        // order[3]
        if ((gen & 3u) == 0u || pivot_mode >= 1u) {
            for (unsigned k = 0u; k < GENOME_U32; ++k) genomes[order[3] * GENOME_U32 + k] = g_sync[k];
        } else {
            mutate_genome(tmp, g_sync, mut_base ^ 0x22222222u, 0u);
            for (unsigned k = 0u; k < GENOME_U32; ++k) genomes[order[3] * GENOME_U32 + k] = tmp[k];
        }

        // order[4]
        unsigned xover[GENOME_U32];
        for (unsigned k = 0u; k < ENC_CODONS; ++k) xover[k] = g_top0[k];
        for (unsigned k = ENC_CODONS; k < GENOME_U32; ++k) xover[k] = g_part[k];
        mutate_genome(tmp, xover, mut_base ^ 0x33333333u, 0u);
        for (unsigned k = 0u; k < GENOME_U32; ++k) genomes[order[4] * GENOME_U32 + k] = tmp[k];

        // order[5]
        if ((mix32(mut_base ^ 0x44444444u) & 3u) == 0u) {
            mutate_genome(tmp, g_ring, mut_base ^ 0x55555555u, 1u);
        } else {
            mutate_genome(tmp, g_top1, mut_base ^ 0x66666666u, 1u);
        }
        for (unsigned k = 0u; k < GENOME_U32; ++k) genomes[order[5] * GENOME_U32 + k] = tmp[k];

        // Strictly conserved rebalance for replaced workers
        unsigned chemo = *chemostat;
        for (unsigned k = 2u; k < W_PER_TILE; ++k) {
            unsigned w = order[k];
            unsigned e = energy[w];
            if (e < INIT_ORG_E) {
                transfer_chemo_to_org(chemo, e, INIT_ORG_E - e);
            }
            energy[w] = e;
            mem[w] = 0u;
        }
        *chemostat = chemo;
        *gen_idx = gen + 1u;
        return true;
    }
};

// Snapshot / Restore state on tile so causal evaluation probes don't mutate live colony!
class SnapshotStateVertex : public Vertex {
public:
    Input<Vector<unsigned>> energy;
    Input<Vector<unsigned>> mem;
    Input<unsigned> chemostat;
    Output<Vector<unsigned>> snap_energy;
    Output<Vector<unsigned>> snap_mem;
    Output<unsigned> snap_chemo;
    bool compute() {
        for (unsigned w = 0u; w < W_PER_TILE; ++w) {
            snap_energy[w] = energy[w];
            snap_mem[w] = mem[w];
        }
        *snap_chemo = *chemostat;
        return true;
    }
};

class RestoreStateVertex : public Vertex {
public:
    Input<Vector<unsigned>> snap_energy;
    Input<Vector<unsigned>> snap_mem;
    Input<unsigned> snap_chemo;
    Output<Vector<unsigned>> energy;
    Output<Vector<unsigned>> mem;
    Output<unsigned> chemostat;
    bool compute() {
        for (unsigned w = 0u; w < W_PER_TILE; ++w) {
            energy[w] = snap_energy[w];
            mem[w] = snap_mem[w];
        }
        *chemostat = *snap_chemo;
        return true;
    }
};

// Hardware cycle stamper on Tile 0 (scount_l)
class StampStartVertex : public Vertex {
public:
    Output<unsigned> t0_cyc;
    bool compute() {
        *t0_cyc = __builtin_ipu_get_scount_l();
        return true;
    }
};

class StampEndVertex : public Vertex {
public:
    Input<unsigned> t0_cyc;
    Output<unsigned> dt_cyc;
    bool compute() {
        unsigned t1 = __builtin_ipu_get_scount_l();
        *dt_cyc = t1 - *t0_cyc;
        return true;
    }
};

class CrossDueVertex : public Vertex { public: Input<unsigned> gen_idx; Output<bool> due; bool compute(){*due=((*gen_idx & 15u)==15u);return true;} };
