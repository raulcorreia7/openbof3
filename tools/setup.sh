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
fi

if (( ${#packages[@]} )); then
    if (( EUID != 0 )); then install=(sudo "${install[@]}"); fi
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
