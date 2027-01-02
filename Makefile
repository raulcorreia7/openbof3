# OpenBOF build, run, test, and check targets driven by CMakePresets.json.

SHELL := bash
.SHELLFLAGS := -eu -o pipefail -c
.DEFAULT_GOAL := help

PRESET ?= linux-dev
RELEASE_PRESET ?= linux-release
BUILD_DIR = build/$(PRESET)
RELEASE_BUILD_DIR = build/$(RELEASE_PRESET)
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
export SEED TRIALS DOMAIN
SANITIZER_ENV := ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:exitcode=91 LSAN_OPTIONS=exitcode=92 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1

# Pass paths as data. Quotes, spaces and shell metacharacters must survive Make.
export ENGINE_DISC := $(or $(value DISC),$(value BOF3_DISC))
DISC_PATH = "$$(python3 -B games/bof3/tools/disc_source.py "$$ENGINE_DISC")"

HEADLESS_ENV := env -u DISPLAY -u WAYLAND_DISPLAY \
	$(if $(ENGINE_DISC),,-u BOF3_DISC) \
	SDL_AUDIO_DRIVER=dummy \
	SDL_AUDIODRIVER=dummy \
	SDL_VIDEODRIVER=dummy \
	PULSE_SERVER=/dev/null \
	PIPEWIRE_REMOTE=/dev/null \
	WINEDLLOVERRIDES="winepulse.drv=d;winealsa.drv=d;wineoss.drv=d;mscoree,mshtml=" \
	$(if $(ENGINE_DISC),BOF3_DISC=$(DISC_PATH))

.PHONY: help doctor setup sync vendors dev dev-hot build release game windows-mingw headless headers tests run run-dev run-headless test asan tsan fuzz bench sdk ffi ffi-sdk editor-ffi gameplay bundle docker-build extract graph hygiene format lint check-fast check clean distclean FORCE

##@ Start
help: ## Show available targets and variables.
	@echo "OpenBOF: C++23 engine and BOF3 reimplementation (CMake presets)"
	@awk 'BEGIN{FS=":.*## "} /^##@/{printf "\n%s\n", substr($$0,5)} /^[a-z0-9-]+:.*## /{printf "  %-14s %s\n", $$1, $$2}' $(MAKEFILE_LIST)
	@echo
	@echo "Presets:   linux-dev | linux-release | linux-asan | linux-tsan | macos-{dev,release} | windows-{dev,release} | windows-mingw-release | wasm"
	@echo "Layout:    build/<preset>/{bin,lib,tests,captures}"
	@echo "Variables: PRESET=$(PRESET), RELEASE_PRESET=$(RELEASE_PRESET), JOBS=$(JOBS), CHECK=$(CHECK), CMAKE_ARGS=..., ARGS=..."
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

build: $(BUILD_DIR)/build.ninja ## Build the playable game client, launcher, module, and importer for PRESET.
	cmake --build --preset $(PRESET) --target host_desktop host_launcher -j $(JOBS) -- -l $(LOAD_LIMIT)

all: tests ## Build all targets and tests for PRESET.

release: ## Build RELEASE_PRESET into build/<release preset>/{bin,lib}.
	$(MAKE) build PRESET=$(RELEASE_PRESET)

game: ## Build the optimized native game client, module, and importer (RELEASE_PRESET).
	$(MAKE) build PRESET=$(RELEASE_PRESET)

windows-mingw: build/windows-mingw-release/build.ninja ## Cross-build the Windows x64 client, launcher, module, and importer with MinGW-w64.
	cmake --build --preset windows-mingw-release --target host_desktop host_launcher -j $(JOBS) -- -l $(LOAD_LIMIT)

headless: $(BUILD_DIR)/build.ninja ## Build the standalone headless simulation host and modules for PRESET.
	cmake --build --preset $(PRESET) --target host_headless bof3_modules -j $(JOBS) -- -l $(LOAD_LIMIT)

headers: $(RELEASE_BUILD_DIR)/build.ninja ## Verify interface header sets using RELEASE_PRESET.
	cmake --build --preset $(RELEASE_PRESET) --target all_verify_interface_header_sets -j $(JOBS) -- -l $(LOAD_LIMIT)

