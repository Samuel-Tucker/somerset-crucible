#include "goldilocks_v2.hpp"
#include "search_v2.hpp"
#include <chrono>
#include <iomanip>
#include <iostream>
#include <csignal>
#include <sys/time.h>

Family family_arg(const std::string& name) {
    if (name == "tree") return Family::Tree;
    if (name == "protocol") return Family::Protocol;
    throw std::runtime_error("unknown family");
}

void require(bool condition, const char* description) {
    if (!condition) throw std::runtime_error(description);
}

void self_test() {
    for (auto family : {Family::Tree, Family::Protocol}) {
        const ProgramTable table(family);
        for (int a = 0; a < alphabet; ++a) {
            for (int b = 0; b < alphabet; ++b) {
                int i = 0;
                while (i < probes &&
                       label(family, a, i, 3, 7, 5) == label(family, b, i, 3, 7, 5)) ++i;
                const auto delta = difference(table.signatures[a], table.signatures[b]);
                require((delta == 0) == (a == b), "scored injectivity");
                require(prefix_steps(delta) == std::min(i + 1, probes), "branch trace parity");
                if (family == Family::Tree)
                    require((table.audit[a] == table.audit[b]) == (a == b), "tree audit injectivity");
            }
        }
        // Verify shared-bus parity combiner determinism and sensitivity
        for (int a = 0; a < 16; ++a) {
            for (int b = 0; b < 16; ++b) {
                const auto c1 = couple_signatures(family, table.signatures[a], table.signatures[b]);
                const auto c2 = couple_signatures(family, table.signatures[a], table.signatures[(b + 1) & 255]);
                require(difference(c1, c2) != 0, "shared-bus sensitivity");
            }
        }
        // Verify pair_hierarchy reference parity over all 256 8-bit masks
        for (int mask = 0; mask <= 0xff; ++mask) {
            int expected = 0;
            if (family == Family::Tree) {
                for (int lo = 0; lo < pairs; ++lo) {
                    for (int size : {2, 4, 8}) {
                        if (lo % size || lo + size > pairs) continue;
                        bool complete = true;
                        for (int j = lo; j < lo + size; ++j) complete &= bool(mask & (1 << j));
                        expected += complete;
                    }
                }
            } else {
                for (int size = 2; size <= pairs; ++size) {
                    expected += (mask % (1 << size)) == (1 << size) - 1;
                }
            }
            require(pair_hierarchy(static_cast<uint8_t>(mask), family) == expected, "pair hierarchy parity");
        }
        require(pair_hierarchy(0xff, family) == pairs - 1, "maximum pair hierarchy");

        for (uint64_t seed = 1; seed <= 3; ++seed) {
            const Instance instance = generate(family, seed, 0, 0, false);
            Verifier verifier(instance, 100000);
            // Diagnostic witness & deceptive-trap reconstruction (self-test only)
            Genome ref_eff{}, dec_eff{};
            for (int i = 0; i < modules; ++i) {
                int hit_t = 0, hit_d = 0;
                for (int a = 0; a < alphabet; ++a) {
                    if (table.signatures[a] == instance.scored_true[i]) {
                        ref_eff[i] = static_cast<uint8_t>(a);
                        ++hit_t;
                    }
                    if (table.signatures[a] == instance.scored_dec[i]) {
                        dec_eff[i] = static_cast<uint8_t>(a);
                        ++hit_d;
                    }
                }
                require(hit_t == 1 && hit_d == 1 && pop(ref_eff[i] ^ dec_eff[i]) >= 4, "fixture separation");
            }
            if (family == Family::Protocol) {
                require(protocol_overlap(instance, table, ref_eff, dec_eff) == 0, "protocol state disjointness");
                for (int leaf = 0; leaf < modules; ++leaf) {
                    std::array<uint32_t, alphabet> signatures{};
                    for (int allele = 0; allele < alphabet; ++allele) {
                        for (int step = 0; step < probes; ++step) {
                            const auto symbol = audit_symbol(instance, table, allele, step * modules + leaf);
                            signatures[allele] |= (symbol & 1U) << step;
                        }
                    }
                    std::sort(signatures.begin(), signatures.end());
                    require(std::adjacent_find(signatures.begin(), signatures.end()) == signatures.end(),
                            "protocol audit injectivity");
                }
            }
            const Genome witness = ref_eff;
            const Genome dec_genome = dec_eff;
            for (int i = 0; i < modules; ++i) {
                require(pop(witness[i] ^ instance.lures[i]) >= 4, "witness lure distance");
                require(pop(dec_genome[i] ^ instance.lures[i]) >= 4, "dec lure distance");
                require(pop(witness[i] ^ dec_genome[i]) >= 4, "witness dec distance");
            }
            require(verifier.score(witness) == full, "witness score");
            require(verifier.audit(witness) == audit_strata * 8, "witness audit");
            require(verifier.composite_audit(witness) == probes * 8, "composition witness audit");

            // Strict 1-bit Hamming lure trap
            require(verifier.score(instance.lures) == modules * width, "lure score");
            for (int pos = 0; pos < modules * width; ++pos) {
                auto nb = instance.lures;
                nb[pos / width] ^= static_cast<uint8_t>(1U << (pos % width));
                require(verifier.score(nb) == modules * width - 1, "lure strict 1-bit trap");
            }

            // Strict 1-module deceptive epistasis trap across ALL 4,080 single-module neighbours
            const int expected_dec = family == Family::Tree ? 382 : 375;
            const int dec_score = verifier.score(dec_genome);
            require(dec_score == expected_dec, "deceptive trap score");
            for (int locus = 0; locus < modules; ++locus) {
                for (int a = 0; a < alphabet; ++a) {
                    if (a == dec_genome[locus]) continue;
                    Genome nb = dec_genome;
                    nb[locus] = static_cast<uint8_t>(a);
                    require(verifier.score(nb) < dec_score, "deceptive trap strict 1-module local optimum");
                }
            }
            // Verify span-2 modular crossover escapes the deceptive trap on every single pair
            for (int p = 0; p < pairs; ++p) {
                Genome crossed = dec_genome;
                crossed[2 * p] = witness[2 * p];
                crossed[2 * p + 1] = witness[2 * p + 1];
                require(verifier.score(crossed) > dec_score, "span-2 crossover strictly escapes deceptive trap");
            }
        }
    }

    // GF(8) Walsh bent component check
    for (int output_mask = 1; output_mask < 8; ++output_mask) {
        for (int frequency = 0; frequency < 64; ++frequency) {
            int walsh = 0;
            for (int x = 0; x < 8; ++x) {
                for (int y = 0; y < 8; ++y) {
                    walsh += (pop(output_mask & field_product(x, y)) +
                              pop(frequency & (8 * x + y))) % 2 ? -1 : 1;
                }
            }
            require(std::abs(walsh) == 8, "Walsh bent component");
        }
    }
    std::cout << "PASS scored/audit injectivity, shared-bus sensitivity, pair hierarchy, 1-bit lure, 4080-nb strict 1-module epistasis trap, span-2 escape, Walsh\n";
}

