#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

constexpr int modules = 16;
constexpr int pairs = modules / 2;
constexpr int width = 8;
constexpr int alphabet = 1 << width;
constexpr int probes = 32;
constexpr int audit_strata = 512;

// Coupled cross-module epistasis scoring constants (GOLDILOCKS-V2)
constexpr int pts_true_base = 14;
constexpr int pts_dec_base = 18;
constexpr int pts_true_pair_bonus = 32;
constexpr int pts_dec_pair_bonus = 10;
constexpr int pts_clash_penalty = 20;
constexpr int pts_true_hier_unit = 20;
constexpr int pts_dec_hier_tree_unit = 2;
constexpr int pts_dec_hier_proto_unit = 1;
constexpr int full = modules * pts_true_base + pairs * pts_true_pair_bonus + (pairs - 1) * pts_true_hier_unit;
static_assert(full == 620);

constexpr int max_budget = 2000000;
constexpr int default_eval_budget = 245760;
constexpr int island_count = 24;
constexpr int slots_per_island = 608;
static_assert(island_count * slots_per_island == 14592);

using Genome = std::array<uint8_t, modules>;
using Signature = std::array<uint32_t, 3>;

enum class Family : uint8_t { Tree, Protocol };

struct Rng {
    uint64_t state;

    uint64_t next() {
        uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31);
    }

    int index(int n) {
        const uint64_t threshold = (uint64_t(0) - uint64_t(n)) % uint64_t(n);
        uint64_t draw;
        do { draw = next(); } while (draw < threshold);
        return static_cast<int>(draw % uint64_t(n));
    }

    double unit() { return (next() >> 11) * 0x1.0p-53; }
};

inline Genome random_genome(Rng& rng) {
    Genome result{};
    for (auto& allele : result) allele = static_cast<uint8_t>(rng.index(alphabet));
    return result;
}

inline int pop(uint32_t x) { return __builtin_popcount(x); }

inline uint8_t field_product(uint8_t a, uint8_t b) {
    unsigned result = 0;
    while (b) {
        if (b & 1) result ^= a;
        a <<= 1;
        if (a & 8) a ^= 0b1011;
        b >>= 1;
    }
    return static_cast<uint8_t>(result);
}

inline uint8_t tree_chip(uint8_t allele, unsigned step) {
    const unsigned i = step & 7, half = (step >> 3) & 3;
    const unsigned a = (allele >> i) & 1;
    const unsigned b = (allele >> ((i + 1 + half) & 7)) & 1;
    const unsigned c = (allele >> ((i + 3 + half) & 7)) & 1;
    return static_cast<uint8_t>(a | (b << 1) | ((c ^ (a & b)) << 2));
}

inline uint8_t protocol_next(uint8_t state) {
    const unsigned feedback = ((state >> 0) ^ (state >> 2) ^
        ((state >> 4) & (state >> 5))) & 1;
    return static_cast<uint8_t>((state >> 1) | (feedback << 7));
}

inline uint8_t protocol_emit(uint8_t state) {
    const unsigned a = state & 1, b = (state >> 1) & 1, c = (state >> 5) & 1;
    return static_cast<uint8_t>(a | (b << 1) | ((c ^ (a & b)) << 2));
}

inline uint8_t chip(Family family, uint8_t allele, unsigned step) {
    if (family == Family::Tree) return tree_chip(allele, step);
    while (step--) allele = protocol_next(allele);
    return protocol_emit(allele);
}

inline uint8_t label(Family family, uint8_t allele, unsigned step,
                     uint8_t x, uint8_t y, uint8_t t) {
    return chip(family, allele, step) ^ field_product(x, y) ^ t;
}

inline void put_symbol(Signature& code, int index, unsigned symbol) {
    for (unsigned bit = 0; bit < code.size(); ++bit) {
        code[bit] |= ((symbol >> bit) & 1U) << index;
    }
}

// Cross-module shared-bus parity combiner (Tree: GF/XOR bus parity; Protocol: rotated feedback carry).
inline Signature couple_signatures(Family family, const Signature& a, const Signature& b) {
    Signature out{};
    if (family == Family::Tree) {
        for (int k = 0; k < 3; ++k) out[k] = a[k] ^ b[k];
    } else {
        for (int k = 0; k < 3; ++k) {
            const uint32_t rot = (a[k] << 1) | (a[k] >> 31);
            out[k] = rot ^ b[k];
        }
    }
    return out;
}

struct ProgramTable {
    std::array<Signature, alphabet> signatures{};
    std::array<std::array<uint8_t, probes>, alphabet> audit{};
    std::array<std::array<uint8_t, probes>, alphabet> protocol_states{};

