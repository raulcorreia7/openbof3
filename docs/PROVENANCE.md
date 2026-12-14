# OpenBOF3 Source Provenance

Initial unified `openbof3/` tree (`decision-006`) populated from read-only local repositories and verified pinned upstream dependencies:

| Destination | Source | Commit / Tag | Hash / License |
|---|---|---|---|
| `engine/foundation/`, `third_party/libzip/`, `docs/notices/libzip.txt` | `libs/` | `9d17397fc4` (`main`) | libzip `1.12.1` (BSD-3-Clause, `docs/notices/libzip.txt`) |
| `engine/core/` (`clock.hpp`, `clock.cpp`, `tests/clock.cpp`) | `engine/` | `74dd43d` (`main`) | Internal OpenBOF3 seed |
| `sdk/content/` | `content/` | `e93cecb` (`main`) | Internal OpenBOF3 seed (deprecated `bof3/` compat shims removed) |
| `third_party/entt/`, `docs/notices/entt.txt` | `https://codeload.github.com/skypjack/entt/tar.gz/85c6bba014049b5de8fad49d25424df2f1f6a8c1` | `v4.0.0` (`85c6bba014049b5de8fad49d25424df2f1f6a8c1`) | Archive SHA-256 `1160aaa50e9f28dc0e250079d6bc507e1566a9ee6db5f4f968a29d357ef17a00`, MIT (`docs/notices/entt.txt`) |
| `third_party/tomlplusplus/`, `docs/notices/tomlplusplus.txt` | `port/third_party/tomlplusplus/` | `f01322e6168e5f64474dd2168ba52837d28726b4` | Tree SHA-256 `2c704241b011512c9b07d824c738415696c74f65ffaf13376f72d4c8927c1130`, MIT (`docs/notices/tomlplusplus.txt`) |
| `third_party/luau/`, `docs/notices/luau.txt` | `port/third_party/luau/` | `0.750` | Archive SHA-256 `a9606cd79527923a1c9fb05678e81bee8fa4b3acc7e15085b965ebfbec2bf99c`, Tree SHA-256 `013d6e22745c9e2810b6bfa46dc3990d1ac732099442c13aade79638a92a18ac`, MIT (`docs/notices/luau.txt`) |
