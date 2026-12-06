#include <array>
#include <bit>
#include <cstdint>
#include <iostream>

// Public, fixed permutation for diffusion measurement. The constants are public.
constexpr std::array<unsigned, 16> s_box{12, 5, 6, 11, 9, 0, 10, 13, 3, 14, 15, 8, 4, 7, 1, 2};
constexpr std::array<unsigned, 4> constants{0x243f, 0x6a88, 0x85a3, 0x08d3};

unsigned transform(unsigned word, unsigned constant) {
    word ^= constant;
    unsigned substituted = 0;
    for (unsigned nibble = 0; nibble < 4; ++nibble) {
        substituted |= s_box[(word >> (4 * nibble)) & 15] << (4 * nibble);
    }
    unsigned output = 0;
    for (unsigned input = 0; input < 16; ++input) {
        unsigned target = (input % 4) * 4 + input / 4;
        output |= ((substituted >> input) & 1) << target;
    }
    return output;
}

int main() {
    constexpr unsigned words = 1 << 16;
    std::array<unsigned, words> values{};
    for (unsigned n = 0; n < words; ++n) values[n] = n;
    for (unsigned round = 0; round < constants.size(); ++round) {
        std::array<std::array<unsigned, 16>, 16> flips{};
        std::array<unsigned, 17> distances{};
        std::array<bool, words> seen{};
        for (auto& v : values) {
            v = transform(v, constants[round]);
            if (seen[v]) return 1;
            seen[v] = true;
        }
        for (unsigned input = 0; input < 16; ++input) {
            unsigned bit = 1 << input;
            for (unsigned x = 0; x < words; ++x) {
                if ((x & bit) != 0) continue;
                unsigned changed = values[x] ^ values[x ^ bit];
                ++distances[std::popcount(changed)];
                for (unsigned output = 0; output < 16; ++output) {
                    flips[input][output] += (changed >> output) & 1;
                }
            }
        }
        std::cout << "{\"round\":" << round + 1 << ",\"pairs_per_input_bit\":" << words / 2
                  << ",\"matrix\":[";
        for (unsigned input = 0; input < 16; ++input) {
            if (input) std::cout << ',';
            std::cout << '[';
            for (unsigned output = 0; output < 16; ++output) {
                if (output) std::cout << ',';
                std::cout << flips[input][output];
            }
            std::cout << ']';
        }
        std::cout << "],\"distance_histogram\":[";
        for (unsigned i = 0; i < distances.size(); ++i) {
            if (i) std::cout << ',';
            std::cout << distances[i];
        }
        std::cout << "]}\n";
    }
}
