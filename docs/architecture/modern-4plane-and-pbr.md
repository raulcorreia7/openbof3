# Modern 4-plane architecture, hybrid 3D shadows, and tangent-space PBR

OpenBOF separates game data, headless simulation, modding policy, and presentation into four strict
one-way planes backed by `bof3::view`, `ModernGameSession`, and the game-agnostic Slang 2026 module
`engine/client/shaders/slang/shadow_map_pbr.slang`. Plane 4 never mutates simulation state, never
links GPU drivers or `bof3-decomp`, and honors a single `EnhancementPolicy` switch so `--vanilla`
disables every non-retail extension simultaneously.

## 4-plane architecture

Dependencies flow strictly downward from `ModernGameSession` through the four planes and into the
flat C11 SDK ABI (`sdk::HostServiceTable`):

```mermaid
flowchart LR
    P1["Plane 1: PrototypeCatalog, i18n, SpriteExtensionRegistry"] --> P2["Plane 2: Headless Sim (sim_rules, sim_party, sim_world, sim_battle, sim_minigames, sim_field)"]
    P3["Plane 3: EnhancementPolicy, LuauHost, RulePipelineRegistry"] --> P2
    P2 --> P4["Plane 4: Read-only bof3::view (SceneProjector, ShadowProjector, AudioUiProjector)"]
    P1 --> P4
    P3 --> P4
    P4 --> ABI["Flat C11 sdk/abi PODs (RenderServiceTable, AudioServiceTable, UIServiceTable)"]
```

| Plane                     | Targets and modules                                                                                                   | Responsibility and boundary                                                                                                                                                                                                                                                                                   |
| ------------------------- | --------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Plane 1 (Data)            | `bof3::data` (`games/bof3/data/`), `core::i18n`, `modding::SpriteExtensionRegistry`                                   | Compiles user-supplied retail disc assets at runtime into append-only tombstoned `PrototypeCatalog` records with deterministic SHA-256 digests and layered UTF-8/CJK localization. Zero retail bytes ship in Git.                                                                                             |
| Plane 2 (Simulation)      | `bof3::sim_rules`, `bof3::sim_party`, `bof3::sim_world`, `bof3::sim_battle`, `bof3::sim_minigames`, `bof3::sim_field` | Deterministic fixed-60 Hz C++23 simulation covering combat/progression rules, party/shop/camp/`.mcr` save projection, pushdown `PhaseStack`, i18n `DialogueStepper`, world map/boat/desert, boss AI, spell pipelines, fishing, fairy village, field movement, camera, SlotMap actors, and `SCENA00..SCENA19`. |
| Plane 3 (Policy and Mods) | `bof3::view::EnhancementPolicy`, `sim::LuauHost`, `sim::SimRuntime`                                                   | Single source of truth synchronizing `Classic1to1` vs `UnlockedModern` limits, Luau rule/event hooks, i18n activation, sprite composition, lighting, shadows, and UI overlays under one flag set.                                                                                                             |
| Plane 4 (View Adapter)    | `bof3::view` (`games/bof3/view/{scene_projector,shadow_projector,audio_ui_projector,modern_game_session}.{hpp,cpp}`)  | Pure `const` read-only adapter projecting simulation snapshots into `sdk::CameraView`, `sdk::SceneEnvironment`, `sdk::MeshDraw`, `sdk::SpriteDraw`, `sdk::DrawMeta`, `sdk::LocalLight`, `sdk::ShadowCaster`, `sdk::SoundCue`, and immutable `UiViewSnapshot` PODs.                                            |

`ModernGameSession` composes all four planes with:

- Fixed 60 Hz deterministic stepping (`Step` and Fiedler fixed-dt `AdvanceTime` clamped to `0.25 s`).
- Pure `const` read-only `Render(alpha, viewport_w, viewport_h)` supporting smooth 60/120/144 Hz
  sub-tick interpolation with immediate `cut_epoch` snapping on camera cuts and area warps.
- Per-tick `OracleAttestationHook` emitting deterministic SHA-256 state digests across every phase.
- Lossless `.mcr` save/load round-trips via `ExportSaveImage` and `ImportSaveImage`.

## Option D hybrid 3D shadow contract