    explicit ProgramTable(Family family) {
        for (int allele = 0; allele < alphabet; ++allele) {
            for (int j = 0; j < probes; ++j) {
                put_symbol(signatures[allele], j, chip(family, allele, j));
                const uint8_t audit_input = family == Family::Tree ?
                    static_cast<uint8_t>(allele * 197U + 101U) : allele;
                audit[allele][j] = chip(family, audit_input, j + probes);
                if (family == Family::Protocol)
                    protocol_states[allele][j] = j == 0 ? allele :
                        protocol_next(protocol_states[allele][j - 1]);
            }
        }
    }
};

struct AuditPattern {
    int leaf;
    int step;
    uint8_t x, y;
};

inline AuditPattern audit_pattern(int stratum) {
    int context = stratum / modules;
    return {stratum % modules, context, static_cast<uint8_t>((context * 5 + 1) & 7),
            static_cast<uint8_t>(((context >> 2) + context * 3) & 7)};
}

using Palette = std::array<uint8_t, 8>;

inline Palette expected_palette(uint8_t chip_value, AuditPattern pattern) {
    Palette labels{};
    for (unsigned t = 0; t < labels.size(); ++t) {
        labels[t] = chip_value ^ field_product(pattern.x, pattern.y) ^ t;
    }
    return labels;
}

inline void shuffle(Palette& labels, Rng& rng) {
    for (int n = static_cast<int>(labels.size()); n > 1; --n) {
        std::swap(labels[n - 1], labels[rng.index(n)]);
    }
}

struct Instance {
    Family family{};
    bool shuffled{};
    Genome lures{};
    std::array<Signature, modules> scored_true{};
    std::array<Signature, modules> scored_dec{};
    std::array<Signature, pairs> bus_true{};
    std::array<Signature, pairs> bus_dec{};
    std::array<Palette, audit_strata> audit{};
    std::array<uint8_t, audit_strata> protocol_masks{};
};

inline uint8_t audit_symbol(const Instance& instance, const ProgramTable& table,
                            uint8_t allele, int index) {
    const auto pattern = audit_pattern(index);
    if (instance.family == Family::Tree) return table.audit[allele][pattern.step];
    return protocol_emit(table.protocol_states[allele][pattern.step] ^ instance.protocol_masks[index]);
}

inline unsigned protocol_overlap(const Instance& instance, const ProgramTable& table,
                                 const Genome& ref, const Genome& dec) {
    unsigned overlaps = 0;
    for (int leaf = 0; leaf < modules; ++leaf) {
        std::bitset<alphabet> used;
        for (int step = 0; step < probes; ++step) {
            used.set(table.protocol_states[ref[leaf]][step]);
            used.set(table.protocol_states[dec[leaf]][step]);
        }
        for (int step = 0; step < probes; ++step) {
            const auto state = table.protocol_states[ref[leaf]][step] ^
                instance.protocol_masks[step * modules + leaf];
            overlaps += used.test(state);
            used.set(state);
        }
    }
    return overlaps;
}

inline Instance generate(Family family, uint64_t target_seed, uint64_t train_shuffle,
                         uint64_t audit_shuffle, bool shuffled) {
    Instance instance{};
    instance.family = family;
    instance.shuffled = shuffled;
    Rng target{target_seed}, train{train_shuffle}, audit{audit_shuffle};
    const ProgramTable table(family);
    instance.lures = random_genome(target);

    Genome ref{}, dec{};
    for (int leaf = 0; leaf < modules; ++leaf) {
        while (true) {
            const uint8_t r = static_cast<uint8_t>(target.index(alphabet));
            const uint8_t d = static_cast<uint8_t>(target.index(alphabet));
            if (pop(r ^ instance.lures[leaf]) < 4) continue;
            if (pop(d ^ instance.lures[leaf]) < 4) continue;
            if (pop(r ^ d) < 4) continue;
            ref[leaf] = r;
            dec[leaf] = d;
            break;
        }
        if (!shuffled) {
            instance.scored_true[leaf] = table.signatures[ref[leaf]];
            instance.scored_dec[leaf] = table.signatures[dec[leaf]];
            continue;
        }
        for (int step = 0; step < probes; ++step) {
            Palette lt = expected_palette(chip(family, ref[leaf], step), {leaf, step, 0, 0});
            shuffle(lt, train);
            put_symbol(instance.scored_true[leaf], step, lt[0]);

            Palette ld = expected_palette(chip(family, dec[leaf], step), {leaf, step, 0, 0});
            shuffle(ld, train);
            put_symbol(instance.scored_dec[leaf], step, ld[0]);
        }
    }
    for (int p = 0; p < pairs; ++p) {
        instance.bus_true[p] = couple_signatures(family, instance.scored_true[2 * p], instance.scored_true[2 * p + 1]);
        instance.bus_dec[p] = couple_signatures(family, instance.scored_dec[2 * p], instance.scored_dec[2 * p + 1]);
    }
    if (family == Family::Protocol) {
        for (int leaf = 0; leaf < modules; ++leaf) {
            std::bitset<alphabet> used;
            for (int step = 0; step < probes; ++step) {
                used.set(table.protocol_states[ref[leaf]][step]);
                used.set(table.protocol_states[dec[leaf]][step]);
            }
            for (int step = 0; step < probes; ++step) {
                auto state = target.index(alphabet);
                while (used.test(state)) state = target.index(alphabet);
                used.set(state);
                instance.protocol_masks[step * modules + leaf] =
                    state ^ table.protocol_states[ref[leaf]][step];
            }
        }
        if (protocol_overlap(instance, table, ref, dec) != 0)
            throw std::runtime_error("protocol audit/scoring state overlap or duplicate");
    }
    for (int stratum = 0; stratum < audit_strata; ++stratum) {
        const auto pattern = audit_pattern(stratum);
        auto labels = expected_palette(audit_symbol(instance, table, ref[pattern.leaf], stratum), pattern);
        if (shuffled) shuffle(labels, audit);
        instance.audit[stratum] = labels;
    }
    return instance;
}

