# OpenBOF build, run, test, and check targets driven by CMakePresets.json.

SHELL := bash
.SHELLFLAGS := -eu -o pipefail -c
.DEFAULT_GOAL := help

GAME_PRESET ?= linux-game
SANDBOX_PRESET ?= linux-sandbox
PRESET ?= linux-debug
# An explicit PRESET selects configure/build/test; explicit GAME_PRESET selects the game build.
BUILD_PRESET := $(if $(filter command line environment,$(origin PRESET)),$(PRESET),$(if $(filter command line environment,$(origin GAME_PRESET)),$(GAME_PRESET),$(PRESET)))
RELEASE_PRESET ?= linux-release
BUILD_DIR := build/$(PRESET)
GAME_BUILD_DIR = build/$(GAME_PRESET)
SANDBOX_BUILD_DIR = build/$(SANDBOX_PRESET)
BUNDLE_DIR ?= build/openbof-linux
CMAKE_ARGS ?=
ifeq ($(origin JOBS),undefined)
JOBS := $(shell nproc 2>/dev/null || echo 4)
endif
# Nested CMake builds inherit the requested parallelism as well.
export CMAKE_BUILD_PARALLEL_LEVEL ?= $(JOBS)
CHECK ?= 0
DISC ?=
BOF3_DISC ?=
ARGS ?=
SEED ?= 1
TRIALS ?= 5000
DOMAIN ?=
ARCHIVE ?=
READERS ?= 1
BOF3_DECOMP_DIR ?= $(CURDIR)/../decomp
BOF3_ENHANCED_DIR ?= $(CURDIR)/../enhanced
export SEED TRIALS DOMAIN ARCHIVE READERS BOF3_DECOMP_DIR BOF3_ENHANCED_DIR
SANITIZER_ENV := ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:exitcode=91 LSAN_OPTIONS=exitcode=92 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1
CAMPAIGN_SANITIZERS := -fsanitize=address,undefined -fno-omit-frame-pointer -O1 -g1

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

.PHONY: help graph presets configure build release game psx psx-disc headless sdk gameplay sandbox bundle legacy extract run run-dev run-legacy test test-asan test-game asan tsan hygiene format lint check-fast check clean distclean
.PHONY: asan-game fuzz bench studio-pack
.PHONY: dev dev-gpu test-dev test-rpi3 test-steamdeck run-sandbox ffi ffi-sdk new-mod new-game sync

##@ Start
help: ## Show available targets and variables.
	@echo "OpenBOF: C++23 EnTT engine and BOF3 reimplementation (CMake presets)"
	@awk 'BEGIN{FS=":.*## "} /^##@/{printf "\n%s\n", substr($$0,5)} /^[a-z0-9-]+:.*## /{printf "  %-14s %s\n", $$1, $$2}' $(MAKEFILE_LIST)
	@echo
	@echo "Presets:   linux-sandbox | linux-game | linux-sdk | linux-dev | linux-dev-gpu | linux-debug | linux-release | linux-sdl-gpu | linux-asan | linux-tsan"
	@echo "Layout:    build/<preset>/{bin,lib,tests,captures}"
	@echo "Variables: PRESET=$(PRESET), RELEASE_PRESET=$(RELEASE_PRESET), GAME_PRESET=$(GAME_PRESET), SANDBOX_PRESET=$(SANDBOX_PRESET), JOBS=$(JOBS), CHECK=$(CHECK), CMAKE_ARGS=..., ARGS=..."
	@echo "Disc:      DISC=\"<USA disc or folder>\" (or BOF3_DISC=...); required for 'run', optional for 'test'"

presets: ## List all CMake presets.
	@cmake --list-presets
	@echo
	@echo "Build and test with $(PRESET). Run the campaign with $(GAME_PRESET)."

.PHONY: doctor setup vendors version versions
doctor: ## Check the selected build and optional WASM toolchain without installing packages.
	@bash tools/setup.sh doctor "$(BUILD_PRESET)" $(CMAKE_ARGS)

