# Coding style and interface hygiene

Style, naming, and boundary rules for OpenBOF. Code formatting and static checks are enforced by
[`.clang-format`](../.clang-format), [`.clang-tidy`](../.clang-tidy),
[`rules/ast-grep/`](../rules/ast-grep/),
[`cmake/CheckLayerHygiene.cmake`](../cmake/CheckLayerHygiene.cmake), and
[`cmake/CheckDependencyGraph.cmake`](../cmake/CheckDependencyGraph.cmake).

## Interfaces and layer boundaries

Dependencies flow strictly downward through the layer graph owned by
[`cmake/CheckDependencyGraph.cmake`](../cmake/CheckDependencyGraph.cmake):

```text
engine/core -> engine/sim -> engine/rhi, engine/client -> sdk/ -> games/
```

The portable `engine/core/` layer provides modular targets (`engine_scalars`, `engine_paths`,
`engine_primitives`, `engine_io`, `engine_archive`, `engine_core`), while `engine/platform/` owns
OS adapters (`engine_platform_os`, `engine_platform`, `engine_platform_host`) under per-OS folders
with flat namespaces:

- `core`, `io`, `platform`, `rhi`, `slang`, `audio`, `media`, `anim`, `physics`, `nav`, `sim`,
  `client`
- `bof3::{retail,data,l10n}` strictly inside `games/bof3/`
- `sdk`, `openbof` in `sdk/`

- Keep public interfaces shallow and implementations deep. Pass explicit inputs and outputs instead
  of reaching into ambient state or hidden globals.
- Check include direction and link dependencies together. Keep retail formats, texture selection
  and game rules in the game layer. Pass generic handles and descriptors to the engine. Resolve
  real textures through the existing importer and VFS before considering a placeholder.
- Favor flat composition over deep inheritance hierarchies and use narrow, swappable interfaces at
  backend seams (`engine/rhi`, platform, audio).
- Group related private state or service pointers into segregated nested domain structs (for
  example `SimRuntime`, `Client`, and `sdk::HostServices`) and versioned sub-table pointers instead
  of wide flat member lists.
- Model lifecycle and mode transitions with explicit state (`enum class State` or `std::variant`
  with validated transition functions) instead of scattered booleans, flags, or stacked
  conditionals.
- Use strict typed interfaces, ABIs, and arguments; prefer clear data structures over clever code
  unless profiling shows a measurable gain; and normalize edge cases at the seam so callers run one
  uniform main path (for example `client::ViewportProjection` handles any positive finite aspect
  ratio with one widescreen-aware formula).
- Keep hot-path data contiguous and data-oriented, and avoid heap allocation in steady-state
  simulation, render, and real-time audio callbacks.
- Use the versioned C11 ABI in `sdk/abi/` across the dynamically loaded game module boundary.
  Keep C++ adapters on their own side. Exchange plain data, opaque handles and C callbacks.
  Keep C++ containers, exceptions, object layouts and engine-private state within their owner.
- Document the owner and lifetime of every borrowed buffer, handle and callback. Pair transferred
  resources with a release operation from the allocating module. Check version and available
  structure size before reading optional fields. Test compatibility with the existing C consumer.
- Do not link `engine_client`, `libSDL3`, or `bof3_importer` into `engine_sim`, `game.so`, or
  `host_headless`.
- Keep every public header self-contained; verify with `make headers`.

## C++ engine and Rust tool boundary

Rust is allowed at the application and tool layer (CLIs, editors, tools); everything below that
layer is C++ exposing a C ABI (for cross-language/FFI/plugin consumers) or C++ ABI (for native C++
consumers).

- Do not re-own engine runtime logic in Rust.
- Do not add Rust toolchains, crates, or build dependencies to `engine/` or `sdk/`.
- Version C ABI structs with `abi_version` and `struct_size` instead of `V1` or `V2` struct
  suffixes (`rules/ast-grep/no-version-suffix-api.yml`).
- Preserve C11 types and layouts in public C headers (`sdk/ffi/ffi.h` v1,
  `sdk/abi/game_api_abi.h` v1, `sdk/abi/mount_provider.h` v1, `sdk/abi/game_api.h`,
  `engine/core/audio_synth.h`) and keep `openbof_ffi`, `openbof_ffi.pc`, `OpenBOF::FFI`,
  `Engine::Headless`, `engine_game_sdk`, and `engine::game_abi` stable.

## Naming and prefix policy

Drop unnecessary project, game, and Hungarian prefixes (`bof3`, `C*`, `id*`) on generic `engine/`,
`sdk/`, and `cmake/` code so those layers stay reusable across any game.

- Reserve `bof3_` targets and `bof3::` namespaces strictly for `games/bof3/`, using natural domain
  namespaces such as `bof3::domain::scenario` instead of cryptic PS1 `sys/` folders.
- Never place game-specific tokens inside `engine/` paths, sources, headers, or CMake files
  (`cmake/CheckLayerHygiene.cmake`).
