# Coding style and interface hygiene

Normative style, naming, and boundary rules for `openbof3`. Code formatting and static checks are enforced by [`.clang-format`](../.clang-format), [`.clang-tidy`](../.clang-tidy), [`rules/ast-grep/`](../rules/ast-grep/), [`cmake/CheckLayerHygiene.cmake`](../cmake/CheckLayerHygiene.cmake), and [`cmake/CheckDependencyGraph.cmake`](../cmake/CheckDependencyGraph.cmake).

## Interfaces and layer boundaries

Dependencies flow strictly downward through the layer DAG owned by [`cmake/CheckDependencyGraph.cmake`](../cmake/CheckDependencyGraph.cmake):

```text
engine/base -> engine/sim -> engine/rhi, engine/slang, engine/client -> sdk/ -> games/
```

The unified `engine/base/` layer provides modular targets (`engine_scalars`, `engine_paths`, `engine_primitives`, `engine_io`, `engine_archive`, `engine_platform`, `engine_base`) with flat idTech-style namespaces:

- `core`, `io`, `platform`, `rhi`, `slang`, `audio`, `media`, `anim`, `physics`, `nav`, `sim`, `client`
- `bof3::{retail,data,l10n}` strictly inside `games/bof3/`
- `openbof`, `openbof::modding` in `sdk/`

Guidelines:

- Keep public interfaces shallow and implementations deep. Pass explicit inputs and outputs instead of reaching into ambient state or hidden globals.
- Favor flat composition over deep inheritance hierarchies and use narrow, swappable interfaces at backend seams (`engine/rhi`, `engine/slang`, platform, audio).
- Group related private state or service pointers into segregated nested domain structs (for example `SimWorld`, `Client`, and `openbof::HostServices`) and versioned sub-table pointers instead of wide flat member lists.
- Model lifecycle and mode transitions with explicit state (`enum class State` or `std::variant` with validated transition functions) instead of scattered booleans, flags, or stacked conditionals.
- Use strict typed interfaces, ABIs, and arguments; prefer clear data structures over clever code unless profiling shows a measurable gain; and normalize edge cases at the seam so callers run one uniform main path (for example `client::ViewportProjection` handles any positive finite aspect ratio with one Hor+ formula).
- Keep hot-path data contiguous and data-oriented, and avoid heap allocation in steady-state simulation, render, and real-time audio callbacks.
- Keep game modules dynamically loaded (`game.{so,dylib,dll}`) behind pure C11 or declared SDK contracts. Do not link `engine_client`, `libSDL3`, or `bof3_importer` into `engine_sim`, `game.so`, or `openbof_headless`.
- Keep every public header self-contained; verify with `cmake --build --preset linux-debug --target all_verify_interface_header_sets`.

## Authoritative engine and Rust FFI boundary

Rust is allowed at the application/consumer layer (CLIs, editors, tools); everything below the application layer is C++ exposing a C ABI (for cross-language/FFI/plugin consumers) or C++ ABI (for native C++ consumers).

- Do not re-own engine runtime logic in Rust.
- Do not add Rust toolchains, crates, or build dependencies to `engine/` or `sdk/`.
- Version C ABI structs with `abi_version` and `struct_size` instead of `V1` or `V2` struct suffixes (`rules/ast-grep/no-version-suffix-api.yml`).
- Preserve C11 types and layouts in public C headers (`sdk/ffi/include/openbof/ffi.h` v2, `sdk/ffi/include/openbof/editor_host.h` v1, `sdk/abi/include/engine/sim/game_api_abi.h` v1, `sdk/abi/include/openbof/sdk/game_api.h`, `engine/base/include/engine/base/audio_synth.h`) and keep `openbof_ffi`, `openbof_ffi.pc`, `OpenBOF::FFI`, `OpenBOF::Headless`, `openbof_game_sdk`, and `engine::game_abi` stable.

## Naming and prefix policy