inline void save_instance(const Instance& instance, const std::string& path) {
    std::ofstream out(path, std::ios::binary);
    out.write("GLW6", 4);
    out.put(static_cast<char>(instance.family));
    out.put(static_cast<char>(instance.shuffled));
    out.write(reinterpret_cast<const char*>(instance.lures.data()), modules);
    auto write_sigs = [&](const auto& arr) {
        for (const auto& code : arr) {
            for (uint32_t plane : code) {
                for (unsigned byte = 0; byte < 4; ++byte) out.put(static_cast<char>(plane >> (8 * byte)));
            }
        }
    };
    write_sigs(instance.scored_true);
    write_sigs(instance.scored_dec);
    write_sigs(instance.bus_true);
    write_sigs(instance.bus_dec);
    for (const auto& labels : instance.audit) {
        out.write(reinterpret_cast<const char*>(labels.data()), labels.size());
    }
    for (auto mask : instance.protocol_masks) out.put(static_cast<char>(mask));
    if (!out) throw std::runtime_error("fixture write failed");
}

inline Instance load_instance(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    auto byte = [&]() -> uint8_t {
        const int c = in.get();
        if (c == EOF) throw std::runtime_error("short fixture");
        return static_cast<uint8_t>(c);
    };
    if (byte() != 71 || byte() != 76 || byte() != 87 || byte() != 54)
        throw std::runtime_error("fixture magic");
    Instance instance{};
    const auto family = byte(), shuffled = byte();
    if (family > 1 || shuffled > 1) throw std::runtime_error("fixture tag");
    instance.family = static_cast<Family>(family);
    instance.shuffled = shuffled;
    for (auto& lure : instance.lures) lure = byte();
    auto read_sigs = [&](auto& arr) {
        for (auto& code : arr) {
            for (auto& plane : code) {
                for (unsigned b = 0; b < 4; ++b) plane |= uint32_t(byte()) << (8 * b);
            }
        }
    };
    read_sigs(instance.scored_true);
    read_sigs(instance.scored_dec);
    read_sigs(instance.bus_true);
    read_sigs(instance.bus_dec);
    for (auto& labels : instance.audit) {
        for (auto& value : labels) {
            value = byte();
            if (value > 7) throw std::runtime_error("fixture label");
        }
    }
    for (auto& mask : instance.protocol_masks) mask = byte();
    if (in.peek() != EOF) throw std::runtime_error("trailing fixture bytes");
    return instance;
}

inline uint32_t difference(const Signature& a, const Signature& b) {
    return (a[0] ^ b[0]) | (a[1] ^ b[1]) | (a[2] ^ b[2]);
}

inline int prefix_steps(uint32_t delta) {
    return delta ? __builtin_ctz(delta) + 1 : probes;
}

struct Work {
    std::array<uint64_t, probes + 1> histogram{};
    uint64_t total{};
    uint64_t warp_max_sum{};
    unsigned fill{};
    int warp_max{};

    void add(int count) {
        total += count;
        ++histogram[count];
        warp_max = std::max(warp_max, count);
        if (++fill == 32) {
            warp_max_sum += warp_max;
            fill = 0;
            warp_max = 0;
        }
    }
};

inline int pair_hierarchy(uint8_t pair_mask, Family family) {
    if (family == Family::Protocol) {
        const unsigned consecutive = __builtin_ctz(static_cast<unsigned>(~uint32_t(pair_mask)));
        return consecutive >= 2 ? static_cast<int>(consecutive - 1) : 0;
    }
    int count = 0;
    for (unsigned span = 2; span <= pairs; span *= 2) {
        for (unsigned start = 0; start < pairs; start += span) {
            const unsigned mask = ((1U << span) - 1) << start;
            count += (pair_mask & mask) == mask;
        }
    }
    return count;
}