`bof3::view::ShadowProjector` and `engine/client/shaders/slang/shadow_map_pbr.slang` implement an
Option D hybrid shadow system combining cascaded 3D shadow maps with analytic grounded contact AO:

1. **Cascaded and orthographic 3D shadow map frustums:**
   - Splits camera depth across 1 to 4 cascades (default 3) using the Practical Split Scheme
     (`lambda = 0.65`) with smooth blend margins at cascade boundaries.
   - Snaps every cascade's light-space orthographic origin to exact multiples of `texel_world_size`
     (`snapLightSpaceTexel`) so camera motion causes zero shadow edge swimming.
   - Computes receiver normal-offset bias scaled by cascade `texel_world_size`
     (`computeReceiverNormalOffset`) plus clamped slope-scaled depth bias
     (`computeSlopeScaledDepthBias`) to eliminate self-shadow acne on slopes and stairs.
   - Supports tent-weighted 3x3 PCF (`sampleShadowPcf3x3`) and 12-tap rotated Poisson-disk PCF
     (`sampleShadowPcfPoisson12`) built over `__target_switch` portable 2x2 depth gathers
     (`OpImageGather` on Vulkan 1.1 SPIR-V, clamped `Load` fallback on WGSL/Metal/DXIL).
   - Emits both 3D area geometry occluders (`AreaShadowOccluder`) and light-facing unified
     alpha-cutout billboard shadow casters (`BillboardShadowCaster`) covering composite
     `SpriteComposition` layers whose `inherit_shadow` flag is enabled.
2. **Analytic 3D capsule and contact AO primitives:**
   - Emits `sdk::ShadowCaster` capsules (`evaluateCapsuleContactAo`) for every visible actor,
     flagging grounded feet (`sdk::kShadowCasterFlagGrounded`) and attenuating alpha exponentially
     as actors jump off support geometry.
   - Automatically engages a low-GPU Fishing fallback (`using_fishing_capsule_fallback = true`) in
     `GamePhase::Fishing` or when `low_gpu_fishing_fallback` is set, omitting heavy shadow cascades
     while retaining crisp contact AO capsules.
3. **Data-driven painted-oval suppression and `--vanilla` bypass:**
   - `PaintedOvalSuppressionRule` hides legacy painted floor ovals when modern Option D shadows are
     active.
   - Under `kVanillaPolicy`, `ShadowProjector` emits zero cascades, zero billboard casters, zero
     occluders, zero capsules, and leaves authentic painted floor ovals untouched.

## Tangent-space PBR `ISurfaceMaterial` contract

`SceneProjector` computes orthonormal MikkTSpace-style per-vertex tangents with handedness sign
(`PbrVertexTangent`: `|N| = |T| = |B| = 1`, `N . T = N . B = T . B = 0`, `B = w * cross(N, T)` with
`w in {-1, +1}`). `engine/client/shaders/slang/shadow_map_pbr.slang` consumes those frames through
the generic Slang 2026 interface `ISurfaceMaterial` (`evaluateSurfacePbrShadowed<M : ISurfaceMaterial>`):

| Material type                  | Shader struct             | Physical behavior and color invariants                                                                                                                                                                                                                      |
| ------------------------------ | ------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Standard PBR terrain and props | `StandardPbrMaterial`     | sRGB-to-linear albedo, handedness-preserving TBN normal decoding, ORM (`AO`, `Roughness`, `Metalness`), Tokuyoshi-Kaplanyan specular AA, Height-Correlated Smith GGX with Kulla-Conty multi-scatter compensation, Disney Burley diffuse, linear HDR output. |
| Raw and broken Chrysm crystals | `CrystalFacetMaterial`    | Strictly passive non-emissive dielectric (`emissive = 0`, `metalness = 0`, `NO_BLOOM`, `IOR = 1.54`, crisp Fresnel sheen modulated strictly by incident light) preserving vivid amethyst-violet hue (`260..295 deg`, zero white washout).                   |
| Dragon Genes                   | `ReactiveGemMaterial`     | Subtle reactive hue-locked emission (`evalHueLockedEmission`, intensity capped at `<= 0.45`) preserving dominant chromaticity ratio without white blowout, paired with a bounded secondary accent `sdk::LocalLight`.                                        |
| Pixel-art sprite billboards    | `SpriteBillboardMaterial` | Camera-facing upright hemisphere billboard normals (`ComputeBillboardLightingNormal`), soft wrap diffuse, and unified `composeCooperativeLighting` Actor Pigment Protection preserving hand-inked outlines.                                                 |