tests: $(BUILD_DIR)/build.ninja ## Build all targets and tests for PRESET.
	cmake --build --preset $(PRESET) -j $(JOBS) -- -l $(LOAD_LIMIT)

sdk: ## Install the headless runtime and C module SDK into build/sdk.
	cmake --preset $(RELEASE_PRESET) -B build/sdk-build -DENGINE_BUILD_BOF3=OFF -DENGINE_BUILD_CLIENT=OFF -DCMAKE_VERIFY_INTERFACE_HEADER_SETS=OFF
	cmake --build build/sdk-build --target host_headless -j $(JOBS) -- -l $(LOAD_LIMIT)
	cmake --install build/sdk-build --component GameSDK --prefix "$(CURDIR)/build/sdk"

ffi: dev ## Build and test the coarse C11 openbof_ffi library.
	cmake --build --preset linux-dev --target openbof_ffi sdk_ffi_c_test -j $(JOBS) -- -l $(LOAD_LIMIT)
	$(HEADLESS_ENV) ctest --preset linux-dev -R '^sdk_ffi_c_test$$' --output-on-failure

ffi-sdk: dev ## Install the coarse C11 openbof_ffi SDK package into build/ffi-sdk.
	cmake --build --preset linux-dev --target openbof_ffi -j $(JOBS) -- -l $(LOAD_LIMIT)
	cmake --install build/linux-dev --component FFI --prefix "$(CURDIR)/build/ffi-sdk"

editor-ffi: ## Build, install, and verify the independent C11 engine_editor_ffi package without BOF3/client/content.
	cmake -S . -B build/editor-ffi -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
		-DENGINE_BUILD_BOF3=OFF -DENGINE_BUILD_CLIENT=OFF -DENGINE_BUILD_CONTENT=OFF \
		-DCMAKE_VERIFY_INTERFACE_HEADER_SETS=OFF \
		$(if $(shell command -v ccache 2>/dev/null),-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache,)
	cmake --build build/editor-ffi --target engine_editor_ffi host_headless -j $(JOBS) -- -l $(LOAD_LIMIT)
	rm -rf "$(CURDIR)/build/editor-ffi/install" "$(CURDIR)/build/editor-ffi/consumer"
	cmake --install build/editor-ffi --component GameSDK --prefix "$(CURDIR)/build/editor-ffi/install"
	cmake --install build/editor-ffi --component EditorFFI --prefix "$(CURDIR)/build/editor-ffi/install"
	mkdir -p "$(CURDIR)/build/editor-ffi/consumer"
	c++ -std=c++17 -shared -fPIC -fvisibility=hidden -Wall -Wextra -Werror \
		-I"$(CURDIR)/build/editor-ffi/install/include" \
		sdk/tests/external/game.cpp -o "$(CURDIR)/build/editor-ffi/consumer/libstarter_game.so"
	cc -std=c11 -Wall -Wextra -Wconversion -Wsign-conversion -Werror \
		-I"$(CURDIR)/build/editor-ffi/install/include" \
		sdk/ffi/tests/editor_ffi_c_test.c \
		-L"$(CURDIR)/build/editor-ffi/install/lib" \
		-Wl,-rpath,"$(CURDIR)/build/editor-ffi/install/lib" \
		-lengine_editor_ffi -pthread \
		-o "$(CURDIR)/build/editor-ffi/consumer/editor_ffi_consumer"
	$(HEADLESS_ENV) "$(CURDIR)/build/editor-ffi/consumer/editor_ffi_consumer" \
		"$(CURDIR)/build/editor-ffi/consumer/libstarter_game.so" \
		"$(CURDIR)/sdk/tests/external"

BENCH ?= 1

