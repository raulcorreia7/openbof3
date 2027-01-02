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

## Hybrid shadow contract

`bof3::view::ShadowProjector` and `engine/client/shaders/slang/shadow_map_pbr.slang` implement a
hybrid shadow system combining cascaded 3D shadow maps with analytic grounded contact AO:

1. **Shadow map frusta**
   - Splits camera depth across 1 to 4 cascades (default 3) using the Practical Split Scheme
     (`lambda = 0.65`) with smooth blend margins at cascade boundaries.
   - Snaps every cascade's light-space orthographic origin to exact multiples of `texel_world_size`
     (`snapLightSpaceTexel`) to reduce shadow movement during a camera pan.
   - Computes receiver normal-offset bias scaled by cascade `texel_world_size`
     (`computeReceiverNormalOffset`) plus clamped slope-scaled depth bias
     (`computeSlopeScaledDepthBias`) to limit self-shadow artifacts on slopes and stairs.
   - Supports tent-weighted 3x3 PCF (`sampleShadowPcf3x3`) and 12-tap rotated Poisson-disk PCF
     (`sampleShadowPcfPoisson12`) built over `__target_switch` portable 2x2 depth gathers
     (`OpImageGather` on Vulkan 1.1 SPIR-V, clamped `Load` fallback on WGSL/Metal/DXIL).
   - Emits both 3D area geometry occluders (`AreaShadowOccluder`) and light-facing unified
     alpha-cutout billboard shadow casters (`BillboardShadowCaster`) covering composite
     `SpriteComposition` layers whose `inherit_shadow` flag is enabled.
2. **Contact shadows**
   - Emits `sdk::ShadowCaster` capsules (`evaluateCapsuleContactAo`) for every visible actor,
     flagging grounded feet (`sdk::kShadowCasterFlagGrounded`) and attenuating alpha exponentially
     as actors jump off support geometry.
   - Automatically engages a low-GPU Fishing fallback (`using_fishing_capsule_fallback = true`) in
     `GamePhase::Fishing` or when `low_gpu_fishing_fallback` is set, omitting heavy shadow cascades
     while retaining crisp contact AO capsules.
3. **Data-driven painted-oval suppression and `--vanilla` bypass**
   - `PaintedOvalSuppressionRule` hides legacy painted floor ovals when modern shadows are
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

### Field water

The campaign and direct module identify water from the original texture page, palette, blend mode
and tile coordinates in [the field atlas](../../games/bof3/data/field_atlas.hpp). The sea writes
depth. Rivers, fountains and wakes keep their authored blend order. Animated tiles retain the
game's frame timing.

Desktop `video.water_effects` controls the ripple strength. The shader varies brightness with
world position on 3D surfaces and texture coordinates on projected quads. It scales all three
color channels together and never samples nearby scenery or the HUD. The browser uses two
directional waves at mesh vertices. Setting water effects to off preserves the disc animation.
A dry frame needs no extra lighting pass for this setting.

## Select the game module

The campaign and the native authoring module share one host and the same C11 service tables. A
running instance owns one game module. The campaign uses `game.so` to run the existing scripts,
timing, overlays and disc reads. The optional [direct module](../../games/bof3/view/game_module.cpp)
uses `game_modern.so` to inspect mounted fields and exercise encounters through `ModernGameSession`.
Its preview commands select a starting state. Campaign progression and authored preview state have
different save formats.

| Goal                                  | Entry point                               | Check                                                                                                                                           |
| ------------------------------------- | ----------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------- |
| Follow the campaign                   | `--game build/linux-dev/lib/game.so`      | Replay the input log with a mounted source. Compare phase, area, game tick, position, RNG and state after each tick.                            |
| Walk a field                          | `dev game preview_area 24 10`             | Compare `dev game status` before and after `right 60`. The leader starts at a walkable cell near the entrance.                                  |
| Inspect the mine opening              | `dev game preview_area 24 10 opening`     | Use `none 266` to inspect the camera pan, the miners and the layered crystal. This route stops at the scripted event wait.                      |
| Inspect a battle                      | `dev game preview_battle 75 198 2 86 777` | `dev game battle_status` returns the actors and stats. Advance the command cursor and confirm to resolve the action.                            |
| Build the direct module independently | `-DENGINE_BUILD_BOF3_DECOMP=OFF`          | Build `bof3_modern_game`. The module needs the catalog and field formats. Its dynamic dependencies exclude the campaign, importer and renderer. |
| Script browser playback               | [Web host](../../hosts/web/main.cpp)      | Check the correlated result, fallback flag, exact ticks and pixels from a mounted image.                                                        |