- Use the zero-dependency module contract `<contract/game_module.hpp>` (`namespace contract`,
  re-exported as `<sdk/contract.hpp>` in `namespace sdk`) and `core::HeapAlloc`, `core::HeapFree`,
  and `core::PurgeHeapMemory` in `<engine/core/memory/arena.hpp>`. Do not use `Engine*` or
  `ENGINE_*` prefixes in C++ code; keep C11 `extern "C"` ABI headers compatible for C11 and Rust
  consumers.
- Enforce naming, prefix, namespace, and layer boundaries with the five AST rules in
  `rules/ast-grep/`: `natural-naming.yml`, `no-engine-prefix-in-cpp.yml`,
  `canonical-namespaces.yml`, `strict-layer-includes.yml`, and `cross-layer-namespaces.yml`.
- Use `engine::warnings`, `engine::test_main`, `host_headless`, `host_desktop`
  (`OUTPUT_NAME openbof`), `sdk::sdk_*`, `benchmarks`, `engine_layer_hygiene`, and
  `engine_dependency_graph` for shared infrastructure.

## Functions, types, files, and arguments

- **Functions and methods:** use `PascalCase` starting with an action verb (`LoadFile`,
  `ParseManifest`, `ValidatePack`, `BuildIndex`, `ApplyDamage`, `ClearBuffer`, `WriteSnapshot`,
  `RenderFrame`). Use `Is`, `Has`, or `Can` for boolean queries. Avoid vague names such as
  `Handle`, `Process`, `DoWork`, `Manager`, `Helper`, or `Util`. C11 ABI exports (`openbof_*`,
  `engine_game_*`, `engine_load_*`, `bof3_open_session`), `main`, operators, ADL customization
  points (`swap`, `begin`, `end`, `tag_invoke`, `format_as`), and STL-contract container methods
  remain exempt.
- **Types and enums:** use `PascalCase` (for example `SoundWorld`, `PrototypeRegistry`, `CmdKind`).
  Scoped enum constants also use `PascalCase`.
- **Acronyms:** write acronyms in UPPERCASE inside `PascalCase` types and functions (`UI`, `IO`,
  `API`, `ABI`, `GPU`, `CPU`, `SPU`, `HUD`, `JSON`, `TOML`, `URL`, `HTTP`, `PNG`, `VRAM`, `VFS`,
  `SHA256`, `UTF8`, `ID`). Suffixes matching `prefixId` (such as `StrId` or `ActionId`) remain
  acceptable. Keep acronyms lowercase in namespaces and `snake_case` identifiers.
- **Constants and no magic numbers:** use `kCamelCase` (for example `kReverbDelayFrames`,
  `kItemStride`). Replace every non-trivial numeric, hex, bitmask, offset, threshold, or capacity
  literal with a clear, named, typed `constexpr` constant, `enum class`, or `offsetof` instead of
  inline literals.
- **Members, locals, and parameters:** use `m_lower_case` for private and protected fields (for
  example `m_sample_rate`, `m_voices`). Public fields, parameters, and local variables use
  `lower_case`.
- **Macros:** use `UPPER_CASE`.
- **Files:** use `snake_case` matching the single domain concept the file owns.
- **Scalars and vocabulary:** include `<engine/core/scalars.hpp>` (or
  `games/bof3/assets/schema/types.hpp` in `games/bof3/`) and use `u8`..`u64`, `i8`..`i64`, `usize`,
  `isize`, `uptr`, `f32`, `f64`, `Str`, `StrView`, `Span`, and `MutSpan` instead of raw `uint32_t`
  or `size_t` in C++ code (`rules/ast-grep/no-raw-scalars.yml`). Keep standard C types in C11
  headers. Keep `engine/core/math.hpp` as the clean GLM vocabulary seam.
- **Hot-path containers:** use `ankerl::unordered_dense` on hot paths and `yyjson` for JSON
  parsing; never use `std::any` (`rules/ast-grep/no-std-any.yml`) or node-based
  `std::unordered_map` on hot paths (`rules/ast-grep/hot-path-dense-maps.yml`).
- **PlayStation limits and numeric widths:** keep C++ gameplay uncapped; do not hardcode original
  PlayStation array sizes or `999`/`9999999` literals in `games/bof3/`
  (`rules/ast-grep/no-retail-caps-in-game-cpp.yml`). Compute in modern wide native types (`f32`,
  `f64`, `i64`, dynamic containers) unless bit-exact original behavior is explicitly required (for
  example `--vanilla` or hardware SPU formats).

## Early checks and profiling

- Catch defects at the earliest cheap gate: compile warnings (`-Werror`),
  `all_verify_interface_header_sets`, `make hygiene`, `ast-grep`, `clang-tidy`, unit tests, and
  ASan/UBSan/TSan.
- Measure hot paths with `benchmarks` or profilers before optimizing, and keep verified numbers
  tied to their benchmark configuration and commit.
- Normalize edge cases into one main path rather than accumulating special-case branches.

## Formatting and static analysis