Drop unnecessary project, game, and Hungarian prefixes (`bof3`, `openbof3`, `C*`, `id*`) on generic `engine/`, `sdk/`, and `cmake/` code so those layers stay reusable across any game.

- Reserve `bof3_` targets and `bof3::` namespaces strictly for `games/bof3/`, using natural domain namespaces such as `bof3::domain::scenario` instead of cryptic PS1 `sys/` folders.
- Never place `bof3` or `openbof3` tokens inside `engine/` paths, sources, headers, or CMake files (`cmake/CheckLayerHygiene.cmake`).
- Use the zero-dependency module contract `<contract/game_module.hpp>` (`namespace contract`, re-exported as `<openbof/contract.hpp>` in `namespace openbof`) and `core::HeapAlloc`, `core::HeapFree`, and `core::PurgeHeapMemory` in `<engine/base/containers/arena.hpp>`. Do not use `Engine*` or `ENGINE_*` prefixes in C++ code; keep C11 `extern "C"` ABI headers compatible for C11 and Rust consumers.
- Enforce naming, prefix, namespace, and layer boundaries with the five AST rules in `rules/ast-grep/`: `natural-naming.yml`, `no-engine-prefix-in-cpp.yml`, `canonical-namespaces.yml`, `strict-layer-includes.yml`, and `cross-layer-namespaces.yml`.
- Use `engine::warnings`, `engine::test_main`, `openbof_headless`, `openbof_client` (`OUTPUT_NAME openbof`), `openbof::sdk_*`, `openbof_benchmarks`, `openbof_layer_hygiene`, and `openbof_dependency_graph` for shared infrastructure.

## Functions, types, files, and arguments

- **Functions and methods:** use `PascalCase` starting with an action verb (`LoadFile`, `ParseManifest`, `ValidatePack`, `BuildIndex`, `ApplyDamage`, `ClearBuffer`, `WriteSnapshot`, `RenderFrame`). Use `Is`, `Has`, or `Can` for boolean queries. Avoid vague names such as `Handle`, `Process`, `DoWork`, `Manager`, `Helper`, or `Util`. C11 ABI exports (`openbof_*`, `engine_game_*`, `engine_load_*`, `bof3_open_session`), `main`, operators, ADL customization points (`swap`, `begin`, `end`, `tag_invoke`, `format_as`), and STL-contract container methods remain exempt.
- **Types and enums:** use `PascalCase` (for example `SoundWorld`, `PrototypeRegistry`, `CmdKind`). Scoped enum constants also use `PascalCase`.
- **Acronyms:** write acronyms in UPPERCASE inside `PascalCase` types and functions (`UI`, `IO`, `API`, `ABI`, `GPU`, `CPU`, `SPU`, `HUD`, `JSON`, `TOML`, `URL`, `HTTP`, `PNG`, `VRAM`, `VFS`, `SHA256`, `UTF8`, `ID`). Suffixes matching `prefixId` (such as `StrId` or `ActionId`) remain acceptable. Keep acronyms lowercase in namespaces and `snake_case` identifiers.
- **Constants and no magic numbers:** use `kCamelCase` (for example `kReverbDelayFrames`, `kItemStride`). Replace every non-trivial numeric, hex, bitmask, offset, threshold, or capacity literal with a clear, named, typed `constexpr` constant, `enum class`, or `offsetof` instead of inline literals.
- **Members, locals, and parameters:** use `m_lower_case` for private and protected fields (for example `m_sample_rate`, `m_voices`). Public fields, parameters, and local variables use `lower_case`.
- **Macros:** use `UPPER_CASE`.
- **Files:** use `snake_case` matching the single domain concept the file owns.
- **Scalars and vocabulary:** include `<engine/base/scalars.hpp>` (or `<bof3/types.hpp>` in `games/bof3/`) and use `u8`..`u64`, `i8`..`i64`, `usize`, `isize`, `uptr`, `f32`, `f64`, `Str`, `StrView`, `Span`, and `MutSpan` instead of raw `uint32_t` or `size_t` in C++ code (`rules/ast-grep/no-raw-scalars.yml`). Keep standard C types in C11 headers. Keep `engine/base/math.hpp` as the clean GLM vocabulary seam.
- **Hot-path containers:** use `ankerl::unordered_dense` on hot paths and `simdjson` for JSON parsing; never use `std::any` (`rules/ast-grep/no-std-any.yml`) or node-based `std::unordered_map` on hot paths (`rules/ast-grep/hot-path-dense-maps.yml`).
- **Retail caps and numeric widths:** keep C++ gameplay uncapped; do not hardcode classic PS1 array sizes or `999`/`9999999` literals in `games/bof3/include/` or `games/bof3/src/` (`rules/ast-grep/no-retail-caps-in-game-cpp.yml`). Compute in modern wide native types (`f32`, `f64`, `i64`, dynamic containers) unless bit-exact retail parity is explicitly required (for example `--vanilla` or hardware SPU formats).

