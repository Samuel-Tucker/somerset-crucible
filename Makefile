CXX ?= c++
CXXFLAGS ?= -O3 -std=c++17 -Wall -Wextra -Wpedantic
PYTHON ?= python3

BUILD_DIR := build
BIN := $(BUILD_DIR)/somerset_colony

.PHONY: all build test sol-locks clean
all: build

$(BUILD_DIR)/.ready:
	mkdir -p $(BUILD_DIR)
	touch $@

$(BIN): colony/colony_cli.cpp colony/gc_c2_tile_layout.hpp colony/colony_core.hpp | $(BUILD_DIR)/.ready
	$(CXX) $(CXXFLAGS) -Icolony -o $@ $<

$(BUILD_DIR)/goldilocks: experiments/goldilocks/main_v2.cpp experiments/goldilocks/goldilocks_v2.hpp experiments/goldilocks/search_v2.hpp | $(BUILD_DIR)/.ready
	$(CXX) $(CXXFLAGS) -o $@ $<

$(BUILD_DIR)/diffusion: experiments/sidetrack/diffusion.cpp | $(BUILD_DIR)/.ready
	$(CXX) $(CXXFLAGS) -std=c++20 -o $@ $<

$(BUILD_DIR)/sidetrack: experiments/sidetrack/search.cpp | $(BUILD_DIR)/.ready
	$(CXX) $(CXXFLAGS) -std=c++20 -o $@ $<

$(BUILD_DIR)/s5_directed: silicon/s5/directed.cpp $(wildcard silicon/s5/*.hpp silicon/s5/frozen/*.h) | $(BUILD_DIR)/.ready
	$(CXX) $(CXXFLAGS) -o $@ $<

$(BUILD_DIR)/cv2_ref: silicon/crucible_v2/frozen/bdvp8_cpu_ref.cpp $(wildcard silicon/crucible_v2/frozen/*.h) | $(BUILD_DIR)/.ready
	$(CXX) $(CXXFLAGS) -o $@ $<

build: $(BIN)

test: $(BIN) $(BUILD_DIR)/goldilocks $(BUILD_DIR)/diffusion $(BUILD_DIR)/sidetrack $(BUILD_DIR)/s5_directed $(BUILD_DIR)/cv2_ref
	$(PYTHON) -B scripts/check_manifest.py
	$(BUILD_DIR)/cv2_ref selftest
	$(BUILD_DIR)/s5_directed
	$(PYTHON) -B scripts/run_all_tests.py --root . --binary $(BIN)
	$(PYTHON) -B scripts/replay_native.py

sol-locks:
	$(PYTHON) -B -c "import json; from sol_locks import run_sol_locks_suite; print(json.dumps(run_sol_locks_suite('.'), indent=2))"

clean:
	rm -rf $(BUILD_DIR)