setup: ## Install build dependencies (Arch, Debian, Fedora, macOS) or print Windows guidance.
	@bash tools/setup.sh setup "$(BUILD_PRESET)" $(CMAKE_ARGS)

sync: ## Update submodules and verify vendored source checksums and license notices.
	git submodule update --init --recursive
	python3 -B tools/check_vendor.py --root . $(if $(VENDOR_ARCHIVES),--archives "$(VENDOR_ARCHIVES)")

##@ Build
build/%/build.ninja: CMakePresets.json $(if $(strip $(CMAKE_ARGS)),FORCE)
	cmake --preset $* $(CMAKE_ARGS)
	@touch $@

.PHONY: FORCE
FORCE:

configure: ## Configure the release clients, or a specific PRESET.
	cmake --preset $(BUILD_PRESET) $(CMAKE_ARGS)

build: build/$(BUILD_PRESET)/build.ninja ## Build PRESET, or an explicit GAME_PRESET.
	cmake --build --preset $(BUILD_PRESET) -j $(JOBS)

release: ## Build RELEASE_PRESET into build/<release preset>/{bin,lib}.
	$(MAKE) build PRESET=$(RELEASE_PRESET)

PSX_SOURCE ?= ../decomp
export PSX_SOURCE
psx psx-disc: ## Verify matched PSX images or rebuild the local disc (psx-disc).
	python3 -B tools/build_psx.py --source "$$PSX_SOURCE" --disc "$$OPENBOF_DISC" --output build/psx --jobs $(JOBS) $(if $(filter psx-disc,$@),--disc-image build/psx-rebuilt)

graph: ## Refresh the first-party dependency diagrams from the campaign build.
	cmake --preset linux-game
	python3 tools/dependencies.py build/linux-game --write

game: $(GAME_BUILD_DIR)/build.ninja ## Build the campaign and host only.
	cmake --build --preset $(GAME_PRESET) --target bof3_campaign -j $(JOBS)

headless: $(BUILD_DIR)/build.ninja ## Build the standalone simulation host.
	cmake --build --preset $(PRESET) --target openbof_headless -j $(JOBS)

sdk: build/linux-sdk/build.ninja ## Install the headless runtime and C module SDK into build/sdk.
	cmake --build --preset linux-sdk --target openbof_headless -j $(JOBS)
	cmake --install build/linux-sdk --component GameSDK --prefix "$(CURDIR)/build/sdk"

gameplay: ## Check, install, consume and benchmark the standalone rules and video libraries.
	cmake -S games/bof3 -B build/gameplay -G Ninja -DCMAKE_BUILD_TYPE=Release -DOPENBOF_GAMEPLAY_BENCHMARK=ON -DBUILD_TESTING=ON
	cmake --build build/gameplay --target gameplay_check gameplay_bench video_bench bof3_video_tests -j $(JOBS)
	ctest --test-dir build/gameplay --output-on-failure -j $(JOBS)
	cmake --install build/gameplay --component Gameplay --prefix "$(CURDIR)/build/gameplay/sdk"
	cmake -S games/bof3/tests/gameplay_consumer -B build/gameplay/consumer -G Ninja -DUSE_INSTALLED_GAMEPLAY=ON -DCMAKE_PREFIX_PATH="$(CURDIR)/build/gameplay/sdk"
	cmake --build build/gameplay/consumer -j $(JOBS)
	ctest --test-dir build/gameplay/consumer --output-on-failure -j $(JOBS)
	build/gameplay/gameplay_bench
	build/gameplay/video/video_bench

sandbox: $(SANDBOX_BUILD_DIR)/build.ninja ## Play the example game without a disc.
	cmake --build --preset $(SANDBOX_PRESET) --target openbof_client sandbox_game -j $(JOBS)
	./$(SANDBOX_BUILD_DIR)/bin/openbof --standalone --game "$(CURDIR)/$(SANDBOX_BUILD_DIR)/lib/libsandbox_game.so" $(ARGS)

