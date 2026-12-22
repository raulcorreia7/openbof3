# OpenBOF developer recipes wrapping CMakePresets.json and tools/scaffold.py.

set shell := ["bash", "-euo", "pipefail", "-c"]

jobs := `nproc 2>/dev/null || echo 4`
headless_env := "env -u DISPLAY -u WAYLAND_DISPLAY SDL_AUDIO_DRIVER=dummy SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=dummy PULSE_SERVER=/dev/null PIPEWIRE_REMOTE=/dev/null"

# List available recipes.
default:
    @just --list

# Configure and build the fast linux-dev preset (-Og -g1, split DWARF, PCH).
dev:
    cmake --preset linux-dev
    cmake --build --preset linux-dev -j {{jobs}}

# Configure and build the fast linux-dev-gpu SDL_GPU preset (-Og -g1, split DWARF, PCH).
dev-gpu:
    cmake --preset linux-dev-gpu
    cmake --build --preset linux-dev-gpu -j {{jobs}}

# Build and run the full CTest suite for linux-dev (headless isolated).
test: dev
    {{headless_env}} ctest --preset linux-dev -j {{jobs}} --output-on-failure

# Configure and build the standalone graphical sandbox client and module.
sandbox:
    cmake --preset linux-sandbox
    cmake --build --preset linux-sandbox --target openbof3_client sandbox_game -j {{jobs}}

# Build and launch the standalone Horizon Rover sandbox (no disc required).
run-sandbox *args: sandbox
    ./build/linux-sandbox/bin/openbof --standalone --game "{{justfile_directory()}}/build/linux-sandbox/lib/libsandbox_game.so" {{args}}

# Build and test the coarse C11 openbof_ffi library.
ffi: dev
    cmake --build --preset linux-dev --target openbof_ffi sdk_ffi_c_test -j {{jobs}}
    {{headless_env}} ctest --preset linux-dev -R '^sdk_ffi_c_test$' --output-on-failure

# Build and install the headless host and C11 GameSDK into build/sdk.
sdk:
    cmake --preset linux-sdk
    cmake --build --preset linux-sdk --target openbof3_headless -j {{jobs}}
    cmake --install build/linux-sdk --component GameSDK --prefix "{{justfile_directory()}}/build/sdk"

# Scaffold a new F6-hot-reloadable 2-stage strict Luau mod pack under mods/<name>.
new-mod name *args:
    python3 tools/scaffold.py mod {{name}} {{args}}

# Scaffold a new standalone F7-hot-reloadable GameModuleApi game under games/<name>.
new-game name *args:
    python3 tools/scaffold.py game {{name}} {{args}}

# Run fast static checks, scaffolder tests, and the linux-dev test suite.
check:
    cmake -DROOT={{justfile_directory()}} -P {{justfile_directory()}}/cmake/CheckLayerHygiene.cmake
    python3 -m unittest tools/tests/test_scaffold.py
    python3 tools/format.py --check
    just test
