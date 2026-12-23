# OpenBOF behavioral port plan

Players can finish the original campaign, save, reopen it, and replace assets, rules, or systems through public pack and scripting contracts. The native C++23 module (`game.so`) owns simulation state inside its EnTT `v4.0.0` `SimWorld`, and the optional retail importer (`bof3_importer.so`) reads user-supplied disc data.

**Current status.** The [ledger](../rewrite_leaves.json) records **974/974 Unit/Decoder and 5/974 Interactive Playable** across 50 families. See the [launch guide](../../README.md#play-on-linux) to build and run on Linux.

## Delivery backlog

| Work                       | Available now                                                                                                                                                                                                     | Next acceptance check                                                                                                        |
| -------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------- |
| Reference and verification | Six recordings cover the opening, combat, world travel, saves, defeat, and Continue. `bof3_client_retail_boot` verifies opening frames, menus, Dauna Mine, camera rotation, and panning.                          | Extend end-to-end automated playthrough recordings across every chapter and ending with strict pixel and audio verification. |
| Engine and SDK             | The [build graph](../architecture/subsystems.md#layer-dependency-graph) enforces DAG isolation. Independent C and C++ games run over the single flat C11 `GameModuleApi` / `EngineServices` contract.             | Verify installed SDK consumers across additional platforms and hardware drivers.                                             |
| Content and formats        | Loose and packed assets share `AsyncVFS`. The importer validates typed EMI replacements and dialogue packs with localized `locales/` layers.                                                                      | Replace remaining fixed disc lookups with logical cooked pack records and verify identical behavior from cooked packs alone. |
| Modding                    | Two-stage strict Luau packs (`data.luau`, `data-updates.luau`, `data-final-fixes.luau`, `control.luau`), 16 zero-alloc rule pipelines, `F6` reload, `F10` mod menu, and `--dev-mode` / `--editor` live workspace. | Connect remaining mod save migrations and verify live rule overrides across later chapters.                                  |
| Presentation and media     | Native `SDL_GPU` renderer with Hor+ widescreen camera, six output filters, built-in STR/MDEC movie decoding, WebM (AV1+Opus) support, and companion brightmap/tonemap helpers.                                    | Wire live GPU tone-mapping shader passes and calibrate HDR swapchain output on physical displays.                            |
| Progression and saves      | Uncapped 64-bit stats, dynamic party/inventory containers, and versioned `io::SaveArchive` containers with PS1 memory card import/export helpers.                                                                 | Exercise expanded caps across full chapter saves and reject lossy exports before overwriting a card image.                   |
| Platform delivery          | Linux headless and graphical hosts pass full unit, integration, ASan/UBSan, and TSan suites. Portable consumers run under Wine and Node. Android ARM64 builds compile-only.                                       | Verify native Windows, macOS, and Android device execution and packaging.                                                    |
| Expansions and DLC         | Deferred until full campaign parity verification completes.                                                                                                                                                       | Deliver expansions and add-ons solely through public pack and SDK contracts.                                                 |

## Architecture ownership

Solid edges show active runtime modules. Dashed edges show optional mod packs.

```mermaid
flowchart TD
    Host["openbof client"] -->|input and fixed ticks| World["SimWorld and GameHost"]
    Host -->|optional disc import| Importer["bof3_importer"]
    Importer -->|ContentPackage| Bridge["HostBridge"]
    World -->|GameModuleApi / EngineServices| Game["game.so"]
    Game -->|read input, VFS, render, audio, UI| Bridge
    Bridge -->|draw lists and media requests| Client["SDL_GPU or null RHI and client audio"]
    Mods["Ordered packs and strict Luau"] -.->|frozen data and rule pipelines| Game
```

| Owner                                                                                                  | Contract                                                                                                                                                                  | Check before changing                                                                                           |
| ------------------------------------------------------------------------------------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------- |
| [Client](../../engine/hosts/client/main.cpp) and [GameHost](../../engine/sim/src/module/game_host.cpp) | Own SDL events, fixed ticks, profiles, devices, and module lifetime. Each module owns its internal ECS.                                                                   | Render twice without advancing simulation. Run standalone modules with no disc. Reject incompatible ABI tables. |
| [Game module](../../games/bof3/src/world/world_lifecycle.cpp)                                          | Store per-world state inside `GameContext` on the module's `SimWorld` and drive gameplay via stateless C++23 systems and typed `components.hpp` / `events.hpp`.           | Run two worlds with different inputs, destroy one, and confirm the survivor advances unchanged.                 |
| Module ABI contract                                                                                    | Validate [flat `GameModuleApi` and `EngineServices` ABI tables](../../sdk/abi/include/engine/sim/game_api_abi.h). Never cross the DSO boundary with EnTT or STL.          | Release borrows, jobs, and callbacks before unloading the library. Verify unmap via `IsLibraryMapped`.          |
| Importer and [SDK loader](../../sdk/modding/src/loader/mod_loader.cpp)                                 | Convert disc formats to typed records, preserving hashes, IDs, dependencies, and schema versions. Keep retail decoders strictly inside `content/retail/` and `importer/`. | Reject incomplete sources and broken references before publication. Retain the previous generation on failure.  |

## Delivery order and verification

1. **Establish a repeatable reference:** Use [`games/bof3/tools/replay.py`](../../games/bof3/tools/replay.py) offline `--preflight` and `--audit` alongside [`games/bof3/tests/retail_boot_and_dauna.py`](../../games/bof3/tests/retail_boot_and_dauna.py).
2. **Transfer full campaign coverage:** Walk through every chapter, battle, activity, branch, ending, and cold Continue in the real interactive client while maintaining unit parity and strict pixel/audio comparisons.
3. **Award [interactive credit](../REWRITE.md):** Record interactive parity only after real client execution, automated end-to-end coverage, inspected captures, and matching unit parity.
4. **Run static checks:** `make format CHECK=1`, `make hygiene`, `make lint PRESET=linux-debug`, `make test PRESET=linux-debug`, and `make test PRESET=linux-dev-gpu`.
