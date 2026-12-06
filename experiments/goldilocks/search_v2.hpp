#pragma once

#include "goldilocks_v2.hpp"
#include <chrono>
#include <cstring>

struct Candidate {
    Genome genome{};
    int points = -1;
};

struct Outcome {
    Candidate best{};
    unsigned first_exact{};
    unsigned proposals{};
    uint64_t atp_granted{}, atp_paid{}, atp_balance{};
    unsigned meme_writes{}, meme_calls{}, meme_uptakes{};
    unsigned ppo_timed_fits{}, ppo_last_fit_next_query{};
};

struct Budget {
    unsigned max_queries{};
    bool use_time{};
    std::chrono::steady_clock::time_point deadline{};

    bool can_continue(unsigned proposals) const {
        if (proposals >= max_queries) return false;
        if (!use_time) return true;
        if ((proposals & 1U) != 0U) return true;
        return std::chrono::steady_clock::now() < deadline;
    }
};

template<class Scorer>
Candidate evaluate(Scorer& score, Outcome& out, const Genome& genome) {
    const Candidate candidate{genome, score(genome)};
    ++out.proposals;
    if (candidate.points > out.best.points) {
        out.best = candidate;
        if (candidate.points == full && out.first_exact == 0) out.first_exact = out.proposals;
    }
    return candidate;
}

constexpr int action_count = 9;
constexpr int feature_count = 8;
using Features = std::array<double, feature_count>;

inline Genome propose(const Genome& parent, const Genome& donor, int action, Rng& rng) {
    Genome child = parent;
    switch (action) {
    case 0:
    case 1:
    case 2: {
        const int count = action == 0 ? 1 : (action == 1 ? 3 : 8);
        for (int i = 0; i < count; ++i) {
            const int bit = rng.index(modules * width);
            child[bit / width] ^= static_cast<uint8_t>(1U << (bit % width));
        }
        break;
    }
    case 3: {
        const int count = 1 << rng.index(7);
        for (int i = 0; i < count; ++i) {
            const int bit = rng.index(modules * width);
            child[bit / width] ^= static_cast<uint8_t>(1U << (bit % width));
        }
        break;
    }
    case 4:
        return random_genome(rng);
    case 5:
        for (int i = 0; i < modules; ++i) {
            const int mask = rng.index(alphabet);
            child[i] = static_cast<uint8_t>((parent[i] & mask) | (donor[i] & ~mask));
        }
        break;
    case 6:
        child[rng.index(modules)] = static_cast<uint8_t>(rng.index(alphabet));
        break;
    case 7: {
        const int span = 1 << rng.index(4);
        const int start = span * rng.index(modules / span);
        std::copy_n(donor.begin() + start, span, child.begin() + start);
        break;
    }
    case 8: {
        const int count = 2 + rng.index(4);
        for (int i = 0; i < count; ++i) child[rng.index(modules)] = static_cast<uint8_t>(rng.index(alphabet));
        break;
    }
    default:
        throw std::runtime_error("unknown action");
    }
    return child;
}

struct alignas(64) Meme64 {
    Genome genome{};
    uint32_t stamp{};
    uint16_t writer{};
    uint16_t points{};
    std::array<uint8_t, 40> reserved{};
};
static_assert(sizeof(Meme64) == 64);