gameplay: ## Check, install, consume and benchmark the standalone rules library (set BENCH=0 to skip benchmark).
	cmake -S games/bof3 -B build/gameplay -G Ninja -DCMAKE_BUILD_TYPE=Release \
		-DENGINE_GAMEPLAY_BENCHMARK=$(if $(filter 0 false no,$(BENCH)),OFF,ON) -DBUILD_TESTING=ON \
		$(if $(shell command -v ccache 2>/dev/null),-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache,)
	cmake --build build/gameplay --target gameplay_check $(if $(filter 0 false no,$(BENCH)),,gameplay_bench) -j $(JOBS) -- -l $(LOAD_LIMIT)
	ctest --test-dir build/gameplay --output-on-failure -j $(JOBS) --test-load $(LOAD_LIMIT)
	cmake --install build/gameplay --component Gameplay --prefix "$(CURDIR)/build/gameplay/sdk"
	cmake -S games/bof3/tests/gameplay_consumer -B build/gameplay/consumer -G Ninja -DUSE_INSTALLED_GAMEPLAY=ON -DCMAKE_PREFIX_PATH="$(CURDIR)/build/gameplay/sdk" \
		$(if $(shell command -v ccache 2>/dev/null),-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache,)
	cmake --build build/gameplay/consumer -j $(JOBS) -- -l $(LOAD_LIMIT)
	ctest --test-dir build/gameplay/consumer --output-on-failure -j $(JOBS) --test-load $(LOAD_LIMIT)
	$(if $(filter 0 false no,$(BENCH)),,build/gameplay/gameplay_bench)

bundle: $(RELEASE_BUILD_DIR)/build.ninja ## Stage a private relocatable Linux build in a new BUNDLE_DIR.
	python3 -B tools/package_linux.py "$(RELEASE_BUILD_DIR)" "$(BUNDLE_DIR)" --game --jobs $(JOBS)

TARGET ?= linux-gcc
docker-build: ## Cross-platform Docker build (TARGET=linux-gcc|linux-clang|linux-sdk|wasm).
	docker buildx build --target $(TARGET) --output type=local,dest=dist/$(TARGET) .

extract: ## Extract the USA CUE, CHD, or data track into build/disc/usa.
	@test -n "$$ENGINE_DISC" || { echo 'Set DISC or BOF3_DISC to the USA CUE, CHD, folder or Track 1 BIN/IMG.' >&2; exit 1; }
	python3 -B games/bof3/tools/disc_source.py $(DISC_PATH) build/disc/usa

##@ Run and test
run: build ## Launch the native game with DISC="<USA disc or folder>" or BOF3_DISC.
	@if [ -z "$$ENGINE_DISC" ]; then \
		echo "Error: DISC (or BOF3_DISC) is required." >&2; \
		echo "Usage: make run DISC=\"<USA disc or folder>\" [ARGS=\"...\"]" >&2; \
		exit 1; \
	fi
	./$(BUILD_DIR)/bin/openbof --disc $(DISC_PATH) $(ARGS)

HOT_GAME ?= game
dev-hot: build/linux-dev/build.ninja ## Run with live code, shader, UI and mod reload. Set HOT_GAME=game_modern for the modern module.
	@test -n "$$ENGINE_DISC" || { echo "Set DISC or BOF3_DISC to a disc or folder."; exit 1; }
	cmake --build --preset linux-dev -j $(JOBS) --target host_desktop bof3_importer lib/$(HOT_GAME).so
	./build/linux-dev/bin/openbof --dev-mode --hot-reload --watch-game games/bof3 \
		--game build/linux-dev/lib/$(HOT_GAME).so --adapter build/linux-dev/lib/bof3_importer.so \
		--shader-dir engine/client/shaders --pack games/bof3/packs/base --disc $(DISC_PATH) $(ARGS)

run-dev: dev ## Launch the native client in --dev-mode (pass DISC/BOF3_DISC).
	@if [ -z "$$ENGINE_DISC" ]; then \
		echo "Error: DISC (or BOF3_DISC) is required." >&2; \
		echo "Usage: make run-dev DISC=\"<USA disc or folder>\" [ARGS=\"...\"]" >&2; \
		exit 1; \
	fi
	./build/linux-dev/bin/openbof --dev-mode --disc $(DISC_PATH) $(ARGS)

run-headless: headless ## Launch the headless simulation host (pass ARGS).
	./$(BUILD_DIR)/bin/host_headless $(ARGS)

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
	cmake --build build/bench --target benchmarks -j $(JOBS) -- -l $(LOAD_LIMIT)
	$(HEADLESS_ENV) build/bench/benchmarks/benchmarks

##@ Check
graph: ## Refresh the first-party dependency diagrams from the release build.
	cmake --preset $(RELEASE_PRESET)
	python3 -B tools/dependencies.py "$(RELEASE_BUILD_DIR)" --write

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