## Shift-left and empirical engineering principles

- Catch defects at the earliest cheap gate: compile warnings (`-Werror`), `all_verify_interface_header_sets`, `make hygiene`, `ast-grep`, `clang-tidy`, unit tests, and ASan/UBSan/TSan.
- Measure hot paths with `openbof_benchmarks` or profilers before optimizing, and keep verified numbers tied to their benchmark configuration and commit.
- Normalize edge cases into one main path rather than accumulating special-case branches.

## Formatting and static analysis

- **C/C++ formatting (`.clang-format`):** LLVM base, 4-space indent, no tabs, 120-column limit, left-aligned pointers and references, `Attach` braces, regrouped sorted includes (`<engine|openbof|bof3|content/...>`, quoted local headers, system headers).
- **C/C++ linting (`.clang-tidy`):** `WarningsAsErrors: "*"` across `engine/`, `sdk/`, `games/`, `benchmarks/`, and `tests/`, excluding `third_party/`. Fix warnings in source rather than weakening `.clang-tidy`. Add a narrow inline `NOLINT` with rationale only where an external C11 ABI prevents changing the code.
- **Luau, Python, and docs:** strict Luau (`--!strict`, named type aliases, `stylua.toml`), `ruff` for Python, and `dprint` for Markdown, JSON, and TOML.
- **Toolchains and dependencies:** target current C++23 compilers, linkers, and pinned libraries (Clang 22/23 or GCC 15/16, `mold` or `lld`) where compatible with SteamOS glibc 2.41 and without adding unnecessary bloat. Reuse libraries already in the repository before hand-rolling code or adding a new dependency; add a new library only when it is clearly better.
- **Portable SIMD:** never pass `-march`, `-mtune`, or `-mavx*` build flags (`cmake/CheckLayerHygiene.cmake`). Use runtime dispatch via Google Highway, or `<SDL3/SDL_cpuinfo.h>` inside allowed SDL adapters (`engine/client/`, `engine/rhi/src/sdl_gpu/`), instead of hand-rolled CPUID on measurable audio or pixel hot paths.

## Backend-subfolder quarantine and minimal `#ifdef` policy

Isolate platform, vendor, and optional-backend switches inside dedicated adapter subfolders or narrow translation units (`dynlib_posix.cpp` / `dynlib_win32.cpp`, `arena_vm_posix.cpp` / `arena_vm_win32.cpp`, `sdl_gpu/`, `sdl_stream.cpp`, `platform/`). Avoid `#ifdef` branches inside core simulation logic, public domain headers, or hot loops.

## File decomposition and complexity limits

- Keep each file focused on one cohesive responsibility.
- Target a soft cyclomatic complexity of `CCN <= 15` for ordinary functions and helpers, with a strict hard ceiling of `CCN < 25` (`lizard -C 24 -w engine hosts sdk games --exclude '*/tests/*'`) reserved for genuinely complex state machines, binary codecs, parsers, and dispatchers. Split large functions along domain boundaries rather than introducing pass-through wrappers.
- Place tests strictly under the owning module's `tests/` directory, shared game fixtures in `games/bof3/tests/fixtures/`, cross-module property tests in `tests/properties/`, and benchmarks in `benchmarks/`.