Outcome dispatch(const std::string& arm, Verifier& verifier, Rng& rng, const Budget& budget, int setting) {
    auto score = [&](const Genome& candidate) { return verifier.score(candidate); };
    if (arm == "A") return colony(score, rng, budget);
    if (arm == "B1") return neural(score, rng, budget, false, setting);
    if (arm == "B2") return flat(score, rng, budget);
    if (arm == "B3") return neural(score, rng, budget, true, setting);
    if (arm == "B4") return module_sweep(score, rng, budget);
    if (arm == "C") return random_search(score, rng, budget);
    throw std::runtime_error("unknown arm");
}

void emit_result(const Instance& instance, const Verifier& verifier, const Outcome& outcome, double seconds, bool injected_oracle = false) {
    const auto& work = verifier.work();
    require(outcome.proposals == verifier.count() && work.fill == 0, "counting invariant");
    const int audited = verifier.audit(outcome.best.genome, injected_oracle);
    require(instance.shuffled || ((outcome.best.points == full) == (audited == 8 * audit_strata)),
            "exact audit contradiction");
    std::cout << std::setprecision(17)
              << "{\"queries\":" << verifier.count() << ",\"points\":" << outcome.best.points
              << ",\"first_exact\":" << outcome.first_exact << ",\"audit_correct\":" << audited
              << ",\"audit_trials\":" << 8 * audit_strata
              << ",\"composite_audit_correct\":" << verifier.composite_audit(outcome.best.genome)
              << ",\"composite_audit_trials\":" << 8 * probes << ",\"elapsed_seconds\":" << seconds
              << ",\"atp_granted\":" << outcome.atp_granted << ",\"atp_paid\":" << outcome.atp_paid
              << ",\"atp_balance\":" << outcome.atp_balance << ",\"meme_writes\":" << outcome.meme_writes
              << ",\"meme_calls\":" << outcome.meme_calls << ",\"meme_uptakes\":" << outcome.meme_uptakes
              << ",\"ppo_timed_fits\":" << outcome.ppo_timed_fits
              << ",\"ppo_last_fit_next_query\":" << outcome.ppo_last_fit_next_query
              << ",\"trace_sum\":" << work.total << ",\"warp_max_sum\":" << work.warp_max_sum
              << ",\"trace_histogram\":[";
    for (int i = 0; i <= probes; ++i) {
        if (i) std::cout << ',';
        std::cout << work.histogram[i];
    }
    std::cout << "]}\n";
}