- **C/C++ formatting (`.clang-format`):** LLVM base, 4-space indent, no tabs, 120-column limit,
  left-aligned pointers and references, `Attach` braces, regrouped sorted includes
  (`<engine|openbof|bof3|content/...>`, quoted local headers, system headers).
- **C/C++ linting (`.clang-tidy`):** `WarningsAsErrors: "*"` across `engine/`, `sdk/`, `games/`,
  `benchmarks/`, and `tests/`, excluding `third_party/`. Fix warnings in source rather than
  weakening `.clang-tidy`. Add a narrow inline `NOLINT` with rationale only where an external C11
  ABI prevents changing the code.
- **Luau, Python, and docs:** strict Luau (`--!strict`, named type aliases, `stylua.toml`), `ruff`
  for Python, and `dprint` for Markdown, JSON, and TOML.
- **Toolchains and dependencies:** target current C++23 compilers, linkers, and pinned libraries
  (Clang 22/23 or GCC 15/16, `mold` or `lld`) where compatible with SteamOS glibc 2.41 and without
  adding unnecessary bloat. Reuse libraries already in the repository before hand-rolling code or
  adding a new dependency; add a new library only when it is clearly better.
- **Portable SIMD:** never pass `-march`, `-mtune`, or `-mavx*` build flags
  (`cmake/CheckLayerHygiene.cmake`). Use runtime dispatch via Google Highway, or
  `<SDL3/SDL_cpuinfo.h>` inside allowed SDL adapters (`engine/client/`, `engine/rhi/sdl_gpu/`),
  instead of hand-rolled CPUID on measurable audio or pixel hot paths.

## Isolating platform code and `#ifdef` usage

Isolate platform, vendor, and optional-backend switches inside dedicated adapter subfolders or
narrow translation units (`dynlib_posix.cpp` / `dynlib_win32.cpp`, `arena_vm_posix.cpp` /
`arena_vm_win32.cpp`, `sdl_gpu/`, `sdl_stream.cpp`, `platform/`). Avoid `#ifdef` branches inside
core simulation logic, public domain headers, or hot loops.

## File decomposition and complexity limits

- Keep each file focused on one cohesive responsibility. Extend the existing implementation and
  its regression suite before adding files. Remove superseded paths and redundant wrappers while
  preserving distinct test cases. Follow the
  [native tooling rules](../AGENTS.md#workspace-branches-and-engineering-rules)
  before introducing a helper script or build step.
- Target a soft cyclomatic complexity of `CCN <= 15` for ordinary functions and helpers, with a
  strict hard ceiling of `CCN < 25` (`lizard -C 24 -w engine hosts sdk games --exclude '*/tests/*'`)
  reserved for genuinely complex state machines, binary codecs, parsers, and dispatchers. Split
  large functions along domain boundaries rather than introducing pass-through wrappers.
- Place tests strictly under the owning module's `tests/` directory, shared game fixtures in
  `games/bof3/tests/fixtures/`, cross-module property tests in `tests/properties/`, and benchmarks
  in `benchmarks/`.

## `SlotMap` and `SimRuntime` data layout

OpenBOF uses explicit value types and generational handles instead of an entity-component system:

- **`core::memory::SlotMap` for handle-addressed records:** Store long-lived domain objects in
  `core::memory::SlotMap` ([`engine/core/memory/slot_map.hpp`](../engine/core/memory/slot_map.hpp))
  with strongly typed 64-bit generational `SlotHandle` keys and contiguous storage.
- **`sim::SimRuntime` for per-instance services:** Keep `EventBus`, `core::MemoryContext`,
  `RulePipelineRegistry`, `PhaseScheduler`, `ModSaveStore`, `HostBridge`, and optional
  `PhysicsWorld` inside `sim::SimRuntime` ([`engine/sim/runtime.hpp`](../engine/sim/runtime.hpp))
  rather than globals or singletons.
- **Explicit mutation and events:** Mutate domain state through owning methods and emit typed
  events on `EventQueue` / `EventBus` at phase boundaries instead of relying on implicit reflection
  hooks.
- **Plain value types in game systems:** Define game-side scalar aliases in
  [`games/bof3/assets/schema/types.hpp`](../games/bof3/assets/schema/types.hpp) and keep
  per-instance `ModBag` extensions explicit.

## Comments and documentation

- Explain durable contracts, invariants, rationale, and non-obvious ABI rules. Do not narrate
  visible code mechanics or delivery history.
- Keep one source of truth per fact; link to the owning config or document instead of copying
  rules.
- Write headings in sentence case, describe current behavior, and avoid em dashes, en dashes, or
  double-hyphen separators.

## Verification commands

Follow the [mandatory verification gate](../AGENTS.md#mandatory-verification-gate) and
[proof requirements for every pull request](../AGENTS.md#proof-for-every-pull-request).

Run from the repository root with your pinned toolchain on `PATH`:

```sh
make format CHECK=1
make hygiene
make check-fast
make lint PRESET=linux-dev
make headers
python3 tools/check_docs.py
python3 tools/check_luau.py
```