template<class Scorer>
Outcome colony(Scorer& score, Rng& seed_rng, const Budget& budget) {
    struct Island {
        std::array<Candidate, 8> pool{};
        Meme64 archive{};
        uint64_t atp{};
        double mean_quality{};
        double spread{0.02};
        unsigned stale{};
        unsigned local_cycle{};
        int best_points{-1};
    };
    std::array<Island, island_count> islands{};
    std::array<Rng, island_count * slots_per_island> workers{};
    for (auto& worker : workers) worker.state = seed_rng.next();
    Outcome out{};
    for (unsigned step = 0; budget.can_continue(out.proposals); ++step) {
        const unsigned lane = step % static_cast<unsigned>(island_count * slots_per_island);
        auto& rng = workers[lane];
        const int island_id = static_cast<int>(lane % static_cast<unsigned>(island_count));
        auto& island = islands[island_id];
        const bool explorer_island = (island_id & 1) == 1;
        // Allopatric speciation ecology: odd islands are isolated explorer demes that
        // re-speciate from fresh random colonists upon stagnation (never importing external
        // Meme64 traps), while even islands are integrator demes that preserve and recombine
        // surprise-gated Meme64 sub-blocks from across the archipelago.
        if (explorer_island && island.stale >= 1500U) {
            for (auto& slot : island.pool) slot = Candidate{};
            island.archive = Meme64{};
            island.mean_quality = 0.0;
            island.spread = 0.02;
            island.stale = 0;
            island.local_cycle = 0;
            island.best_points = -1;
        }
        const int cycle = static_cast<int>(island.local_cycle++);
        constexpr int income = 4;
        island.atp += income;
        out.atp_granted += income;
        auto& destination = island.pool[rng.index(static_cast<int>(island.pool.size()))];
        const auto& peer = island.pool[rng.index(static_cast<int>(island.pool.size()))];
        const auto& champion = *std::max_element(island.pool.begin(), island.pool.end(),
            [](const Candidate& a, const Candidate& b) { return a.points < b.points; });
        const auto& tournament = destination.points >= peer.points ? destination : peer;
        const auto& parent = rng.index(5) ? champion : tournament;
        const auto& other = island.pool[rng.index(static_cast<int>(island.pool.size()))];
        const int writer = (island_id + island_count + (rng.index(2) ? -1 : 1)) % island_count;
        const int donor_island = rng.index(3) == 0 ? writer : rng.index(island_count);
        const auto& imported = islands[donor_island].archive;
        int action = 4;
        bool used_meme = false;
        Genome donor = other.genome;
        if (cycle >= static_cast<int>(island.pool.size())) {
            const int operator_roll = rng.index(100);
            if (explorer_island) {
                // Pure allopatric exploration: focus on local single-module discovery + intra-pool crossover
                if (operator_roll < 86) action = 6;
                else if (operator_roll < 95) action = 7;
                else if (operator_roll < 98) action = 8;
                else if (operator_roll < 99) action = 0;
            } else {
                // Integrator island: combine local refinement with surprise-gated Meme64 sub-block crossover
                if (operator_roll < 52) action = 6;
                else if (operator_roll < 92) action = 7;
                else if (operator_roll < 96) action = 8;
                else if (operator_roll < 98) action = 0;
                if (action == 7 && imported.stamp && island.atp >= 8) {
                    used_meme = true;
                    donor = imported.genome;
                }
            }
        }
        const unsigned toll = used_meme ? 8U : (action == 6 ? 3U : (action >= 7 ? 4U : 2U));
        if (island.atp < toll) {
            action = 0;
            used_meme = false;
            island.atp -= 2;
            out.atp_paid += 2;
        } else {
            island.atp -= toll;
            out.atp_paid += toll;
        }
        out.meme_calls += used_meme;
        const int old_points = parent.points;
        const Candidate child = evaluate(score, out, propose(parent.genome, donor, action, rng));
        const double quality = double(child.points) / full;
        const double residual = quality - island.mean_quality;
        const bool surprising = cycle >= static_cast<int>(island.pool.size()) &&
                                residual > std::max(0.055, 1.4 * island.spread);
        if (cycle < static_cast<int>(island.pool.size())) {
            island.pool[cycle] = child;
            island.mean_quality += (quality - island.mean_quality) / double(cycle + 1);
            if (child.points > island.best_points) island.best_points = child.points;
        } else {
            island.mean_quality += 0.06 * residual;
            island.spread += 0.06 * (std::abs(residual) - island.spread);
            if (child.points > destination.points ||
                (child.points == destination.points && rng.index(2) == 0)) destination = child;
            if (used_meme && child.points > old_points) ++out.meme_uptakes;
            if (child.points > island.best_points) {
                island.best_points = child.points;
                island.stale = 0;
            } else {
                ++island.stale;
            }
        }
        if (surprising && child.points > island.archive.points && island.atp >= 4) {
            island.archive.genome = child.genome;
            island.archive.stamp = step + 1;
            island.archive.points = static_cast<uint16_t>(child.points);
            island.archive.writer = static_cast<uint16_t>(island_id);
            island.atp -= 4;
            out.atp_paid += 4;
            ++out.meme_writes;
        }
    }
    for (const auto& island : islands) out.atp_balance += island.atp;
    if (out.atp_granted != out.atp_balance + out.atp_paid) throw std::runtime_error("ATP drift");
    return out;
}

