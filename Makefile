# OpenBOF build, run, test, and check targets driven by CMakePresets.json.

SHELL := bash
.SHELLFLAGS := -eu -o pipefail -c
.DEFAULT_GOAL := help

PRESET ?= linux-debug
RELEASE_PRESET ?= linux-release
GAME_PRESET ?= linux-sdl-gpu
BUILD_DIR := build/$(PRESET)
GAME_BUILD_DIR := build/$(GAME_PRESET)
CMAKE_ARGS ?=
JOBS ?= $(shell nproc 2>/dev/null || echo 4)
CHECK ?= 0
DISC ?=
BOF3_DISC ?=
ARGS ?=

# Explicit disc path/folder or URL only (no auto-detection or hardcoded defaults; preserves spaces).
RESOLVED_DISC := $(shell \
	raw="$(or $(DISC),$(BOF3_DISC))"; \
	if [ -n "$$raw" ]; then \
		if [[ "$$raw" == *://* ]]; then \
			printf '%s\n' "$$raw"; \
		else \
			realpath -m -- "$$raw"; \
		fi; \
	fi)

HEADLESS_ENV := env -u DISPLAY -u WAYLAND_DISPLAY \
	$(if $(RESOLVED_DISC),,-u BOF3_DISC) \
	SDL_AUDIO_DRIVER=dummy \
	SDL_AUDIODRIVER=dummy \
	SDL_VIDEODRIVER=dummy \
	PULSE_SERVER=/dev/null \
	PIPEWIRE_REMOTE=/dev/null \
	WINEDLLOVERRIDES="winepulse.drv=d;winealsa.drv=d;wineoss.drv=d;mscoree,mshtml=" \
	$(if $(RESOLVED_DISC),BOF3_DISC="$(RESOLVED_DISC)")

.PHONY: help presets configure build release game run test asan tsan hygiene format lint check clean distclean

##@ Start
help: ## Show available targets and variables.
	@echo "OpenBOF: C++23 EnTT engine and BOF3 reimplementation (CMake presets)"
	@awk 'BEGIN{FS=":.*## "} /^##@/{printf "\n%s\n", substr($$0,5)} /^[a-z0-9-]+:.*## /{printf "  %-12s %s\n", $$1, $$2}' $(MAKEFILE_LIST)
	@echo
	@echo "Presets:   linux-debug (default) | linux-release | linux-sdl-gpu | linux-asan | linux-tsan | linux-static-game"
	@echo "Layout:    build/<preset>/bin/ (executables), build/<preset>/lib/ (libraries), build/<preset>/captures/"
	@echo "Variables: PRESET=$(PRESET), RELEASE_PRESET=$(RELEASE_PRESET), GAME_PRESET=$(GAME_PRESET), JOBS=$(JOBS), CHECK=$(CHECK), CMAKE_ARGS=..., ARGS=..."
	@echo "Disc:      DISC=\"<local path/folder or URL>\" (or BOF3_DISC=...); required for 'run', optional for 'test'"

presets: ## List all CMake presets.
	@cmake --list-presets
	@echo
	@echo "Default PRESET=$(PRESET), GAME_PRESET=$(GAME_PRESET)."

##@ Build
build/%/build.ninja:
	cmake --preset $* $(CMAKE_ARGS)

configure: ## Configure the selected CMake preset.
	cmake --preset $(PRESET) $(CMAKE_ARGS)

build: $(BUILD_DIR)/build.ninja ## Build PRESET into build/<preset>/{bin,lib}.
	cmake --build --preset $(PRESET) -j $(JOBS)

release: ## Build RELEASE_PRESET into build/<release preset>/{bin,lib}.
	$(MAKE) build PRESET=$(RELEASE_PRESET)

game: $(GAME_BUILD_DIR)/build.ninja ## Build the playable SDL_GPU client in build/<game preset>/bin/openbof.
	cmake --build --preset $(GAME_PRESET) --target openbof3_client -j $(JOBS)
	@echo "Built ./$(GAME_BUILD_DIR)/bin/openbof — run 'make run DISC=\"<local path/folder or URL>\"'"

##@ Run and test
run: ## Run the playable client (requires DISC=<path|folder|url> or BOF3_DISC=...; ARGS=...).
	@if [ -z "$(RESOLVED_DISC)" ]; then \
		echo "Error: DISC (or BOF3_DISC) is required." >&2; \
		echo "Usage: make run DISC=\"<local path/folder or URL>\" [ARGS=\"...\"]" >&2; \
		exit 1; \
	fi
	@$(MAKE) --no-print-directory game GAME_PRESET="$(GAME_PRESET)" JOBS="$(JOBS)"
	BOF3_DISC="$(RESOLVED_DISC)" ./$(GAME_BUILD_DIR)/bin/openbof --source "$(RESOLVED_DISC)" $(ARGS)

test: build ## Run CTest for PRESET (headless isolated; passes DISC/BOF3_DISC when set).
	$(HEADLESS_ENV) ctest --preset $(PRESET)

asan: build/linux-asan/build.ninja ## Configure, build, and test with ASan + UBSan (headless isolated).
	cmake --build --preset linux-asan -j $(JOBS)
	$(HEADLESS_ENV) ctest --preset linux-asan

tsan: build/linux-tsan/build.ninja ## Configure, build, and test concurrency suite with TSan (headless isolated).
	cmake --build --preset linux-tsan -j $(JOBS) --target engine_core_tests engine_sim_tests engine_client_audio_test
	$(HEADLESS_ENV) ctest --preset linux-tsan

##@ Check
hygiene: ## Run static layer-hygiene verification (fast, no build).
	cmake -DROOT=$(CURDIR) -P $(CURDIR)/cmake/CheckLayerHygiene.cmake

format: ## Format C/C++, Markdown/TOML/JSON, and Python; CHECK=1 only verifies.
	python3 $(CURDIR)/tools/format.py $(if $(filter 1 true yes,$(CHECK)),--check,)

lint: $(BUILD_DIR)/build.ninja hygiene ## Run layer hygiene, ast-grep, docs links, ruff, and clang-tidy.
	python3 $(CURDIR)/tools/lint.py --build-dir $(BUILD_DIR) -j $(JOBS)

check: ## Run format check, lint, and full test suite for PRESET.
	$(MAKE) format CHECK=1
	$(MAKE) lint PRESET=$(PRESET) JOBS=$(JOBS)
	$(MAKE) test PRESET=$(PRESET) JOBS=$(JOBS)

##@ Housekeeping
clean: ## Remove build directory for PRESET.
	rm -rf $(BUILD_DIR)

distclean: ## Remove all build directories.
	rm -rf build
