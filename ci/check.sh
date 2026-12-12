#!/bin/sh
set -eu

export SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy
for compiler in g++ clang++; do
	for preset in native desktop; do
		dir="build/ci-$compiler-$preset"
		cmake --preset "$preset" -B "$dir" -DCMAKE_CXX_COMPILER="$compiler" "$@"
		cmake --build "$dir"
		ninja -C "$dir" -t commands reborn | grep -F 'app/main.cpp' | grep -q -- '-std=c++23 '
		ctest --test-dir "$dir" --output-on-failure --no-tests=error
	done
done
