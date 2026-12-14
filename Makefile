# OpenBOF3 top-level front door (delegates to CMakePresets.json)

PRESET ?= linux-debug
JOBS   ?= $(shell nproc 2>/dev/null || echo 4)
CHECK  ?= 0

HEADLESS_ENV := env -u DISPLAY -u WAYLAND_DISPLAY \
	SDL_AUDIO_DRIVER=dummy \
	SDL_AUDIODRIVER=dummy \
	SDL_VIDEODRIVER=dummy \
	PULSE_SERVER=/dev/null \
	PIPEWIRE_REMOTE=/dev/null \
	WINEDLLOVERRIDES="winepulse.drv=d;winealsa.drv=d;wineoss.drv=d;mscoree,mshtml="

.PHONY: help configure build test hygiene format lint asan tsan check clean distclean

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

test: build ## Run CTest for the selected CMake preset (headless audio/display isolated)
	$(HEADLESS_ENV) ctest --preset $(PRESET)

hygiene: ## Run static layer-hygiene verification (fast, no build)
	cmake -DROOT=$(CURDIR) -P $(CURDIR)/cmake/CheckLayerHygiene.cmake

format: ## Format C/C++, Markdown/TOML/JSON, and Python (set CHECK=1 to verify without modifying)
	python3 $(CURDIR)/tools/format.py $(if $(filter 1 true yes,$(CHECK)),--check,)

lint: configure hygiene ## Run layer hygiene, ruff check, and clang-tidy over all OpenBOF3 TUs
	python3 $(CURDIR)/tools/lint.py --build-dir build/$(PRESET) -j $(JOBS)

asan: ## Configure, build, and test with ASan + UBSan (headless isolated)
	cmake --preset linux-asan
	cmake --build --preset linux-asan -j $(JOBS)
	$(HEADLESS_ENV) ctest --preset linux-asan

tsan: ## Configure, build, and test concurrency suite with TSan (headless isolated)
	cmake --preset linux-tsan
	cmake --build --preset linux-tsan -j $(JOBS) --target engine_core_types_strings_test engine_core_jobs_test engine_core_vfs_assets_test engine_sim_events_scheduler_test engine_client_audio_test
	$(HEADLESS_ENV) ctest --preset linux-tsan

check: ## Run format check, lint, and full test suite for PRESET
	$(MAKE) format CHECK=1
	$(MAKE) lint PRESET=$(PRESET) JOBS=$(JOBS)
	$(MAKE) test PRESET=$(PRESET) JOBS=$(JOBS)

clean: ## Remove build directory for the selected PRESET
	rm -rf build/$(PRESET)

distclean: ## Remove all build directories
	rm -rf build
