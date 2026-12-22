# OpenBOF developer recipes wrapping CMakePresets.json, tools/, and Makefile targets.

set shell := ["bash", "-euo", "pipefail", "-c"]
set windows-shell := ["powershell.exe", "-NoLogo", "-Command"]

jobs := `nproc 2>/dev/null || echo 4`
preset := env_var_or_default("PRESET", "linux-debug")
release_preset := env_var_or_default("RELEASE_PRESET", "linux-release")
game_preset := env_var_or_default("GAME_PRESET", "linux-game")
sandbox_preset := env_var_or_default("SANDBOX_PRESET", "linux-sandbox")
headless_env := "env -u DISPLAY -u WAYLAND_DISPLAY SDL_AUDIO_DRIVER=dummy SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=dummy PULSE_SERVER=/dev/null PIPEWIRE_REMOTE=/dev/null"

# List available recipes.
default: help

# Show available recipes.
help:
    @just --list

# List all CMake presets.
presets:
    cmake --list-presets

# Check the selected build and optional WASM toolchain without installing packages.
doctor:
    bash tools/setup.sh doctor "{{preset}}"

# Install build dependencies (Arch, Debian, Fedora, macOS) or print Windows guidance.
setup:
    bash tools/setup.sh setup "{{preset}}"

# Update submodules and verify vendored source checksums and notices.
sync:
    git submodule update --init --recursive
    python3 -B tools/check_vendor.py --root .

# Verify local vendor checksums and distribution notices.
vendors:
    python3 -B tools/check_vendor.py --root .

# Configure the selected preset.
configure:
    cmake --preset "{{preset}}"

# Configure and build the fast linux-dev preset (-Og -g1, split DWARF, PCH).
dev:
    cmake --preset linux-dev
    cmake --build --preset linux-dev -j {{jobs}}

# Configure and build the fast linux-dev-gpu SDL_GPU preset (-Og -g1, split DWARF, PCH).
dev-gpu:
    cmake --preset linux-dev-gpu
    cmake --build --preset linux-dev-gpu -j {{jobs}}

# Build the selected preset.
build:
    cmake --preset "{{preset}}"
    cmake --build --preset "{{preset}}" -j {{jobs}}

# Build the release preset.
release:
    cmake --preset "{{release_preset}}"
    cmake --build --preset "{{release_preset}}" -j {{jobs}}

# Build the campaign and host only.
game:
    cmake --preset "{{game_preset}}"
    cmake --build --preset "{{game_preset}}" --target bof3_campaign -j {{jobs}}

# Build the standalone headless simulation host.
headless:
    cmake --preset "{{preset}}"
    cmake --build --preset "{{preset}}" --target openbof_headless -j {{jobs}}

# Build the comparison module and host only.
legacy:
    cmake --preset "{{game_preset}}"
    cmake --build --preset "{{game_preset}}" --target bof3_comparison -j {{jobs}}

# Launch the campaign with DISC/BOF3_DISC set.
run *args:
    make run GAME_PRESET="{{game_preset}}" JOBS="{{jobs}}" ARGS="{{args}}"

# Launch the native comparison module through the Dauna camera.
run-legacy *args:
    make run-legacy GAME_PRESET="{{game_preset}}" JOBS="{{jobs}}" ARGS="{{args}}"

# Build and launch the standalone graphical sandbox client (no disc required).
sandbox:
    cmake --preset "{{sandbox_preset}}"
    cmake --build --preset "{{sandbox_preset}}" --target openbof_client sandbox_game -j {{jobs}}

# Build and launch the standalone Horizon Rover sandbox (no disc required).
run-sandbox *args: sandbox
    ./build/{{sandbox_preset}}/bin/openbof --standalone --game "{{justfile_directory()}}/build/{{sandbox_preset}}/lib/libsandbox_game.so" {{args}}

# Build and launch the standalone sandbox client in --dev-mode (no disc required).
run-dev *args: sandbox
    ./build/{{sandbox_preset}}/bin/openbof --standalone --dev-mode --game "{{justfile_directory()}}/build/{{sandbox_preset}}/lib/libsandbox_game.so" {{args}}

# Build and run the full CTest suite for linux-dev (headless isolated).
test: dev
    {{headless_env}} ctest --preset linux-dev -j {{jobs}} --output-on-failure

# Alias for test: run CTest for the fast linux-dev preset (headless isolated).
test-dev: test

