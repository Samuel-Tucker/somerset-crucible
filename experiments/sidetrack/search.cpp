#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

constexpr unsigned budget = 65'536;
constexpr int island_count = 8, workers_per_island = 4, pool_size = 8;

struct Rng {
    std::mt19937_64 engine;
    int index(int count) { return static_cast<int>(engine() % static_cast<unsigned>(count)); }
};
using Genome = std::vector<int>;

struct Problem {
    bool sat;
    int size;
    int full;
    std::vector<std::pair<uint32_t, uint32_t>> clauses;
    std::array<int, 16> table{};
    std::array<std::array<int, 16>, 28> maps{};

    int score(const Genome& genome) const {
        if (sat) {
            uint32_t bits = 0;
            for (int i = 0; i < size; ++i) bits |= uint32_t(genome[i]) << i;
            int points = 0;
            for (const auto& [positive, negative] : clauses) {
                points += ((bits & positive) | (~bits & negative)) != 0;
            }
            return points;
        }
        std::array<int, 16> values{};
        for (int i = 0; i < 16; ++i) values[i] = i;
        for (int gate : genome) {
            for (int& value : values) value = maps[gate][value];
        }
        int points = 0;
        for (int i = 0; i < 16; ++i) points += 4 - std::popcount(unsigned(values[i] ^ table[i]));
        return points;
    }

    Genome random(Rng& rng) const {
        Genome child(sat ? size : rng.index(size + 1));
        for (int& gene : child) gene = rng.index(sat ? 2 : 28);
        return child;
    }

    void mutate(Genome& child, Rng& rng) const {
        if (sat) {
            child[rng.index(size)] ^= 1;
            return;
        }
        int length = static_cast<int>(child.size());
        int action = rng.index(6);
        if (length == 0 || (length < size && action == 0)) {
            child.insert(child.begin() + rng.index(length + 1), rng.index(28));
        } else if (action == 1) {
            child.erase(child.begin() + rng.index(length));
        } else if (action == 2 && length > 1) {
            int i = rng.index(length - 1);
            std::swap(child[i], child[i + 1]);
        } else {
            int& gate = child[rng.index(length)];
            gate = (gate + 1 + rng.index(27)) % 28;
        }
    }

    void stitch(Genome& child, const Genome& donor, Rng& rng) const {
        if (donor.empty()) {
            mutate(child, rng);
        } else if (sat) {
            int count = 4 + rng.index(7);
            int start = rng.index(size - count + 1);
            std::copy_n(donor.begin() + start, count, child.begin() + start);
        } else {
            int take = 1 + rng.index(std::min(4, static_cast<int>(donor.size())));
            int from = rng.index(static_cast<int>(donor.size()) - take + 1);
            int at = rng.index(static_cast<int>(child.size()) + 1);
            int remove = std::min(static_cast<int>(child.size()) - at, take);
            take = std::min(take, size - static_cast<int>(child.size()) + remove);
            if (take == 0) {
                mutate(child, rng);
                return;
            }
            child.erase(child.begin() + at, child.begin() + at + remove);
            child.insert(child.begin() + at, donor.begin() + from, donor.begin() + from + take);
        }
    }
};

Problem read_problem(const std::string& task) {
    Problem p{};
    p.sat = task == "sat";
    std::cin >> p.size;
    if (p.sat) {
        std::cin >> p.full;
        for (int row = 0; row < p.full; ++row) {
            uint32_t positive = 0, negative = 0;
            for (int t = 0; t < 3; ++t) {
                int literal;
                if (!(std::cin >> literal) || literal == 0 || std::abs(literal) > p.size) {
                    throw std::runtime_error("bad literal");
                }
                (literal > 0 ? positive : negative) |= uint32_t{1} << (std::abs(literal) - 1);
            }
            p.clauses.emplace_back(positive, negative);
        }
    } else {
        if (task != "circuit") throw std::runtime_error("bad task");
        p.full = 64;
        for (int& output : p.table) std::cin >> output;
        int gate = 0;
        for (int target = 0; target < 4; ++target) {
            auto fill = [&](int controls) {
                for (int x = 0; x < 16; ++x) {
                    p.maps[gate][x] = ((x & controls) == controls) ? x ^ (1 << target) : x;
                }
                ++gate;
            };
            fill(0);
            for (int a = 0; a < 4; ++a) if (a != target) fill(1 << a);
            for (int a = 0; a < 4; ++a) {
                for (int b = a + 1; b < 4; ++b) {
                    if (a != target && b != target) fill((1 << a) | (1 << b));
                }
            }
        }
    }
    if (!std::cin) throw std::runtime_error("incomplete fixture");
    return p;
}

struct Candidate {
    Genome genome;
    int points = -1;
};

struct Outcome {
    Candidate best;
    unsigned queries = 0, balance = 0, granted = 0, paid = 0;
    unsigned writes = 0, imports = 0, improved_imports = 0, restarts = 0;

    Candidate evaluate(const Problem& p, Genome genome) {
        int points = p.score(genome);
        ++queries;
        Candidate child{std::move(genome), points};
        if (points > best.points) best = child;
        return child;
    }

    bool active(const Problem& p) const { return queries < budget && best.points < p.full; }
};

Outcome flat(const Problem& p, uint64_t seed) {
    Rng rng{std::mt19937_64(seed)};
    Outcome out;
    Candidate current;
    unsigned stale = 256;
    while (out.active(p)) {
        if (stale == 256) {
            out.restarts += out.queries > 0;
            current = out.evaluate(p, p.random(rng));
            stale = 0;
            continue;
        }
        Genome proposal = current.genome;
        p.mutate(proposal, rng);
        Candidate child = out.evaluate(p, std::move(proposal));
        stale = child.points > current.points ? 0 : stale + 1;
        if (child.points >= current.points) current = std::move(child);
    }
    return out;
}

