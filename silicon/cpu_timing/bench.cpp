#include "world_abi.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <vector>
#ifdef _OPENMP
#include <omp.h>
#endif

constexpr unsigned gens = 500;
constexpr unsigned tiles = BDVP8_N_TILES;
static_assert(tiles * BDVP8_SLOTS == 14592);

using Clock = std::chrono::steady_clock;

struct State {
    bdvp8_tile tile;
    uint32_t generation;
    uint32_t drift_a;
    uint32_t drift_b;
};
static_assert(sizeof(State) == (abi::tile + 3) * sizeof(uint32_t));

unsigned balance(const bdvp8_tile& tile) {
    unsigned energy = tile.reservoir;
    for (auto value : tile.energy) energy += value;
    return energy;
}

unsigned distance(unsigned a, unsigned b) {
    return a < b ? b - a : a - b;
}

double cpu_seconds() {
    timespec value{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &value) != 0)
        throw std::runtime_error("process CPU clock failed");
    return value.tv_sec + value.tv_nsec * 1e-9;
}

struct Evolution {
    bdvp8_cfg config;
    std::vector<State> state = std::vector<State>(tiles);
    std::vector<bdvp8_offer> offers = std::vector<bdvp8_offer>(tiles);
    std::array<std::array<unsigned, tiles>, 8> donors{};
    bdvp8_world world{};

    explicit Evolution(const bdvp8_cfg& cfg) : config(cfg) {
        for (unsigned tile = 0; tile < tiles; ++tile) {
            bdvp8_tile_init(&config, &state[tile].tile, tile);
            for (unsigned epoch = 0; epoch < donors.size(); ++epoch)
                donors[epoch][tile] = bdvp8_donor_tile(tile, epoch);
        }
    }

    void play(unsigned gen, unsigned tile) {
        auto& row = state[tile];
        bdvp8_scratch scratch;
        unsigned before = balance(row.tile);
        auto& offer = offers[tile];
        bdvp8_tile_phaseA(&config, &world, &row.tile, nullptr, gen, tile,
                          &offer, nullptr, &scratch);
        unsigned after = balance(row.tile) + (offer.valid ? offer.energy : 0);
        row.drift_a = std::max(row.drift_a, distance(before, after));
    }

    void receive(unsigned gen, unsigned tile) {
        auto& row = state[tile];
        const auto& offer = offers[donors[gen & 7][tile]];
        unsigned before = balance(row.tile) + (offer.valid ? offer.energy : 0);
        bdvp8_tile_phaseB(&config, &row.tile, &offer, nullptr, nullptr, gen, tile);
        row.drift_b = std::max(row.drift_b, distance(before, balance(row.tile)));
        ++row.generation;
    }

    int advance() {
        // default_500 has no regime changes, so build the invariant world once
        // inside the timed interval. Routing above is fixed in the C2 graph too.
        bdvp8_world_build(&world, config.seed, 0);
        int threads = 1;
#ifdef _OPENMP
#pragma omp parallel
        {
#pragma omp master
            threads = omp_get_num_threads();
            for (unsigned gen = 0; gen < gens; ++gen) {
#pragma omp for schedule(static)
                for (unsigned tile = 0; tile < tiles; ++tile) play(gen, tile);
#pragma omp for schedule(static)
                for (unsigned tile = 0; tile < tiles; ++tile) receive(gen, tile);
            }
        }
#else
        for (unsigned gen = 0; gen < gens; ++gen) {
            for (unsigned tile = 0; tile < tiles; ++tile) play(gen, tile);
            for (unsigned tile = 0; tile < tiles; ++tile) receive(gen, tile);
        }
#endif
        return threads;
    }

    uint64_t energy() const {
        uint64_t total = 0;
        for (const auto& row : state) total += balance(row.tile);
        return total;
    }
};

int main(int argc, char** argv) {
    if (argc != 3) throw std::runtime_error("usage: bench SEALED_INPUT STATE_OUTPUT");
    auto expected = bdvp8_default_cfg(20261206u);
    bdvp8_cfg config{};
    std::ifstream input(argv[1], std::ios::binary);
    input.read(reinterpret_cast<char*>(&config), sizeof(config));
    if (!input || input.peek() != EOF || std::memcmp(&config, &expected, sizeof(config)))
        throw std::runtime_error("sealed configuration differs from default_500");
    Evolution evolution(config);
    const auto initial = evolution.energy();

    const double cpu_start = cpu_seconds();
    const auto start = Clock::now();
    const int threads = evolution.advance();
    const auto stop = Clock::now();
    const double cpu_stop = cpu_seconds();

    const auto final = evolution.energy();
    unsigned max_drift_a = 0, max_drift_b = 0;
    for (const auto& row : evolution.state) {
        if (row.generation != gens) throw std::runtime_error("wrong generation");
        max_drift_a = std::max(max_drift_a, row.drift_a);
        max_drift_b = std::max(max_drift_b, row.drift_b);
    }
    if (initial != 18969600 || final != initial || max_drift_a || max_drift_b)
        throw std::runtime_error("energy ledger drift");
    std::ofstream out(argv[2], std::ios::binary);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.write(reinterpret_cast<const char*>(evolution.state.data()), tiles * sizeof(State));
    out.close();
    std::cout << std::setprecision(17)
              << "{\"seconds\":" << std::chrono::duration<double>(stop - start).count()
              << ",\"process_cpu_seconds\":" << cpu_stop - cpu_start
              << ",\"threads\":" << threads << ",\"initial_energy\":" << initial
              << ",\"final_energy\":" << final << ",\"phase_a_drift\":" << max_drift_a
              << ",\"phase_b_drift\":" << max_drift_b << "}\n";
}