A field request resolves and validates the catalog row, sprite, map bundle and projected geometry
before replacing the live area. The initial mine camera and the `opening` route use the scripted
entrance at (99, 12). The map blocks movement there. A free preview searches nearby for a clear
footprint. Other maps prefer a walkable cell near the center with room to move past nearby actors.
A rejected request leaves the previous view intact. Check the reply before labeling a capture.

### Edit a mounted field

Call `field_info` on the direct module after `preview_area`. Append the returned `cells` and
`models` arrays, then request `field_info OFFSET` with the returned `next` offset until it is
zero. Coordinates use field cells. The player and tile centers lie on integer X and Z.
Each cell lists its four heights in top-left, top-right, bottom-left and bottom-right order,
plus the map code and grid slot. Slot zero has no base floor. Model IDs identify placements
within this area. Several placements can share a `modelIndex`. Names describe matched
fixtures or placement roles. The model record also reports the byte length of its setup
script and the number of visibility conditions.

After the first render, the editor uses the field camera and viewport for both commands
below. Viewport coordinates run from (0, 0) at top left to (1, 1) at bottom right.

- `field_pick X Y` tests the visible field meshes, including alpha cutouts. A model hit
  returns its placement `id`, the hit `triangle` and its closest `vertex`. Floor hits return
  `x` and `z`. A miss or blocking wall returns an empty object. Actors do not block picking.
- `field_project X Y Z [MODEL_ID]` projects the world-space origin and positive unit axis
  endpoints as `origin`, `x`, `y` and `z` pairs. Actor boxes and optional placement `bounds`
  use left, top, right, bottom order. Each actor has a `party` flag. Other actors include
  NPCs and sprite-based scenery. A clipped axis returns an empty object.

- `field_camera X Z` focuses the view on a cell or fractional position inside the map without
  moving the player or changing saved state. `field_camera reset` restores the live camera.
  Entering a battle, loading a field or restoring state clears the focus.
- `field_height X Z Y` sets the first corner height in eighths of a cell. It translates all four
  corners together, preserving slopes and moving collision with the rendered floor.
- `field_model ID X Y Z YAW SCALE` sets an absolute placement in field coordinates. Yaw uses
  degrees and scale runs from 0.125 to 8. The module rebuilds the mounted model with its
  original texture coordinates, panel guard and tint.

### Edit model vertices

`field_geometry ID [OFFSET]` inspects one placement. Append each page of `vertices` and
`triangles` using the returned `next` offset until it reaches zero. Triangle indices refer
to the complete vertex list. Vertex IDs follow the source geometry and stay stable during
edits. Vertices at identical source positions move together across texture seams. Each
face keeps its own UVs and shading.

The vertex record contains world coordinates `x`, `y`, `z`, the current `local` and original
`original` positions in model space, and the normalized viewport pair `screen`. The latter
is null before the first render or outside the camera depth range.

- `field_vertex ID VERTEX X Y Z` moves the point to an absolute world position.
- `field_vertex ID VERTEX local X Y Z` uses model space. Each local coordinate must stay
  between -128 and 128 cells. Both forms return the updated vertex record.
- `field_vertex ID VERTEX reset` restores one point. `field_vertex ID reset` restores the
  entire shape. Both keep the current placement transform.