run-sandbox: sandbox ## Alias for sandbox: build and launch the example game without a disc.

run-dev: $(SANDBOX_BUILD_DIR)/build.ninja ## Launch the standalone sandbox client in --dev-mode (no disc required).
	cmake --build --preset $(SANDBOX_PRESET) --target openbof_client sandbox_game -j $(JOBS)
	./$(SANDBOX_BUILD_DIR)/bin/openbof --standalone --dev-mode --game "$(CURDIR)/$(SANDBOX_BUILD_DIR)/lib/libsandbox_game.so" $(ARGS)

dev: build/linux-dev/build.ninja ## Configure and build the fast linux-dev preset.
	cmake --build --preset linux-dev -j $(JOBS)

dev-gpu: build/linux-dev-gpu/build.ninja ## Configure and build the fast linux-dev-gpu SDL_GPU preset.
	cmake --build --preset linux-dev-gpu -j $(JOBS)

test-dev: dev ## Build and run CTest for the fast linux-dev preset (headless isolated).
	$(HEADLESS_ENV) ctest --preset linux-dev -j $(JOBS) --output-on-failure

GLIBC_MAX_VERSION ?= 2.41
RPI3_MAX_RSS_MIB ?= 256
STEAMDECK_MAX_RSS_MIB ?= 512

test-rpi3: build/linux-dev/build.ninja $(SANDBOX_BUILD_DIR)/build.ninja ## Verify 4-core RPI3 memory budget and base/client tests.
	cmake --build --preset linux-dev -j 4 --target engine_client_zero_frame_alloc_tests engine_base_tests engine_client_tests
	cmake --build --preset $(SANDBOX_PRESET) -j 4 --target openbof_client sandbox_game
	$(HEADLESS_ENV) python3 -B tools/check_target_profile.py --profile rpi3 --taskset 0-3 --max-rss-mib $(RPI3_MAX_RSS_MIB) -- \
		ctest --preset linux-dev --output-on-failure -R '^(engine_client_zero_frame_alloc|engine_base_arena|engine_base_logging_memory|engine_client_platform)$$'
	$(HEADLESS_ENV) SDL_VIDEODRIVER=offscreen python3 -B tools/check_target_profile.py --profile rpi3 --taskset 0-3 --max-rss-mib $(RPI3_MAX_RSS_MIB) --stdin $$'none 6\n' -- \
		./$(SANDBOX_BUILD_DIR)/bin/openbof --standalone --offscreen --capture-only --mute-audio --size 1280x720 --game "$(CURDIR)/$(SANDBOX_BUILD_DIR)/lib/libsandbox_game.so"

test-steamdeck: build/linux-dev/build.ninja $(SANDBOX_BUILD_DIR)/build.ninja ## Verify Steam Deck RSS budget and GLIBC compatibility ceiling.
	cmake --build --preset linux-dev -j 4 --target engine_client_zero_frame_alloc_tests
	cmake --build --preset $(SANDBOX_PRESET) -j 4 --target openbof_client sandbox_game
	$(HEADLESS_ENV) python3 -B tools/check_target_profile.py --profile steamdeck --max-rss-mib $(STEAMDECK_MAX_RSS_MIB) -- \
		ctest --preset linux-dev --output-on-failure -R '^engine_client_zero_frame_alloc$$'
	$(HEADLESS_ENV) SDL_VIDEODRIVER=offscreen python3 -B tools/check_target_profile.py --profile steamdeck --max-rss-mib $(STEAMDECK_MAX_RSS_MIB) --stdin $$'none 6\n' -- \
		./$(SANDBOX_BUILD_DIR)/bin/openbof --standalone --offscreen --capture-only --mute-audio --size 1280x800 --game "$(CURDIR)/$(SANDBOX_BUILD_DIR)/lib/libsandbox_game.so"
	python3 -B tools/check_target_profile.py --profile steamdeck --max-glibc $(GLIBC_MAX_VERSION) --elf-dir "$(SANDBOX_BUILD_DIR)/bin" --elf-dir "$(SANDBOX_BUILD_DIR)/lib"

