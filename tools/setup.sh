#!/usr/bin/env bash
# Package installation is explicit. Normal builds only run CMake discovery.
set -euo pipefail
cd "$(dirname "$0")/.."
mode=${1:?expected doctor or setup}
preset=${2:?expected a CMake preset}
shift 2
case "$mode" in
    doctor|setup) ;;
    *) echo "Use make doctor or make setup." >&2; exit 2 ;;
esac

packages=()
install=()
os_name=$(uname -s)

print_wasm_status() {
    if command -v emcc >/dev/null && command -v emcmake >/dev/null; then
        echo "WASM toolchain: $(emcc --version | head -n 1)"
    else
        echo "WASM toolchain: not detected (optional: install emsdk for emcc/emcmake)"
    fi
}

print_windows_guidance() {
    cat <<'EOF'
Windows build setup guidance (no global environment modified):
  - MSVC + vcpkg: install Visual Studio 2022/2026 C++ workload, CMake, Ninja, Python 3, pkg-config, and vcpkg packages:
      vcpkg install spdlog glm zlib zstd lz4 simdjson opus dav1d recastnavigation sdl3 shaderc harfbuzz freetype
  - MSYS2 (ucrt64): install mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,pkgconf,python,spdlog,glm,zlib,zstd,lz4,simdjson,opus,dav1d,sdl3,shaderc,harfbuzz,freetype}
  - Set CMAKE_PREFIX_PATH and PKG_CONFIG_PATH to your vcpkg or MSYS2 prefix before configuring.
EOF
}

case "$os_name" in
    Linux)
        if [[ -f /etc/arch-release ]] && command -v pacman >/dev/null; then
            packages=(base-devel git cmake ninja pkgconf python spdlog glm zlib zstd lz4 simdjson opus dav1d recastnavigation)
            if [[ $preset != linux-sdk ]]; then
                packages+=(miniaudio libvorbis opusfile sdl3 shaderc harfbuzz freetype2)
            fi
            if [[ $preset == linux-game ]]; then packages+=(python-yaml); fi
            if missing=$(pacman -T "${packages[@]}"); then
                packages=()
            elif [[ -n $missing ]]; then
                # Respect installed providers such as zlib-ng-compat.
                mapfile -t packages <<<"$missing"
            else
                exit 1
            fi
            install=(pacman -S --needed)
        elif [[ -f /etc/debian_version ]] && command -v apt-get >/dev/null; then
            candidates=(build-essential git cmake ninja-build pkg-config python3 libspdlog-dev libglm-dev
                zlib1g-dev libzstd-dev liblz4-dev libsimdjson-dev libopus-dev libdav1d-dev librecast-dev)
            if [[ $preset != linux-sdk ]]; then
                candidates+=(libminiaudio-dev libvorbis-dev libopusfile-dev libsdl3-dev libshaderc-dev
                    libharfbuzz-dev libfreetype-dev)
            fi
            if [[ $preset == linux-game ]]; then candidates+=(python3-yaml); fi
            for package in "${candidates[@]}"; do
                if [[ $(dpkg-query -W -f='${db:Status-Status}' "$package" 2>/dev/null) != installed ]]; then
                    packages+=("$package")
                fi
            done
            install=(apt-get --no-install-recommends --no-remove --no-upgrade install)
        elif [[ -f /etc/fedora-release ]] && command -v dnf >/dev/null; then
            candidates=(gcc-c++ git cmake ninja-build pkgconf-pkg-config python3 spdlog-devel glm-devel
                zlib-devel libzstd-devel lz4-devel simdjson-devel opus-devel libdav1d-devel)
            if [[ $preset != linux-sdk ]]; then
                candidates+=(libvorbis-devel opusfile-devel SDL3-devel libshaderc-devel
                    harfbuzz-devel freetype-devel)
            fi
            if [[ $preset == linux-game ]]; then candidates+=(python3-pyyaml); fi
            for package in "${candidates[@]}"; do
                if ! rpm -q "$package" >/dev/null 2>&1; then
                    packages+=("$package")
                fi
            done
            install=(dnf install -y)
        else
            echo "Unrecognized Linux distribution; install dependencies manually (see README.md, Build requirements)."
        fi
        ;;
    Darwin)
        if command -v brew >/dev/null; then
            candidates=(cmake ninja pkg-config python spdlog glm zlib zstd lz4 simdjson opus dav1d)
            if [[ $preset != linux-sdk && $preset != macos-sdk ]]; then
                candidates+=(miniaudio libvorbis opusfile sdl3 shaderc harfbuzz freetype)
            fi
            for package in "${candidates[@]}"; do
                if ! brew list --formula "$package" >/dev/null 2>&1; then
                    packages+=("$package")
                fi
            done
            install=(brew install)
        else
            echo "Homebrew not found. Install Homebrew (https://brew.sh) or provide CMAKE_PREFIX_PATH/PKG_CONFIG_PATH." >&2
            exit 1
        fi
        ;;
    MINGW*|MSYS*|CYGWIN*)
        print_windows_guidance
        if [[ $mode == doctor ]]; then
            print_wasm_status
        fi
        exit 0
        ;;
    *)
        echo "Unsupported OS '$os_name'. See README.md, Build requirements." >&2
        exit 1
        ;;
esac

if (( ${#packages[@]} )); then
    if [[ $os_name == Linux ]] && (( EUID != 0 )); then install=(sudo "${install[@]}"); fi
    printf 'System package command for %s\n  %s\n' "$preset" "${install[*]} ${packages[*]}"
    if [[ $mode == setup ]]; then "${install[@]}" "${packages[@]}"; fi
fi

missing=()
for program in git cmake ninja pkg-config python3; do
    if ! command -v "$program" >/dev/null; then missing+=("$program"); fi
done
if (( ${#missing[@]} )); then
    echo "Missing build tools: ${missing[*]}. See README.md, Build requirements." >&2
    exit 1
fi

if [[ $mode == doctor ]]; then
    print_wasm_status
    scratch=$(mktemp -d)
    trap 'rm -rf -- "$scratch"' EXIT
    output=$scratch
else
    output="build/$preset"
fi
cmake --preset "$preset" -B "$output" "$@"
if [[ $preset == linux-game ]]; then
    cmake --build "$output" --target campaign_runtime-configure
fi
echo "Ready for make build PRESET=$preset"
