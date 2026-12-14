# OpenBOF3 top-level front door (delegates to CMakePresets.json)

PRESET ?= linux-debug
JOBS   ?= $(shell nproc 2>/dev/null || echo 4)

.PHONY: help configure build test hygiene asan tsan check clean distclean

help: ## Show available targets and preset variables
	@echo "OpenBOF3 Build Front Door (PRESET=$(PRESET), JOBS=$(JOBS))"
	@echo ""
	@awk 'BEGIN {FS = ":.*## "} /^[a-zA-Z0-9_-]+:.*## / {printf "  %-12s %s\n", $$1, $$2}' $(MAKEFILE_LIST)
	@echo ""
	@echo "Presets: linux-debug | linux-release | linux-asan | linux-tsan | linux-static-game"

configure: ## Configure the selected CMake preset
	cmake --preset $(PRESET)

build: configure ## Build the selected CMake preset
	cmake --build --preset $(PRESET) -j $(JOBS)

test: build ## Run CTest for the selected CMake preset
	ctest --preset $(PRESET)

hygiene: ## Run static layer-hygiene verification (fast, no build)
	cmake -DROOT=$(CURDIR) -P $(CURDIR)/cmake/CheckLayerHygiene.cmake

asan: ## Configure, build, and test with ASan + UBSan
	cmake --preset linux-asan
	cmake --build --preset linux-asan -j $(JOBS)
	ctest --preset linux-asan

tsan: ## Configure, build, and test concurrency suite with TSan
	cmake --preset linux-tsan
	cmake --build --preset linux-tsan -j $(JOBS) --target engine_core_types_strings_test engine_core_jobs_test engine_core_vfs_assets_test engine_sim_events_scheduler_test
	ctest --preset linux-tsan

check: hygiene test ## Run layer hygiene and full test suite for PRESET

clean: ## Remove build directory for the selected PRESET
	rm -rf build/$(PRESET)

distclean: ## Remove all build directories
	rm -rf build