struct Population {
    static constexpr int size = 32;
    std::array<Candidate, size> members{};
    unsigned stale{};
    double acceptance{};

    int parent_index(unsigned step, Rng& rng) const {
        if (step < static_cast<unsigned>(size)) return static_cast<int>(step);
        const int left = rng.index(size), right = rng.index(size);
        if (rng.index(4) == 0) return left;
        return members[left].points >= members[right].points ? left : right;
    }

    Features features(unsigned step, unsigned scale_steps, const Candidate& parent, const Candidate& best) const {
        const double progress = std::min(1.0, double(step) / double(std::max(1U, scale_steps)));
        return {1.0, progress, std::max(0.0, double(parent.points) / full),
                std::max(0.0, double(best.points) / full),
                std::min(1.0, stale / 1000.0), acceptance,
                double(std::max(0, best.points - parent.points)) / full,
                double(step % static_cast<unsigned>(size)) / size};
    }

    void update(unsigned step, int parent, Candidate child, int best_before, Rng& rng) {
        const int destination = step < static_cast<unsigned>(size) ? static_cast<int>(step) :
            (rng.index(5) == 0 ? rng.index(size) : parent);
        const bool accept = child.points >= members[destination].points;
        if (accept || (step >= static_cast<unsigned>(size) && (step + 1) % 257 == 0)) members[destination] = child;
        stale = child.points > best_before ? 0 : stale + 1;
        acceptance += 0.01 * (accept - acceptance);
    }
};

inline int flat_action(Rng& rng) {
    const int p = rng.index(100);
    if (p < 32) return 0;
    if (p < 50) return 1;
    if (p < 65) return 2;
    if (p < 83) return 3;
    if (p < 91) return 4;
    return 5;
}

template<class Scorer>
Outcome flat(Scorer& score, Rng& rng, const Budget& budget) {
    Outcome out{};
    Population population{};
    for (unsigned step = 0; budget.can_continue(out.proposals); ++step) {
        const int index = population.parent_index(step, rng);
        const auto& parent = population.members[index];
        const auto& donor = population.members[rng.index(Population::size)];
        const int best_before = out.best.points;
        const Candidate child = evaluate(score, out, propose(parent.genome, donor.genome,
            step < static_cast<unsigned>(Population::size) ? 4 : flat_action(rng), rng));
        population.update(step, index, child, best_before, rng);
    }
    return out;
}

struct Network {
    static constexpr int hidden_count = 12;
    static constexpr int outputs = action_count + 1;
    std::array<Features, hidden_count> input{};
    std::array<std::array<double, hidden_count + 1>, outputs> output{};

    explicit Network(Rng& rng) {
        for (auto& row : input) for (auto& v : row) v = 0.24 * (rng.unit() - 0.5);
        for (auto& row : output) for (auto& v : row) v = 0.16 * (rng.unit() - 0.5);
    }

    struct Pass {
        std::array<double, hidden_count + 1> hidden{};
        std::array<double, outputs> raw{};
    };

    Pass forward(const Features& x) const {
        Pass pass{};
        for (int h = 0; h < hidden_count; ++h) {
            pass.hidden[h] = std::tanh(std::inner_product(input[h].begin(), input[h].end(), x.begin(), 0.0));
        }
        pass.hidden.back() = 1.;
        for (int a = 0; a < outputs; ++a) {
            pass.raw[a] = std::inner_product(output[a].begin(), output[a].end(), pass.hidden.begin(), 0.0);
        }
        return pass;
    }

