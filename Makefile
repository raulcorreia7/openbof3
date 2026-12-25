# OpenBOF build, run, test, and check targets driven by CMakePresets.json.

SHELL := bash
.SHELLFLAGS := -eu -o pipefail -c
.DEFAULT_GOAL := help

PRESET ?= linux-dev
GAME_PRESET ?= linux-game
RELEASE_PRESET ?= linux-release
HEADLESS_PRESET ?= linux-headless
BUILD_DIR = build/$(PRESET)
GAME_BUILD_DIR = build/$(GAME_PRESET)
HEADLESS_BUILD_DIR = build/$(HEADLESS_PRESET)
BUNDLE_DIR ?= build/openbof-linux
CMAKE_ARGS ?=
ifeq ($(origin JOBS),undefined)
_HOST_CPUS := $(shell nproc 2>/dev/null || sysctl -n hw.logicalcpu 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
JOBS := $(if $(BOF3_MAX_JOBS),$(shell [ "$(BOF3_MAX_JOBS)" -lt "$(_HOST_CPUS)" ] 2>/dev/null && echo "$(BOF3_MAX_JOBS)" || echo "$(_HOST_CPUS)"),$(_HOST_CPUS))
endif
LOAD_LIMIT ?= $(or $(BOF3_LOAD_LIMIT),$(JOBS))
# Nested CMake builds inherit the requested parallelism as well.
export CMAKE_BUILD_PARALLEL_LEVEL ?= $(JOBS)
CHECK ?= 0
CHANGED ?= 0
DIFF_BASE ?= origin/main
TIDY_JOBS ?=
DISC ?=
BOF3_DISC ?=
ARGS ?=
SEED ?= 1
TRIALS ?= 5000
DOMAIN ?=
ARCHIVE ?=
READERS ?= 1
export SEED TRIALS DOMAIN ARCHIVE READERS
SANITIZER_ENV := ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:exitcode=91 LSAN_OPTIONS=exitcode=92 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1

# Pass paths as data. Quotes, spaces and shell metacharacters must survive Make.
export OPENBOF_DISC := $(or $(value DISC),$(value BOF3_DISC))
DISC_PATH = "$$(python3 -B games/bof3/tools/disc_source.py "$$OPENBOF_DISC")"

HEADLESS_ENV := env -u DISPLAY -u WAYLAND_DISPLAY \
	$(if $(OPENBOF_DISC),,-u BOF3_DISC) \
	SDL_AUDIO_DRIVER=dummy \
	SDL_AUDIODRIVER=dummy \
	SDL_VIDEODRIVER=dummy \
	PULSE_SERVER=/dev/null \
	PIPEWIRE_REMOTE=/dev/null \
	WINEDLLOVERRIDES="winepulse.drv=d;winealsa.drv=d;wineoss.drv=d;mscoree,mshtml=" \
	$(if $(OPENBOF_DISC),BOF3_DISC=$(DISC_PATH))

.PHONY: help doctor setup sync vendors dev build release game headless headers tests run run-dev run-headless test asan tsan fuzz bench test-rpi3 test-steamdeck sdk ffi ffi-sdk gameplay bundle extract field-pack new-mod new-game graph hygiene format lint check-fast check clean distclean FORCE

##@ Start
help: ## Show available targets and variables.
	@echo "OpenBOF: C++23 EnTT engine and BOF3 reimplementation (CMake presets)"
	@awk 'BEGIN{FS=":.*## "} /^##@/{printf "\n%s\n", substr($$0,5)} /^[a-z0-9-]+:.*## /{printf "  %-14s %s\n", $$1, $$2}' $(MAKEFILE_LIST)
	@echo
	@echo "Presets:   linux-game | linux-sdk | linux-dev | linux-debug | linux-headless | linux-release | linux-asan | linux-tsan"
	@echo "Layout:    build/<preset>/{bin,lib,tests,captures}"
	@echo "Variables: PRESET=$(PRESET), RELEASE_PRESET=$(RELEASE_PRESET), HEADLESS_PRESET=$(HEADLESS_PRESET), GAME_PRESET=$(GAME_PRESET), JOBS=$(JOBS), CHECK=$(CHECK), CMAKE_ARGS=..., ARGS=..."
	@echo "Disc:      DISC=\"<USA disc or folder>\" (or BOF3_DISC=...); required for 'run', optional for 'test'"

doctor: ## Check the selected build and optional WASM toolchain without installing packages.
	@bash tools/setup.sh doctor "$(PRESET)" $(CMAKE_ARGS)

setup: ## Install build dependencies (Arch, Debian, Fedora, macOS) or print Windows guidance.
	@bash tools/setup.sh setup "$(PRESET)" $(CMAKE_ARGS)

sync: ## Update submodules and verify vendored source checksums and license notices.
	git submodule update --init --recursive
	python3 -B tools/check_vendor.py --root . $(if $(VENDOR_ARCHIVES),--archives "$(VENDOR_ARCHIVES)")

vendors: ## Verify local source checksums and distribution notices.
	python3 -B tools/check_vendor.py --root . $(if $(VENDOR_ARCHIVES),--archives "$(VENDOR_ARCHIVES)")

##@ Build
build/%/build.ninja: CMakePresets.json $(if $(strip $(CMAKE_ARGS)),FORCE)
	cmake --preset $* $(CMAKE_ARGS)
	@touch $@

FORCE:

dev: build/linux-dev/build.ninja ## Configure and build the fast linux-dev preset.
	cmake --build --preset linux-dev -j $(JOBS) -- -l $(LOAD_LIMIT)

build: $(BUILD_DIR)/build.ninja ## Build the playable game client, module, and importer for PRESET.
	cmake --build --preset $(PRESET) --target openbof_client bof3_game bof3_importer -j $(JOBS) -- -l $(LOAD_LIMIT)

release: ## Build RELEASE_PRESET into build/<release preset>/{bin,lib}.
	$(MAKE) build PRESET=$(RELEASE_PRESET)

game: ## Build the optimized native game client, module, and importer (GAME_PRESET).
	$(MAKE) build PRESET=$(GAME_PRESET)

headless: $(HEADLESS_BUILD_DIR)/build.ninja ## Build the standalone headless simulation host and modules (HEADLESS_PRESET).
	cmake --build --preset $(HEADLESS_PRESET) --target openbof_headless bof3_game bof3_importer -j $(JOBS) -- -l $(LOAD_LIMIT)

headers: build/linux-debug/build.ninja ## Verify interface header sets using linux-debug.
	cmake --build --preset linux-debug --target all_verify_interface_header_sets -j $(JOBS) -- -l $(LOAD_LIMIT)

tests: $(BUILD_DIR)/build.ninja ## Build all targets and tests for PRESET.
	cmake --build --preset $(PRESET) -j $(JOBS) -- -l $(LOAD_LIMIT)

sdk: build/linux-sdk/build.ninja ## Install the headless runtime and C module SDK into build/sdk.
	cmake --build --preset linux-sdk --target openbof_headless -j $(JOBS) -- -l $(LOAD_LIMIT)
	cmake --install build/linux-sdk --component GameSDK --prefix "$(CURDIR)/build/sdk"

ffi: dev ## Build and test the coarse C11 openbof_ffi library.
	cmake --build --preset linux-dev --target openbof_ffi sdk_ffi_c_test -j $(JOBS) -- -l $(LOAD_LIMIT)
	$(HEADLESS_ENV) ctest --preset linux-dev -R '^sdk_ffi_c_test$$' --output-on-failure

ffi-sdk: dev ## Install the coarse C11 openbof_ffi SDK package into build/ffi-sdk.
	cmake --build --preset linux-dev --target openbof_ffi -j $(JOBS) -- -l $(LOAD_LIMIT)
	cmake --install build/linux-dev --component FFI --prefix "$(CURDIR)/build/ffi-sdk"

BENCH ?= 1

gameplay: ## Check, install, consume and benchmark the standalone rules library (set BENCH=0 to skip benchmark).
	cmake -S games/bof3 -B build/gameplay -G Ninja -DCMAKE_BUILD_TYPE=Release \
		-DOPENBOF_GAMEPLAY_BENCHMARK=$(if $(filter 0 false no,$(BENCH)),OFF,ON) -DBUILD_TESTING=ON \
		$(if $(shell command -v ccache 2>/dev/null),-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache,)
	cmake --build build/gameplay --target gameplay_check $(if $(filter 0 false no,$(BENCH)),,gameplay_bench) -j $(JOBS) -- -l $(LOAD_LIMIT)
	ctest --test-dir build/gameplay --output-on-failure -j $(JOBS) --test-load $(LOAD_LIMIT)
	cmake --install build/gameplay --component Gameplay --prefix "$(CURDIR)/build/gameplay/sdk"
	cmake -S games/bof3/tests/gameplay_consumer -B build/gameplay/consumer -G Ninja -DUSE_INSTALLED_GAMEPLAY=ON -DCMAKE_PREFIX_PATH="$(CURDIR)/build/gameplay/sdk" \
		$(if $(shell command -v ccache 2>/dev/null),-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache,)
	cmake --build build/gameplay/consumer -j $(JOBS) -- -l $(LOAD_LIMIT)
	ctest --test-dir build/gameplay/consumer --output-on-failure -j $(JOBS) --test-load $(LOAD_LIMIT)
	$(if $(filter 0 false no,$(BENCH)),,build/gameplay/gameplay_bench)

bundle: $(GAME_BUILD_DIR)/build.ninja ## Stage a private relocatable Linux build in a new BUNDLE_DIR.
	python3 -B tools/package_linux.py "$(GAME_BUILD_DIR)" "$(BUNDLE_DIR)" --game --jobs $(JOBS)

extract: ## Extract the USA CUE, CHD, or data track into build/disc/usa.
	@test -n "$$OPENBOF_DISC" || { echo 'Set DISC or BOF3_DISC to the USA CUE, CHD, folder or Track 1 BIN/IMG.' >&2; exit 1; }
	python3 -B games/bof3/tools/disc_source.py $(DISC_PATH) build/disc/usa

export FIELD_PACK_SOURCE := $(value FIELD_PACK)
export FIELD_PACK_DISC := $(or $(value DISC),build/disc/usa)
export FIELD_PACK_ID := $(or $(value PACK_ID),custom.field)
export FIELD_PACK_OUT := $(or $(value PACK_DIR),build/packs/field)
field-pack: ## Convert FIELD_PACK=<export.pk4 or folder> with the extracted DISC tree into PACK_DIR.
	@test -n "$$FIELD_PACK_SOURCE" || { echo 'Set FIELD_PACK to the exported PK4 or directory.' >&2; exit 1; }
	python3 -B games/bof3/tools/field_pack.py "$$FIELD_PACK_SOURCE" --disc "$$FIELD_PACK_DISC" --out "$$FIELD_PACK_OUT" --id "$$FIELD_PACK_ID"

new-mod: ## Scaffold a strict Luau mod pack (NAME=<slug>, optional OUT=<dir> AUTHOR=<name> FORCE=1).
	@test -n "$(NAME)" || { echo 'Usage: make new-mod NAME=<slug> [OUT=<dir>] [AUTHOR=<name>] [FORCE=1]' >&2; exit 1; }
	python3 tools/scaffold.py mod "$(NAME)" $(if $(OUT),--out "$(OUT)") $(if $(AUTHOR),--author "$(AUTHOR)") $(if $(filter 1 true yes,$(FORCE)),--force)

new-game: ## Scaffold a standalone GameModuleApi game (NAME=<slug>, optional OUT=<dir> FORCE=1).
	@test -n "$(NAME)" || { echo 'Usage: make new-game NAME=<slug> [OUT=<dir>] [FORCE=1]' >&2; exit 1; }
	python3 tools/scaffold.py game "$(NAME)" $(if $(OUT),--out "$(OUT)") $(if $(filter 1 true yes,$(FORCE)),--force)

##@ Run and test
run: build ## Launch the native game with DISC="<USA disc or folder>" or BOF3_DISC.
	@if [ -z "$$OPENBOF_DISC" ]; then \
		echo "Error: DISC (or BOF3_DISC) is required." >&2; \
		echo "Usage: make run DISC=\"<USA disc or folder>\" [ARGS=\"...\"]" >&2; \
		exit 1; \
	fi
	./$(BUILD_DIR)/bin/openbof --disc $(DISC_PATH) $(ARGS)

run-dev: dev ## Launch the native client in --dev-mode (pass DISC/BOF3_DISC).
	@if [ -z "$$OPENBOF_DISC" ]; then \
		echo "Error: DISC (or BOF3_DISC) is required." >&2; \
		echo "Usage: make run-dev DISC=\"<USA disc or folder>\" [ARGS=\"...\"]" >&2; \
		exit 1; \
	fi
	./build/linux-dev/bin/openbof --dev-mode --disc $(DISC_PATH) $(ARGS)

run-headless: headless ## Launch the headless simulation host (pass ARGS).
	./$(HEADLESS_BUILD_DIR)/bin/openbof_headless $(ARGS)

test: tests ## Run CTest for PRESET (headless isolated; passes DISC/BOF3_DISC when set).
	$(HEADLESS_ENV) SDL_VIDEO_DRIVER=offscreen SDL_VIDEODRIVER=offscreen ctest --preset $(PRESET) -j $(JOBS) --test-load $(LOAD_LIMIT) --output-on-failure

asan: build/linux-asan/build.ninja ## Run ASan, leak checks and UBSan on the C and C++ test suite.
	cmake --build --preset linux-asan -j $(JOBS) -- -l $(LOAD_LIMIT)
	$(HEADLESS_ENV) ctest --preset linux-asan -j $(JOBS) --test-load $(LOAD_LIMIT)

tsan: build/linux-tsan/build.ninja ## Configure, build, and test suite with TSan (headless isolated).
	cmake --build --preset linux-tsan -j $(JOBS) -- -l $(LOAD_LIMIT)
	$(HEADLESS_ENV) ctest --preset linux-tsan -j $(JOBS) --test-load $(LOAD_LIMIT)

fuzz: build/linux-asan/build.ninja ## Run reproducible property tests with optional DOMAIN, SEED and TRIALS.
	cmake --build --preset linux-asan --target property_tests -j $(JOBS) -- -l $(LOAD_LIMIT)
	$(HEADLESS_ENV) $(SANITIZER_ENV) build/linux-asan/tests/property_tests --trials "$$TRIALS" --seed "$$SEED" $${DOMAIN:+--domain "$$DOMAIN"}

bench: ## Measure release hot paths.
	cmake --preset linux-release -B build/bench -DENABLE_BENCHMARKS=ON
	cmake --build build/bench --target openbof_benchmarks -j $(JOBS) -- -l $(LOAD_LIMIT)
	$(HEADLESS_ENV) build/bench/benchmarks/openbof_benchmarks

GLIBC_MAX_VERSION ?= 2.41
RPI3_MAX_RSS_MIB ?= 256
STEAMDECK_MAX_RSS_MIB ?= 512

test-rpi3: build/linux-dev/build.ninja ## Verify 4-core RPI3 memory budget and core/client/headless tests.
	cmake --build --preset linux-dev -j 4 --target engine_client_alloc_tests engine_core_tests engine_client_tests openbof_headless
	$(HEADLESS_ENV) python3 -B tools/check_target_profile.py --profile rpi3 --taskset 0-3 --max-rss-mib $(RPI3_MAX_RSS_MIB) -- \
		./build/linux-dev/tests/engine_client_alloc_tests '--source-file=*/zero_frame_alloc_test.cpp'
	$(HEADLESS_ENV) python3 -B tools/check_target_profile.py --profile rpi3 --taskset 0-3 --max-rss-mib $(RPI3_MAX_RSS_MIB) -- \
		./build/linux-dev/tests/engine_core_tests '--source-file=*/arena.cpp,*/logging_memory.cpp'
	$(HEADLESS_ENV) python3 -B tools/check_target_profile.py --profile rpi3 --taskset 0-3 --max-rss-mib $(RPI3_MAX_RSS_MIB) -- \
		./build/linux-dev/tests/engine_client_tests '--source-file=*/platform_test.cpp'
	$(HEADLESS_ENV) python3 -B tools/check_target_profile.py --profile rpi3 --taskset 0-3 --max-rss-mib $(RPI3_MAX_RSS_MIB) -- \
		./build/linux-dev/bin/openbof_headless --pack sdk/tests/external --ticks 120 --verify-zero-alloc --verify-formats

test-steamdeck: build/linux-dev/build.ninja ## Verify Steam Deck RSS budget and GLIBC compatibility ceiling.
	cmake --build --preset linux-dev -j 4 --target engine_client_alloc_tests openbof_headless
	$(HEADLESS_ENV) python3 -B tools/check_target_profile.py --profile steamdeck --max-rss-mib $(STEAMDECK_MAX_RSS_MIB) -- \
		./build/linux-dev/tests/engine_client_alloc_tests '--source-file=*/zero_frame_alloc_test.cpp'
	$(HEADLESS_ENV) python3 -B tools/check_target_profile.py --profile steamdeck --max-rss-mib $(STEAMDECK_MAX_RSS_MIB) -- \
		./build/linux-dev/bin/openbof_headless --pack sdk/tests/external --ticks 120 --verify-zero-alloc --verify-formats
	python3 -B tools/check_target_profile.py --profile steamdeck --max-glibc $(GLIBC_MAX_VERSION) --elf-dir build/linux-dev/bin --elf-dir build/linux-dev/lib

##@ Check
graph: ## Refresh the first-party dependency diagrams from the campaign build.
	cmake --preset linux-game
	python3 tools/dependencies.py build/linux-game --write

hygiene: ## Run static layer-hygiene verification (fast, no build).
	cmake -DROOT=$(CURDIR) -P $(CURDIR)/cmake/CheckLayerHygiene.cmake

format: ## Format C/C++, Markdown/TOML/JSON, Python, and Luau; CHECK=1 only verifies.
	cmake -DCHECK=$(if $(filter 1 true yes,$(CHECK)),1,0) -P $(CURDIR)/cmake/Format.cmake

lint: hygiene $(BUILD_DIR)/build.ninja ## Run layer hygiene, ast-grep, docs links, ruff, and clang-tidy (CHANGED=1 for diff-only).
	cmake -DBUILD_DIR=$(BUILD_DIR) -DJOBS=$(JOBS) -DCHANGED_ONLY=$(CHANGED) -DDIFF_BASE=$(DIFF_BASE) $(if $(TIDY_JOBS),-DTIDY_JOBS=$(TIDY_JOBS)) -P $(CURDIR)/cmake/Lint.cmake

check-fast: hygiene ## Run fast static checks without a full build (hygiene, format, ruff, ast-grep, docs, luau).
	$(MAKE) format CHECK=1
	cmake -DFAST_SCAN=1 -P $(CURDIR)/cmake/Lint.cmake

check: ## Run format check, lint, and full test suite for PRESET.
	$(MAKE) format CHECK=1
	$(MAKE) lint PRESET=$(PRESET) JOBS=$(JOBS)
	$(MAKE) gameplay JOBS=$(JOBS)
	$(MAKE) test PRESET=$(PRESET) JOBS=$(JOBS)

##@ Housekeeping
CONFIGURE_PRESETS = $(shell cmake --list-presets=configure | awk -F '"' '/^[[:space:]]+"/ {print $$2}')

clean: ## Remove the selected CMake preset directory.
	@case " $(strip $(CONFIGURE_PRESETS)) " in *" $(PRESET) "*) cmake -E rm -rf -- "build/$(PRESET)";; *) echo "Unknown preset: $(PRESET)" >&2; exit 1;; esac

distclean: ## Remove all generated build output under build/.
	@cmake -E rm -rf -- build