### White-balanced color parity

Both `SceneProjector` and `shadow_map_pbr.slang` default to white-balanced neutral ambient and sun
RGB (`<= 0.04` max channel deviation from neutral white) with zero clear-weather fog density
(`weather_intensity = 0.0`, `kClearWeatherFogDensity = 0.0`). Enhanced mode adds 3D shadow and PBR
depth without recoloring the authentic PlayStation palette.

## Implementation gap tracker

| Capability                                              | Current status                                                                                                       | Remaining integration work                                                                                                                                                            |
| ------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 4-plane `ModernGameSession` and `bof3::view` projectors | Implemented and verified across all 11 phases (`bof3_view_modern_tests`, zero-disc and `BOF3_DISC`).                 | Wire `ModernGameSession` as an optional direct runtime backend alongside the legacy bridge inside `game.so`.                                                                          |
| `shadow_map_pbr.slang` module and `ISurfaceMaterial`    | Implemented, `__target_switch` portable, validated with `slangc` + `spirv-opt` + `spirv-val --target-env vulkan1.1`. | Add a dedicated multi-cascade depth-only shadow atlas pass and tangent vertex stream binding in `engine/client/render/` to drive live GPU frames from `ShadowCascadeFrustum` uploads. |
| Analytic 3D capsules and painted-oval suppression       | Emitted over flat C11 `sdk::SubmitShadowCasters` with Fishing low-GPU fallback and strict `--vanilla` bypass.        | Connect data-driven per-area painted-oval rule manifests from cooked packs into `ShadowProjector::AddOvalSuppressionRule`.                                                            |
| Audio and live i18n UI snapshot projection              | Maps `AudioCue`/`FishingAudioCue` to `sdk::AudioServiceTable` and projects UTF-8/CJK `UiViewSnapshot` PODs.          | Stream live `UiViewSnapshot` bindings directly into RmlUi documents when running the pure 4-plane session in `host_desktop`.                                                          |

## Fresh-clone reproducible verification gate

Every check below runs cleanly on a fresh clone with zero retail files required. Supply your own
USA PlayStation disc image or extracted disc directory via `BOF3_DISC` to include the real-disc
differential oracle pass.

```sh
# 1. Configure, build (zero warnings), and run the full headless CTest suite
cmake --preset linux-dev
cmake --build --preset linux-dev -j 8
ctest --preset linux-dev -j 4 --output-on-failure

# 2. Optional real-disc 4-plane differential verification (supply your own disc path)
BOF3_DISC="/path/to/your/disc" build/linux-dev/tests/bof3_view_modern_tests

# 3. Validate Slang 2026 shaders and shadow_map_pbr.slang against Vulkan 1.1 SPIR-V
cmake --build --preset linux-dev --target slang_shaders -j 4
slangc -std 2026 -profile spirv_1_3 -target spirv -emit-spirv-directly -fvk-use-entrypoint-name \
  -entry shadowMapPbrMain -stage fragment -I engine/client/shaders/slang \
  engine/client/shaders/slang/shadow_map_pbr.slang -o build/linux-dev/shadow_map_pbr.spv
spirv-val --target-env vulkan1.1 build/linux-dev/shadow_map_pbr.spv

# 4. Run layer hygiene, dependency graph, docs, static analysis, and dead-code gates
cmake -DROOT=. -P cmake/CheckLayerHygiene.cmake
python3 tools/check_docs.py
ast-grep scan
ripwire . --dead-code
git diff --check
```

## One-command visual preview capture

To capture matched before (`--vanilla`) and after (enhanced) screenshots from your own disc without
hardcoding local paths in scripts or commits:

```sh
BOF3_DISC="/path/to/your/disc" build/linux-dev/bin/openbof \
  --disc "$BOF3_DISC" --widescreen on --preset balanced --frames 240 --screenshot captures/after.png

BOF3_DISC="/path/to/your/disc" build/linux-dev/bin/openbof \
  --disc "$BOF3_DISC" --vanilla --frames 240 --screenshot captures/before-vanilla.png
```