void solve_eval(const Instance& instance, const std::string& arm, uint64_t seed, int queries, int setting, bool injected_oracle) {
    require(queries > 0 && queries <= max_budget && queries % 2 == 0, "query budget");
    Verifier verifier(instance, static_cast<unsigned>(queries));
    Rng rng{seed};
    Budget b{static_cast<unsigned>(queries), false, {}};
    const auto start = std::chrono::steady_clock::now();
    const Outcome outcome = dispatch(arm, verifier, rng, b, setting);
    const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    require(verifier.count() == static_cast<unsigned>(queries), "exact query count");
    emit_result(instance, verifier, outcome, seconds, injected_oracle);
}

void solve_time(const Instance& instance, const std::string& arm, uint64_t seed, double time_ms, int setting) {
    require(time_ms == 150.0, "registered hard wall-clock budget");
    constexpr unsigned timed_query_limit = 64U * 1024 * 1024;
    Verifier verifier(instance, timed_query_limit);
    Rng rng{seed};
    require(std::signal(SIGALRM, SIG_DFL) != SIG_ERR, "unavailable deadline signal");
    itimerval watchdog{};
    watchdog.it_value.tv_usec = 150000;
    require(setitimer(ITIMER_REAL, &watchdog, nullptr) == 0, "unavailable hard watchdog");
    const auto start = std::chrono::steady_clock::now();
    Budget b{timed_query_limit, true, start + std::chrono::milliseconds(148)};
    const Outcome outcome = dispatch(arm, verifier, rng, b, setting);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    watchdog = {};
    require(setitimer(ITIMER_REAL, &watchdog, nullptr) == 0, "watchdog disarm failed");
    if (elapsed < std::chrono::milliseconds(148)) {
        std::cerr << "timed search exited early after " << verifier.count()
                  << " queries; measured ns=" << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() << '\n';
    }
    require(elapsed >= std::chrono::milliseconds(148) && elapsed <= std::chrono::milliseconds(150),
            "timed search outside registered completion window");
    const auto seconds = std::chrono::duration<double>(elapsed).count();
    emit_result(instance, verifier, outcome, seconds);
}

int main(int argc, char* argv[]) {
    try {
        if (argc == 2 && std::string(argv[1]) == "self-test") {
            self_test();
        } else if (argc == 8 && std::string(argv[1]) == "generate") {
            const auto family = family_arg(argv[2]);
            const bool shuffled = std::string(argv[6]) == "shuffle";
            require(shuffled || std::string(argv[6]) == "true", "fixture mode");
            save_instance(generate(family, std::stoull(argv[3]), std::stoull(argv[4]),
                std::stoull(argv[5]), shuffled), argv[7]);
        } else if (argc == 7 && (std::string(argv[1]) == "solve" || std::string(argv[1]) == "solve-injected")) {
            const auto fixture = load_instance(argv[2]);
            const bool injected = std::string(argv[1]) == "solve-injected";
            require(!injected || fixture.shuffled, "oracle injection requires a shuffled fixture");
            solve_eval(fixture, argv[3], std::stoull(argv[4]), std::stoi(argv[5]), std::stoi(argv[6]), injected);
        } else if (argc == 7 && std::string(argv[1]) == "solve-time") {
            const auto fixture = load_instance(argv[2]);
            solve_time(fixture, argv[3], std::stoull(argv[4]), std::stod(argv[5]), std::stoi(argv[6]));
        } else {
            throw std::runtime_error("usage: self-test | generate FAMILY SEED TRAIN AUDIT MODE PATH | solve PATH ARM SEED QUERIES PPO_SETTING | solve-time PATH ARM SEED TIME_MS PPO_SETTING");
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