    void update(const Features& x, const Pass& pass, const std::array<double, outputs>& ascent,
                double scale) {
        std::array<double, hidden_count> upstream{};
        for (int a = 0; a < outputs; ++a) {
            for (int h = 0; h < hidden_count; ++h) upstream[h] += ascent[a] * output[a][h];
            for (int h = 0; h <= hidden_count; ++h) output[a][h] += scale * ascent[a] * pass.hidden[h];
        }
        for (int h = 0; h < hidden_count; ++h) {
            const double grad = scale * upstream[h] * (1. - pass.hidden[h] * pass.hidden[h]);
            for (int f = 0; f < feature_count; ++f) input[h][f] += grad * x[f];
        }
    }
};

using Probabilities = std::array<double, action_count>;

inline Probabilities softmax(const Network::Pass& pass) {
    Probabilities probability{};
    const double maximum = *std::max_element(pass.raw.begin(), pass.raw.begin() + action_count);
    double total = 0;
    for (int i = 0; i < action_count; ++i) total += (probability[i] = std::exp(pass.raw[i] - maximum));
    for (auto& p : probability) p /= total;
    return probability;
}

inline int sample(const Probabilities& probability, Rng& rng) {
    double u = rng.unit();
    for (int a = 0; a < action_count - 1; ++a) {
        if ((u -= probability[a]) < 0.) return a;
    }
    return action_count - 1;
}

struct Rollout {
    Features x{};
    int action{};
    double old_probability{}, reward{}, advantage{};
};

inline void ppo_update(Network& policy, std::vector<Rollout>& batch, Rng& rng, int setting) {
    constexpr std::array<double, 3> rates{0.002, 0.006, 0.016};
    constexpr double clipping = 0.2;
    double sum = 0, squares = 0;
    for (const auto& r : batch) {
        sum += r.advantage;
        squares += r.advantage * r.advantage;
    }
    const double mean = sum / batch.size();
    const double stddev = std::sqrt(std::max(1.e-6, squares / batch.size() - mean * mean));
    std::vector<int> order(batch.size());
    std::iota(order.begin(), order.end(), 0);
    for (int epoch = 0; epoch < 3; ++epoch) {
        for (int n = static_cast<int>(order.size()); n > 1; --n) std::swap(order[n - 1], order[rng.index(n)]);
        for (const auto index : order) {
            const auto& r = batch[index];
            const auto pass = policy.forward(r.x);
            const auto p = softmax(pass);
            const double ratio = p[r.action] / r.old_probability;
            const double advantage = std::clamp((r.advantage - mean) / stddev, -4., 4.);
            const bool clipped = advantage >= 0. ? ratio > 1. + clipping : ratio < 1. - clipping;
            const double gain = clipped ? 0. : ratio * advantage;
            const double entropy = -std::inner_product(p.begin(), p.end(), p.begin(), 0.,
                std::plus<double>{}, [](double a, double b) { return a * std::log(b); });
            std::array<double, Network::outputs> ascent{};
            for (int a = 0; a < action_count; ++a) {
                ascent[a] = gain * ((a == r.action) - p[a]) - 0.015 * p[a] * (std::log(p[a]) + entropy);
            }
            ascent.back() = 0.5 * (r.reward - pass.raw.back());
            policy.update(r.x, pass, ascent, rates.at(setting));
        }
    }
    batch.clear();
}