ffi: dev ## Build and test the coarse C11 openbof_ffi library.
	cmake --build --preset linux-dev --target openbof_ffi sdk_ffi_c_test -j $(JOBS)
	$(HEADLESS_ENV) ctest --preset linux-dev -R '^sdk_ffi_c_test$$' --output-on-failure

ffi-sdk: dev ## Install the coarse C11 openbof_ffi SDK package into build/ffi-sdk.
	cmake --build --preset linux-dev --target openbof_ffi -j $(JOBS)
	cmake --install build/linux-dev --component FFI --prefix "$(CURDIR)/build/ffi-sdk"

new-mod: ## Scaffold a strict Luau mod pack (NAME=<slug>, optional OUT=<dir> AUTHOR=<name> FORCE=1).
	@test -n "$(NAME)" || { echo 'Usage: make new-mod NAME=<slug> [OUT=<dir>] [AUTHOR=<name>] [FORCE=1]' >&2; exit 1; }
	python3 tools/scaffold.py mod "$(NAME)" $(if $(OUT),--out "$(OUT)") $(if $(AUTHOR),--author "$(AUTHOR)") $(if $(filter 1 true yes,$(FORCE)),--force)

new-game: ## Scaffold a standalone GameModuleApi game (NAME=<slug>, optional OUT=<dir> FORCE=1).
	@test -n "$(NAME)" || { echo 'Usage: make new-game NAME=<slug> [OUT=<dir>] [FORCE=1]' >&2; exit 1; }
	python3 tools/scaffold.py game "$(NAME)" $(if $(OUT),--out "$(OUT)") $(if $(filter 1 true yes,$(FORCE)),--force)

bundle: $(GAME_BUILD_DIR)/build.ninja ## Stage a private relocatable Linux build in a new BUNDLE_DIR.
	python3 -B tools/package_linux.py "$(GAME_BUILD_DIR)" "$(BUNDLE_DIR)" --campaign --jobs $(JOBS)

legacy: $(GAME_BUILD_DIR)/build.ninja ## Build the comparison module and host only.
	cmake --build --preset $(GAME_PRESET) --target bof3_comparison -j $(JOBS)

extract: $(GAME_BUILD_DIR)/build.ninja ## Extract the verified USA CUE, CHD, or data track into build/disc/usa.
	@test -n "$$OPENBOF_DISC" || { echo 'Set DISC or BOF3_DISC to the USA CUE, CHD, folder or Track 1 BIN/IMG.' >&2; exit 1; }
	cmake --build --preset $(GAME_PRESET) --target campaign_runtime-configure -j $(JOBS)
	python3 -B games/bof3/tools/disc_source.py "$(GAME_BUILD_DIR)/campaign" $(DISC_PATH) build/disc/usa

export STUDIO_SOURCE := $(value STUDIO)
export STUDIO_DISC := $(or $(value DISC),build/disc/usa)
export STUDIO_ID := $(or $(value PACK_ID),studio.field)
export STUDIO_OUT := $(or $(value PACK_DIR),build/packs/studio)
studio-pack: ## Convert STUDIO=<export.pk4 or folder> with the extracted DISC tree into PACK_DIR.
	@test -n "$$STUDIO_SOURCE" || { echo 'Set STUDIO to the exported PK4 or directory.' >&2; exit 1; }
	python3 -B games/bof3/tools/studio_pack.py "$$STUDIO_SOURCE" --disc "$$STUDIO_DISC" --out "$$STUDIO_OUT" --id "$$STUDIO_ID"

