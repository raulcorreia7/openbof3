# OpenBOF developer recipes wrapping CMakePresets.json and tools/scaffold.py.

set shell := ["bash", "-euo", "pipefail", "-c"]
set windows-shell := ["powershell.exe", "-NoLogo", "-Command"]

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
    cmake --build --preset linux-sandbox --target openbof_client sandbox_game -j {{jobs}}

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
    cmake --build --preset linux-sdk --target openbof_headless -j {{jobs}}
    cmake --install build/linux-sdk --component GameSDK --prefix "{{justfile_directory()}}/build/sdk"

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

# Run fast static checks, scaffolder tests, and the linux-dev test suite.
check: hygiene
    cmake -DSELF_TEST=1 -P "{{justfile_directory()}}/cmake/Lint.cmake"
    python3 -m unittest tools/tests/test_scaffold.py
    cmake -DCHECK=1 -P "{{justfile_directory()}}/cmake/Format.cmake"
    just test