## EnTT 4.0 modeling and usage

The repository vendors EnTT 4.0.0 under `third_party/entt/` with `ENTT_ID_TYPE=std::uint64_t` (`cmake/Vendors.cmake`). Follow these rules when writing ECS code:

- **Views vs groups:** default to `registry.view<...>()` for normal queries. Reserve owning `registry.group<...>()` for measured, dense hot loops that own their component layout without conflicting with other groups (for example the 100k `Transform` + `Velocity` benchmark in `benchmarks/ecs.cpp`).
- **Explicit driving storage:** when iteration order matters or a specific pool is smaller/sorted, call `view.use<T>()` instead of relying on pool-size heuristics (for example `propagate_transforms` in `engine/sim/src/world/hierarchy.cpp` sorts `Parent` by ascending depth and drives `view<const Parent, const Transform>()` with `use<const Parent>()`).
- **Direct storage hoisting:** outside per-entity loops, hoist `registry.storage<T>()` once (`std::as_const(registry).storage<T>()` when you want a nullable pointer without creating missing pools), then use `contains(e)` and `get(e)` instead of repeated `try_get` / `emplace_or_replace` calls.
- **`patch` vs raw reference:** use `registry.patch<T>(e, fn)` or `registry.replace<T>(e, ...)` whenever `on_update<T>` listeners or reactive storages must observe a change. Mutating a raw reference skips update signals (for example `SimWorld` wires `on_update<Parent>` to `mark_hierarchy_dirty` in `engine/sim/src/world/world.cpp`).
- **`entt::reactive` over deprecated `entt::observer`:** use `entt::reactive` storages through `engine/sim/include/engine/sim/reactive.hpp` (`reactive_storage`, `observe_construct<T>`, `observe_update<T>`, `observe_destroy<T>`), iterate read-only batches via `std::as_const(reactive).view<const T>()` (EnTT 4.0's non-const `view<const T>()` in `mixin.hpp` selects a const registry pointer overload), and call `.clear()` after draining each batch.
- **`entt::sparse_set` paging:** back entity-keyed auxiliary byte pools with paged `entt::sparse_set` (`entt::deletion_policy::swap_and_pop`) instead of hash maps to avoid hashing overhead and preserve entity-version safety (see `DynamicPodStorage` in `engine/sim/src/world/dynamic_pod_storage.cpp`).
- **`registry.ctx()` for world state:** store per-registry metadata such as `sim::HierarchyState` in `registry.ctx()` instead of globals or side maps, and guard standalone `entt::registry` callers that do not bind `SimWorld` signals.
- **`in_place_delete` trade-offs:** leave pools on default `swap_and_pop` for dense contiguous iteration and sorting. Opt into `in_place_delete` only when pointer stability across erasures is required, because tombstones prevent `registry.sort<T>()` until compacted.
- **Do not store views:** construct views on the stack inside the system or function that iterates them; do not persist `entt::basic_view` instances across frames or structural mutations.

## Comments and documentation

- Explain durable contracts, invariants, rationale, and non-obvious ABI rules. Do not narrate visible code mechanics or delivery history.
- Keep one source of truth per fact; link to the owning config or document instead of copying rules.
- Write headings in sentence case, describe current behavior, and avoid em dashes, en dashes, or double-hyphen dashes.

## Verification commands

Run from the repository root with your pinned toolchain on `PATH`:

```sh
make format CHECK=1
make hygiene
make check-fast
make lint PRESET=linux-debug
cmake --build --preset linux-debug --target all_verify_interface_header_sets
python3 tools/check_docs.py
python3 tools/check_luau.py
```

Equivalent `justfile` recipes (`just format 1`, `just hygiene`, `just check-fast`, `just lint`, `just check`) wrap the same cross-platform CMake scripts and tools.