inline uint8_t rotate_symbol(uint8_t v) {
    return static_cast<uint8_t>(((v << 1) | (v >> 2)) & 7);
}

inline uint8_t run_composition(Family family, std::array<uint8_t, modules> values) {
    if (family == Family::Protocol) {
        uint8_t state = 0;
        for (const auto transition : values) {
            state = rotate_symbol(state) ^ transition;
            if (state & 4) state ^= 0b011;
        }
        return state;
    }
    for (int span = 1; span < modules; span *= 2) {
        for (int start = 0; start < modules; start += 2 * span) {
            const auto a = values[start], b = values[start + span];
            values[start] = field_product(a, b) ^ rotate_symbol(a) ^ b;
        }
    }
    return values[0];
}

class Verifier {
    const Instance& instance_;
    const ProgramTable table_;
    unsigned count_{};
    unsigned cap_{};
    Work work_{};

public:
    explicit Verifier(const Instance& instance, unsigned cap = max_budget)
        : instance_(instance), table_(instance.family), cap_(cap) {}

    int score(const Genome& genome) {
        if (count_ >= cap_) throw std::runtime_error("over budget");
        ++count_;
        unsigned true_mask = 0;
        unsigned dec_mask = 0;
        int points = 0;
        for (int leaf = 0; leaf < modules; ++leaf) {
            const Signature& sig = table_.signatures[genome[leaf]];
            const uint32_t dt = difference(sig, instance_.scored_true[leaf]);
            work_.add(prefix_steps(dt));
            if (dt == 0) {
                true_mask |= 1U << leaf;
                points += pts_true_base;
            } else {
                const uint32_t dd = difference(sig, instance_.scored_dec[leaf]);
                if (dd == 0) {
                    dec_mask |= 1U << leaf;
                    points += pts_dec_base;
                } else {
                    points += width - pop(genome[leaf] ^ instance_.lures[leaf]);
                }
            }
        }
        uint8_t true_pairs = 0;
        uint8_t dec_pairs = 0;
        for (int p = 0; p < pairs; ++p) {
            const bool t0 = (true_mask >> (2 * p)) & 1U;
            const bool t1 = (true_mask >> (2 * p + 1)) & 1U;
            const bool d0 = (dec_mask >> (2 * p)) & 1U;
            const bool d1 = (dec_mask >> (2 * p + 1)) & 1U;
            const Signature bus = couple_signatures(instance_.family,
                table_.signatures[genome[2 * p]], table_.signatures[genome[2 * p + 1]]);
            if (t0 && t1 && difference(bus, instance_.bus_true[p]) == 0) {
                true_pairs |= static_cast<uint8_t>(1U << p);
                points += pts_true_pair_bonus;
            } else if (d0 && d1 && difference(bus, instance_.bus_dec[p]) == 0) {
                dec_pairs |= static_cast<uint8_t>(1U << p);
                points += pts_dec_pair_bonus;
            } else if ((t0 && d1) || (d0 && t1)) {
                points -= pts_clash_penalty;
            }
        }
        points += pts_true_hier_unit * pair_hierarchy(true_pairs, instance_.family);
        const int dec_unit = instance_.family == Family::Tree ? pts_dec_hier_tree_unit : pts_dec_hier_proto_unit;
        points += dec_unit * pair_hierarchy(dec_pairs, instance_.family);
        return points;
    }

    int audit(const Genome& genome, bool injected_oracle = false) const {
        int correct = 0;
        for (int i = 0; i < audit_strata; ++i) {
            const auto pattern = audit_pattern(i);
            const auto p = injected_oracle ? instance_.audit[i] :
                expected_palette(audit_symbol(instance_, table_, genome[pattern.leaf], i), pattern);
            for (unsigned t = 0; t < p.size(); ++t) correct += p[t] == instance_.audit[i][t];
        }
        return correct;
    }

    int composite_audit(const Genome& genome) const {
        int correct = 0;
        for (int context = 0; context < probes; ++context) {
            for (int palette = 0; palette < 8; ++palette) {
                std::array<uint8_t, modules> candidate{}, reference{};
                for (int leaf = 0; leaf < modules; ++leaf) {
                    const int i = context * modules + leaf;
                    const auto pattern = audit_pattern(i);
                    candidate[leaf] = audit_symbol(instance_, table_, genome[leaf], i) ^
                        field_product(pattern.x, pattern.y) ^ palette;
                    reference[leaf] = instance_.audit[i][palette];
                }
                correct += run_composition(instance_.family, candidate) ==
                           run_composition(instance_.family, reference);
            }
        }
        return correct;
    }

    unsigned count() const { return count_; }
    const Work& work() const { return work_; }
};
