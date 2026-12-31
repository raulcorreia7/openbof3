## Summary

- State what changed and why in 2 to 5 concise bullets.

## Links

- Related issue, RFC, or tracking milestone:
- Visual preview gallery (`bof3-previews`):

## How to reproduce

- Steps and command flags to reproduce the change or bugfix locally (never include local machine paths).

## How to contribute

- Note open follow-ups, test extension points, or review focus areas.

## Visual Proof

Required for every visual, rendering, shader, lighting, shadow, water, spell, sprite, UI, or asset change. Remove this section only for strictly non-visual changes.

- [ ] Matched before/after proofs are published in `bof3-previews` with verified HTTP 200 raw URLs.
- [ ] Stills are lossless WebP with matched 2x detail crops where relevant.
- [ ] Video clips are compact `>= 1280x720` `+faststart` H.264/AAC MP4 (`<= 3.5 MB`) using original engine `--audio-out` audio only (never synthetic audio; `-an` only if genuinely silent).
- [ ] Zero GIFs or bloated raw captures are embedded.

## Verification

- [ ] `cmake --preset linux-dev && cmake --build --preset linux-dev` passes with zero warnings.
- [ ] `ctest --preset linux-dev --output-on-failure` passes 100%.
- [ ] `slang_shaders` compiles and passes `spirv-val --target-env vulkan1.1`.
- [ ] `cmake -DROOT=. -P cmake/CheckLayerHygiene.cmake` and `cmake -P cmake/CheckDependencyGraph.cmake` pass cleanly.
- [ ] `clang-format`, `python3 tools/check_luau.py`, `python3 tools/check_docs.py`, `ast-grep scan`, and `git diff --check` pass cleanly.
- [ ] Web TypeScript strict typecheck and tests pass cleanly (`web/`).
