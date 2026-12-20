#!/bin/bash
set -euo pipefail

build=build/athena-sdk
cmake -S sdk -B "$build" -G Ninja
ctest --test-dir "$build" --output-on-failure
cmake --install "$build" --component GameSDK --prefix "$build/package"
tar -C "$build/package" -czf "${ATHENA_OUTPUT:?Set ATHENA_OUTPUT to the SDK archive path}" include share