Outcome colony(const Problem& p, uint64_t seed) {
    struct Island {
        std::array<Candidate, pool_size> pool{};
        Candidate archive;
        unsigned energy = 0, cycle = 0, stale = 0;
        int best_points = -1;
        double mean = 0, spread = 0.02;
    };
    std::array<Island, island_count> islands;
    std::array<Rng, island_count * workers_per_island> workers;
    std::mt19937_64 start(seed);
    for (auto& worker : workers) worker.engine.seed(start());
    Outcome out;
    while (out.active(p)) {
        auto lane = out.queries % workers.size();
        auto id = lane % islands.size();
        auto& rng = workers[lane];
        auto& island = islands[id];
        bool explorer = id % 2 == 1;
        if (explorer && island.stale >= 1500) {
            auto energy = island.energy;
            island = Island{};
            island.energy = energy;
            ++out.restarts;
        }
        unsigned cycle = island.cycle++;
        island.energy += 4;
        out.granted += 4;
        auto& destination = island.pool[rng.index(pool_size)];
        const auto& peer = island.pool[rng.index(pool_size)];
        const auto& other = island.pool[rng.index(pool_size)];
        const auto& champion = *std::max_element(island.pool.begin(), island.pool.end(),
            [](const Candidate& a, const Candidate& b) { return a.points < b.points; });
        const auto& parent = rng.index(5) ? champion : (destination.points >= peer.points ? destination : peer);
        bool warm = cycle < pool_size;
        unsigned cost = 2;
        bool imported = false;
        Genome proposal;
        int roll = rng.index(100);
        if (warm || roll >= 98) {
            proposal = p.random(rng);
        } else {
            proposal = parent.genome;
            if (roll < (explorer ? 86 : 52)) {
                p.mutate(proposal, rng);
                cost = 3;
            } else if (roll < (explorer ? 95 : 92)) {
                auto adjacent = (id + islands.size() + (rng.index(2) ? 1 : islands.size() - 1)) % islands.size();
                const auto& donor = islands[rng.index(3) == 0 ? adjacent : rng.index(island_count)].archive;
                imported = !explorer && donor.points >= 0 && island.energy >= 8;
                p.stitch(proposal, imported ? donor.genome : other.genome, rng);
                cost = imported ? 8 : 4;
            } else {
                p.mutate(proposal, rng);
                p.mutate(proposal, rng);
                cost = 4;
            }
        }
        island.energy -= cost;
        out.paid += cost;
        out.imports += imported;
        auto child = out.evaluate(p, std::move(proposal));
        double quality = double(child.points) / p.full;
        double residual = quality - island.mean;
        if (warm) {
            island.pool[cycle] = child;
            island.mean += residual / (cycle + 1);
        } else {
            bool surprising = residual > std::max(0.055, 1.4 * island.spread);
            island.mean += 0.06 * residual;
            island.spread += 0.06 * (std::abs(residual) - island.spread);
            out.improved_imports += imported && child.points > parent.points;
            if (child.points > destination.points || (child.points == destination.points && rng.index(2) == 0)) {
                destination = child;
            }
            if (surprising && child.points > island.archive.points && island.energy >= 4) {
                island.archive = child;
                island.energy -= 4;
                out.paid += 4;
                ++out.writes;
            }
        }
        if (child.points > island.best_points) {
            island.best_points = child.points;
            island.stale = 0;
        } else if (!warm) {
            ++island.stale;
        }
    }
    for (const auto& island : islands) out.balance += island.energy;
    if (out.balance + out.paid != out.granted) throw std::runtime_error("energy drift");
    return out;
}

void report(const std::string& id, char arm, const Problem& p, const Outcome& out, double elapsed) {
    std::cout << "{\"id\":\"" << id << "\",\"arm\":\"" << arm << "\",\"score\":" << out.best.points
              << ",\"full\":" << p.full << ",\"solved\":" << (out.best.points == p.full ? "true" : "false")
              << ",\"wall_s\":" << std::setprecision(12) << elapsed << ",\"queries\":" << out.queries
              << ",\"energy\":{\"granted\":" << out.granted << ",\"paid\":" << out.paid
              << ",\"balance\":" << out.balance << "},\"writes\":" << out.writes << ",\"imports\":" << out.imports
              << ",\"improved_imports\":" << out.improved_imports << ",\"restarts\":" << out.restarts
              << ",\"candidate\":";
    if (p.sat) {
        std::cout << '"';
        for (int bit : out.best.genome) std::cout << bit;
        std::cout << '"';
    } else {
        std::cout << '[';
        for (std::size_t i = 0; i < out.best.genome.size(); ++i) {
            if (i != 0) std::cout << ',';
            std::cout << out.best.genome[i];
        }
        std::cout << ']';
    }
    std::cout << "}\n";
}

int main() {
    std::string id, task;
    uint64_t seed;
    unsigned index = 0;
    while (std::cin >> id >> task >> seed) {
        Problem p = read_problem(task);
        for (char arm : std::string_view(++index % 2 ? "AD" : "DA")) {
            auto begin = std::chrono::steady_clock::now();
            Outcome out = arm == 'A' ? colony(p, seed) : flat(p, seed);
            auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
            report(id, arm, p, out, elapsed);
        }
    }
    return std::cin.eof() ? 0 : 1;
}