##@ Run and test
run: ## Launch the campaign with DISC="<USA disc or folder>" or BOF3_DISC.
run-legacy: ## Launch the native comparison through the Dauna camera.
run-legacy: MODULE_ARGS = --game "$(GAME_BUILD_DIR)/lib/game_legacy.so" --adapter "$(GAME_BUILD_DIR)/lib/game_legacy.so"
run run-legacy:
	@if [ -z "$$OPENBOF_DISC" ]; then \
		echo "Error: DISC (or BOF3_DISC) is required." >&2; \
		echo "Usage: make $@ DISC=\"<USA disc or folder>\" [ARGS=\"...\"]" >&2; \
		exit 1; \
	fi
	@$(MAKE) --no-print-directory $(if $(filter run-legacy,$@),legacy,game) GAME_PRESET="$(GAME_PRESET)" JOBS="$(JOBS)"
	./$(GAME_BUILD_DIR)/bin/openbof --disc $(DISC_PATH) $(MODULE_ARGS) $(ARGS)

test: $(BUILD_DIR)/build.ninja ## Run CTest for PRESET (headless isolated; passes DISC/BOF3_DISC when set).
	cmake --build --preset $(PRESET) -j $(JOBS)
	$(HEADLESS_ENV) ctest --preset $(PRESET) -j $(JOBS)

test-game: game ## Check the campaign through the train with DISC or BOF3_DISC.
	cmake --build "$(GAME_BUILD_DIR)/campaign" --target bof3_transition_boot_tests -j $(JOBS)
	$(HEADLESS_ENV) ctest --test-dir "$(GAME_BUILD_DIR)/campaign" --no-tests=error --output-on-failure -j $(JOBS)
	$(MAKE) --no-print-directory legacy GAME_PRESET="$(GAME_PRESET)" JOBS="$(JOBS)"
	$(HEADLESS_ENV) SDL_VIDEODRIVER=offscreen python3 -B games/bof3/tests/retail_boot_and_dauna.py \
		"$(GAME_BUILD_DIR)/bin/openbof" "$(GAME_BUILD_DIR)/captures/retail_boot" \
		--legacy "$(GAME_BUILD_DIR)/lib/game_legacy.so"
	$(HEADLESS_ENV) SDL_VIDEODRIVER=offscreen python3 -B games/bof3/tests/campaign_mod_menu.py 		"$(GAME_BUILD_DIR)/bin/openbof" "$(GAME_BUILD_DIR)/captures/campaign_mod_menu"

test-asan: asan ## Alias for asan: run ASan, leak checks, and UBSan on the test suite.

asan: build/linux-asan/build.ninja ## Run ASan, leak checks and UBSan on the C and C++ test suite.
	cmake --build --preset linux-asan -j $(JOBS)
	$(HEADLESS_ENV) ctest --preset linux-asan -j $(JOBS)

asan-game: ## Check the isolated campaign with ASan, leak checks and UBSan.
	cmake -S games/bof3/transition -B build/campaign-asan -G Ninja \
		-DCOMPAT_DECOMP_DIR="$$BOF3_DECOMP_DIR" -DBOF3_ENHANCED_DIR="$$BOF3_ENHANCED_DIR" \
		-DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_FLAGS="$(CAMPAIGN_SANITIZERS)" -DCMAKE_CXX_FLAGS="$(CAMPAIGN_SANITIZERS)"
	cmake --build build/campaign-asan --target bof3_transition_boot_tests -j $(JOBS)
	$(HEADLESS_ENV) $(SANITIZER_ENV) ctest --test-dir build/campaign-asan --no-tests=error --output-on-failure -j $(JOBS)

fuzz: build/linux-asan/build.ninja ## Run reproducible property tests with optional DOMAIN, SEED and TRIALS.
	cmake --build --preset linux-asan --target property_tests -j $(JOBS)
	$(HEADLESS_ENV) $(SANITIZER_ENV) build/linux-asan/tests/property_tests --trials "$$TRIALS" --seed "$$SEED" $${DOMAIN:+--domain "$$DOMAIN"}