Model and vertex edits rebuild only the affected draws, including normals, tangents and
bounds. Height edits stage a replacement area. A failed edit leaves the previous preview
intact. The source disc stays read-only. Loading an area or restoring game state clears
unsaved preview edits and reapplies [selected field mods](../MODDING.md#load-studio-field-edits).
The mounted game supplies the original mesh and textures.

### Inspect a battle

The battle command takes an area, enemy, party member, ability and seed. For the example above,
use `down 1`, `none 1` and `confirm 1` to cast, then inspect `dev game battle_status`. The direct
preview uses the mounted battlefield when the encounter identifies an unambiguous arena and
the actors have suitable terrain beneath their feet. Other formations retain the preview floor.

The direct preview keeps the field camera heading and uses mounted battle positions when
available. Disable [Camera Lock](client.md) to use the alternate side view.

## Preserve intent across rendering backends

An area, actor or effect keeps its owner from decode to submission. The engine consumes geometry,
materials, camera transforms, lights and screen-space UI. Game-specific page, CLUT, UV and
scenario predicates belong in the adapter that understands them.

- [Terrain](../../games/bof3/view/scene_terrain.cpp) shares static buffers across frames. Animated
  geometry resolves the active tile and condition set. UV changes can also rotate tangent frames.
  Retain the old buffers until every draw using them finishes.
- [Field fixtures](../../games/bof3/view/field_fixtures.hpp) match authored sources. Multiple faces
  can describe one fixture. Verify visibility and deduplicate by owner before assigning energy.
  Keep a painted highlight unlit when the source has no evidence of a light.
- [Spell recipes](../../games/bof3/view/spell_visuals.hpp) separate the cast from its light and
  travel. A resolver can keep the final visible target for a lethal impact. A missed action or an
  actor that never casts supplies no new hit. Clear transient effects before the next tick.
- [Campaign scene submission](../../games/bof3/bridge/video/scene_emitter.cpp) preserves usable
  projected depth. For a screen-space target that cannot reach the floor at its supplied depth,
  test the center ray against tagged opaque terrain. Keep the original depth on a miss. Never
  snap the caster to the target or take an overlay as ground.
- Weather uses the live camera. Scripted movement can lock player controls while the view moves.
  Real menus and paused frames must preserve particle age and position. Project the light and its
  particle through the same viewport.
- Suppress painted shadow slots only when the host accepts replacement casters. Preserve them on
  hosts without that capability. Keep unsupported UI primitives in the native draw order. RmlUi
  replaces verified foreground tiles only after the current page, dimensions, textures, clip
  bounds and bindings agree. Test with the replacement removed to prove the document contributed.

### Lessons from remaster work

[Stephen Kick describes KEX as a host for existing game code](https://developer.microsoft.com/en-us/games/articles/2025/07/art-of-the-remaster-nightdive-studios-video-game-preservation/).
[The engineers describe routing Doom 64 input through a platform API and graphics through the KEX rendering interface](https://www.shacknews.com/article/141664/the-story-of-nightdive-studios?page=9).
For OpenBOF, this places device handling and graphics backends in the host and preserves gameplay
observations as tests of both the adapter and the direct session.

[The Quake II rerelease exposes a versioned game API and a small client game module](https://github.com/id-Software/quake2-rerelease-dll).
OpenBOF uses the same separation of responsibilities for scriptable presentation. Use the existing
[mod and asset interfaces](modding-and-assets.md) for user-controlled behavior. Introduce a new
service only when the host needs to offer a capability to multiple games. Keep disc offsets, guest
memory limits and original sector timing inside the campaign path. Direct projection and mod assets
use owned buffers and explicit budgets.

## Verify the result

Run the development tests offscreen. Set `BOF3_DISC` to your own supported disc source for the
mounted cases. Without it, fixture tests still run but cannot establish campaign fidelity.

```sh
export SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy
cmake --preset linux-dev
cmake --build --preset linux-dev -j 8
ctest --preset linux-dev -j 4 --output-on-failure
```

With the same environment, capture the direct module on Linux from the repository root.

```sh
mkdir -p build/field-check/save
printf 'dev game status\nnone 2 build/field-check/start.png\ndev game preview_area 9\nnone 2 build/field-check/field.png\n' |
  build/linux-dev/bin/openbof --offscreen --mute --dev-mode --capture-only \
    --pack games/bof3/packs/base --disc "$BOF3_DISC" --game build/linux-dev/lib/game_modern.so \
    --save-dir build/field-check/save
```

For an effect change, replay identical input on the vanilla, previous and current builds. Compare
the same in-game ticks at the same camera pose and aspect. For a light, add a control with only
its energy disabled and measure the difference on nearby surfaces, distant geometry and the HUD.
Check motion across the full effect, including the first frame after it ends. Interpret an unchanged
frame alongside the submitted intensity, depth and coverage. A submitted light can still miss the
visible geometry or contribute less than one output level.