template<class Scorer>
Outcome neural(Scorer& score, Rng& rng, const Budget& budget, bool expert_bank, int setting) {
    Outcome out{};
    Population population{};
    std::array<Network, 3> experts{Network(rng), Network(rng), Network(rng)};
    Network policy(rng);
    std::vector<Rollout> batch;
    batch.reserve(128);
    const unsigned scale_steps = budget.use_time ? static_cast<unsigned>(default_eval_budget) : budget.max_queries;
    for (unsigned step = 0; budget.can_continue(out.proposals); ++step) {
        // In a timed cell, start a fit only after admitting the query that will
        // use its policy. If there is no next query, there is no final fit.
        if (budget.use_time && !expert_bank && batch.size() == 128) {
            ppo_update(policy, batch, rng, setting);
            ++out.ppo_timed_fits;
            out.ppo_last_fit_next_query = out.proposals + 1;
        }
        const int index = population.parent_index(step, rng);
        const auto parent = population.members[index];
        const auto donor = population.members[rng.index(Population::size)];
        const int best_before = out.best.points;
        const auto x = population.features(step, scale_steps, parent, out.best);
        const int expert_id = population.stale > 400 ? 2 : (parent.points < full / 3 ? 0 : 1);
        auto& net = expert_bank ? experts[expert_id] : policy;
        const auto pass = net.forward(x);
        const auto probability = softmax(pass);
        int action = 4;
        if (step >= static_cast<unsigned>(Population::size)) {
            if (expert_bank) {
                action = rng.index(5) == 0 ? rng.index(action_count) :
                    static_cast<int>(std::max_element(pass.raw.begin(), pass.raw.begin() + action_count) -
                                     pass.raw.begin());
            } else {
                action = sample(probability, rng);
            }
        }
        const Candidate child = evaluate(score, out, propose(parent.genome, donor.genome, action, rng));
        if (step >= static_cast<unsigned>(Population::size)) {
            const double reward = std::clamp((child.points - parent.points) / 32.0, -0.6, 1.5) +
                                  0.3 * (child.points > best_before);
            if (expert_bank) {
                std::array<double, Network::outputs> ascent{};
                ascent[action] = reward - pass.raw[action];
                net.update(x, pass, ascent, 0.018);
            } else {
                batch.push_back({x, action, probability[action], reward, reward - pass.raw.back()});
                if (!budget.use_time && batch.size() == 128) ppo_update(policy, batch, rng, setting);
            }
        }
        population.update(step, index, child, best_before, rng);
    }
    if (!budget.use_time && !expert_bank && !batch.empty()) ppo_update(policy, batch, rng, setting);
    return out;
}

template<class Scorer>
Outcome random_search(Scorer& score, Rng& rng, const Budget& budget) {
    Outcome out{};
    while (budget.can_continue(out.proposals)) evaluate(score, out, random_genome(rng));
    return out;
}

// B4: Structure-Aware Separable Module Sweep (exact coordinate ascent over the 16 public modules
// with randomised locus order + automatic random restarts upon hitting a local optimum).
template<class Scorer>
Outcome module_sweep(Scorer& score, Rng& rng, const Budget& budget) {
    Outcome out{};
    if (!budget.can_continue(out.proposals)) return out;
    Candidate current = evaluate(score, out, random_genome(rng));
    std::array<int, modules> loci{};
    std::iota(loci.begin(), loci.end(), 0);
    std::array<int, alphabet> order{};
    std::iota(order.begin(), order.end(), 0);
    while (budget.can_continue(out.proposals)) {
        for (int n = modules; n > 1; --n) std::swap(loci[n - 1], loci[rng.index(n)]);
        bool improved = false;
        for (const int locus : loci) {
            if (!budget.can_continue(out.proposals)) break;
            Candidate best = current;
            for (int n = alphabet; n > 1; --n) std::swap(order[n - 1], order[rng.index(n)]);
            for (const int allele : order) {
                if (!budget.can_continue(out.proposals)) break;
                if (allele == current.genome[locus]) continue;
                Genome genome = current.genome;
                genome[locus] = static_cast<uint8_t>(allele);
                const Candidate child = evaluate(score, out, genome);
                if (child.points > best.points) best = child;
            }
            if (best.points > current.points) {
                current = best;
                improved = true;
            }
        }
        // On local-optimum plateau or after solve, restart from a fresh random genome so no
        // queries are wasted sitting idle at a deceptive trap.
        if (!improved || current.points == full) {
            if (!budget.can_continue(out.proposals)) break;
            current = evaluate(score, out, random_genome(rng));
        }
    }
    return out;
}