bench: ## Measure release hot paths and optionally read ARCHIVE with READERS threads.
	cmake --preset linux-release -B build/bench -DENABLE_BENCHMARKS=ON
	cmake --build build/bench --target openbof_benchmarks archive_bench -j $(JOBS)
	$(HEADLESS_ENV) build/bench/benchmarks/openbof_benchmarks
	@if [[ -n "$$ARCHIVE" ]]; then build/bench/benchmarks/archive_bench "$$ARCHIVE" 9 "$$READERS"; fi

tsan: build/linux-tsan/build.ninja ## Configure, build, and test concurrency suite with TSan (headless isolated).
	cmake --build --preset linux-tsan -j $(JOBS) --target base_io_tests engine_base_tests engine_sim_tests engine_client_audio_tests
	$(HEADLESS_ENV) ctest --preset linux-tsan -j $(JOBS)

##@ Check
version versions: ## Show declared version, session ABI and checkout.
	@awk '/^project\(OpenBOF VERSION/ {printf "OpenBOF %s", $$3}' CMakeLists.txt
	@awk '/static constexpr .* version = / {gsub(";", "", $$NF); printf "  session %s", $$NF}' games/bof3/include/bof3/session.hpp
	@printf '  %s\n' "$$(git rev-parse --short HEAD 2>/dev/null || echo archive)"

vendors: ## Verify local source checksums and distribution notices.
	python3 -B tools/check_vendor.py --root . $(if $(VENDOR_ARCHIVES),--archives "$(VENDOR_ARCHIVES)")

hygiene: ## Run static layer-hygiene verification (fast, no build).
	cmake -DROOT=$(CURDIR) -P $(CURDIR)/cmake/CheckLayerHygiene.cmake

format: ## Format C/C++, Markdown/TOML/JSON, Python, and Luau; CHECK=1 only verifies.
	cmake -DCHECK=$(if $(filter 1 true yes,$(CHECK)),1,0) -P $(CURDIR)/cmake/Format.cmake

lint: hygiene $(BUILD_DIR)/build.ninja ## Run layer hygiene, ast-grep, docs links, ruff, and clang-tidy.
	cmake -DBUILD_DIR=$(BUILD_DIR) -DJOBS=$(JOBS) -P $(CURDIR)/cmake/Lint.cmake

check-fast: hygiene ## Run fast static checks without a full build (format, ast-grep, docs, luau, scaffolder).
	$(MAKE) format CHECK=1
	cmake -DSELF_TEST=1 -P $(CURDIR)/cmake/Lint.cmake
	python3 -B tools/check_docs.py
	python3 -B tools/check_luau.py
	python3 -B -m unittest tools/tests/test_scaffold.py tools/tests/test_check_vendor.py

check: ## Run format check, lint, and full test suite for PRESET.
	$(MAKE) format CHECK=1
	$(MAKE) lint PRESET=$(PRESET) JOBS=$(JOBS)
	$(MAKE) gameplay JOBS=$(JOBS)
	$(MAKE) test PRESET=$(PRESET) JOBS=$(JOBS)

##@ Housekeeping
CONFIGURE_PRESETS = $(shell cmake --list-presets=configure | awk -F '"' '/^[[:space:]]+"/ {print $$2}')

clean: ## Remove the selected CMake preset directory.
	@case " $(strip $(CONFIGURE_PRESETS)) " in *" $(PRESET) "*) cmake -E rm -rf -- "build/$(PRESET)";; *) echo "Unknown preset: $(PRESET)" >&2; exit 1;; esac

distclean: ## Remove preset directories and keep extracted discs, routes and reference data.
	@cmake -E rm -rf -- $(addprefix build/,$(CONFIGURE_PRESETS))