# Run ASan, leak checks, and UBSan on the C and C++ test suite.
asan:
    make asan JOBS="{{jobs}}"

# Alias for asan.
test-asan: asan

# Run ASan, leak checks, and UBSan on the isolated campaign build.
asan-game:
    make asan-game JOBS="{{jobs}}"

# Build and test concurrency suite with TSan (headless isolated).
tsan:
    make tsan JOBS="{{jobs}}"

# Verify 4-core RPI3 memory budget and base/client tests.
test-rpi3:
    make test-rpi3

# Verify Steam Deck RSS budget and GLIBC compatibility ceiling.
test-steamdeck:
    make test-steamdeck

# Check the campaign through the train with DISC or BOF3_DISC.
test-game:
    make test-game GAME_PRESET="{{game_preset}}" JOBS="{{jobs}}"

# Check, install, consume, and benchmark standalone gameplay and video libraries.
gameplay:
    make gameplay JOBS="{{jobs}}"

# Run reproducible property tests.
fuzz:
    make fuzz JOBS="{{jobs}}"

# Measure release hot paths and optionally read ARCHIVE.
bench:
    make bench JOBS="{{jobs}}"

# Build and test the coarse C11 openbof_ffi library.
ffi: dev
    cmake --build --preset linux-dev --target openbof_ffi sdk_ffi_c_test -j {{jobs}}
    {{headless_env}} ctest --preset linux-dev -R '^sdk_ffi_c_test$' --output-on-failure

# Install the coarse C11 openbof_ffi SDK package into build/ffi-sdk.
ffi-sdk: dev
    cmake --build --preset linux-dev --target openbof_ffi -j {{jobs}}
    cmake --install build/linux-dev --component FFI --prefix "{{justfile_directory()}}/build/ffi-sdk"

# Build and install the headless host and C11 GameSDK into build/sdk.
sdk:
    cmake --preset linux-sdk
    cmake --build --preset linux-sdk --target openbof_headless -j {{jobs}}
    cmake --install build/linux-sdk --component GameSDK --prefix "{{justfile_directory()}}/build/sdk"

# Extract the verified USA CUE, CHD, or data track into build/disc/usa.
extract:
    make extract GAME_PRESET="{{game_preset}}"

# Convert STUDIO=<export.pk4 or folder> into PACK_DIR.
studio-pack:
    make studio-pack

# Refresh first-party dependency diagrams from the campaign build.
graph:
    make graph

# Stage a private relocatable Linux build in BUNDLE_DIR.
bundle:
    make bundle GAME_PRESET="{{game_preset}}" JOBS="{{jobs}}"

# Scaffold a new F6-hot-reloadable 2-stage strict Luau mod pack under mods/<name>.
new-mod name *args:
    python3 tools/scaffold.py mod {{name}} {{args}}

# Scaffold a new standalone F7-hot-reloadable GameModuleApi game under games/<name>.
new-game name *args:
    python3 tools/scaffold.py game {{name}} {{args}}

# Run static layer-hygiene verification (fast, no build).
hygiene:
    cmake -DROOT="{{justfile_directory()}}" -P "{{justfile_directory()}}/cmake/CheckLayerHygiene.cmake"

# Format C/C++, Markdown/TOML/JSON, Python, and Luau (pass check=1 to verify only).
format check="0":
    cmake -DCHECK={{check}} -P "{{justfile_directory()}}/cmake/Format.cmake"

# Run layer hygiene, ast-grep, docs links, ruff, and clang-tidy for the build directory.
lint build_dir="build/linux-debug": hygiene
    cmake -DBUILD_DIR="{{build_dir}}" -DJOBS={{jobs}} -P "{{justfile_directory()}}/cmake/Lint.cmake"

# Run fast static checks without a full build.
check-fast: hygiene
    cmake -DCHECK=1 -P "{{justfile_directory()}}/cmake/Format.cmake"
    cmake -DSELF_TEST=1 -P "{{justfile_directory()}}/cmake/Lint.cmake"
    python3 -B tools/check_docs.py
    python3 -B tools/check_luau.py
    python3 -B -m unittest tools/tests/test_scaffold.py tools/tests/test_check_vendor.py

# Run fast static checks and the linux-dev test suite.
check: check-fast test

# Remove the selected CMake preset directory.
clean:
    make clean PRESET="{{preset}}"

# Remove preset directories while keeping extracted discs, routes, and reference data.
distclean:
    make distclean
