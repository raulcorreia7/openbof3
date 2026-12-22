#!/usr/bin/env python3
"""Scaffold F6-reloadable Luau mod packs and F7-reloadable GameModuleApi games."""

from __future__ import annotations

import argparse
import re
import shutil
import sys
import zlib
from pathlib import Path

SLUG_RE = re.compile(r"^[a-z0-9][a-z0-9_-]*$")
REPO_ROOT = Path(__file__).resolve().parent.parent


def validate_slug(name: str) -> str:
    """Validate a lowercase alphanumeric identifier slug with '_' or '-' separators."""
    if not SLUG_RE.fullmatch(name):
        raise ValueError(
            f"invalid identifier slug {name!r}: expected lowercase alphanumeric characters, "
            "'_' or '-', starting with a letter or digit"
        )
    return name


def to_c_ident(slug: str) -> str:
    ident = slug.replace("-", "_")
    if ident[0].isdigit():
        return f"g_{ident}"
    return ident


def to_title(slug: str) -> str:
    parts = [part for part in re.split(r"[-_]+", slug) if part]
    return " ".join(part.capitalize() for part in parts) or slug


def toml_quote(value: str) -> str:
    escaped = value.replace("\\", "\\\\").replace('"', '\\"')
    return f'"{escaped}"'


def state_magic(slug: str) -> str:
    digest = zlib.crc32(slug.encode("ascii")) & 0xFFFFFFFF
    return f"0x{digest:08X}u"


def prepare_output_dir(out_dir: Path, force: bool) -> None:
    if out_dir.exists():
        if not force:
            raise FileExistsError(
                f"destination already exists: {out_dir} (pass --force to overwrite)"
            )
        if out_dir.is_file() or out_dir.is_symlink():
            out_dir.unlink()
        else:
            shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)


def write_files(out_dir: Path, files: dict[str, str]) -> list[Path]:
    written: list[Path] = []
    for rel, content in files.items():
        path = out_dir / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8", newline="\n")
        written.append(path)
    return written


def build_mod_files(slug: str, author: str | None) -> dict[str, str]:
    ident = slug.replace("-", "_")
    title = to_title(slug)
    pack_id = f"mod.{ident}"
    item_id = f"{ident}.starter_item"
    mod_name = f"{ident}.step"

    pack_lines = [
        "[pack]",
        f"id = {toml_quote(pack_id)}",
        'version = "0.1.0"',
        'requires_sdk = "1.0.0"',
        'type = "mod"',
        f"title = {toml_quote(title)}",
    ]
    if author:
        pack_lines.append(f"author = {toml_quote(author)}")
    pack_toml = "\n".join(pack_lines) + "\n"

    data_luau = f"""--!strict
-- Stage 1a (data): declare base prototypes for {title}.

type ItemPrototype = {{
    type: "item",
    id: string,
    name: string,
    price: number,
    tier: number,
}}

type ItemPrototypeList = {{ ItemPrototype }}

local prototypes: ItemPrototypeList = {{
    {{
        type = "item",
        id = "{item_id}",
        name = "{title} Token",
        price = 25,
        tier = 1,
    }},
}}

data.extend(prototypes)
"""

    data_updates_luau = f"""--!strict
-- Stage 1b (data-updates): patch prototypes registered during Stage 1a.

assert(data.count("item") >= 1, "expected at least one item before data-updates")
assert(
    data.patch("item", "{item_id}", {{
        price = 40,
        tier = 2,
    }}),
    "failed to patch {item_id} during data-updates"
)
"""

    data_final_fixes_luau = f"""--!strict
-- Stage 1c (data-final-fixes): apply final balance and compatibility patches before freeze.

assert(data.count("item") >= 1, "expected at least one item before data-final-fixes")
assert(
    data.patch("item", "{item_id}", {{
        finalized = true,
    }}),
    "failed to patch {item_id} during data-final-fixes"
)
"""

    control_luau = f"""--!strict
-- Stage 2 (control): runtime initialization and simulation hooks for {title}.

local ticks: number = 0

local function on_step(dt: number): ()
    ticks += 1
    if ticks == 1 and dt > 0 then
        log.info("{pack_id} active")
    end
end

local item_count: number = data.count("item")
assert(item_count >= 1, "expected frozen item prototypes before control")

local marker: Entity = ecs.create()
ecs.set_transform(marker, vector.create(0, 0, 0))
local pos: vector? = ecs.get_transform(marker)
assert(pos ~= nil, "failed to read starter marker transform")

saves.set("loaded_items", tostring(item_count))
if not systems.register("Sim", "{mod_name}", on_step) then
    systems.replace("{mod_name}", on_step)
end
"""

    readme = f"""# {title} (`{pack_id}`)

Two-stage strict Luau mod pack scaffolded for F6 live hot-reload.

## Layout

| File | Stage | Purpose |
| --- | --- | --- |
| `pack.toml` | Manifest | Declares `{pack_id}`, SDK requirement, and pack type. |
| `data.luau` | Stage 1a | Registers new prototypes with `data.extend`. |
| `data-updates.luau` | Stage 1b | Patches prototypes declared during Stage 1a. |
| `data-final-fixes.luau` | Stage 1c | Applies final adjustments before prototypes freeze. |
| `control.luau` | Stage 2 | Runs after freeze; registers entities, saves, and `Sim` systems. |

## Run & Hot-Reload

```sh
build/linux-dev/bin/openbof3_headless --pack <path-to-this-dir> --ticks 120 --verify-zero-alloc
```

When loaded in the graphical client, edit any `.luau` file and press **F6** to reload the mod pack.
"""

    return {
        "pack.toml": pack_toml,
        "data.luau": data_luau,
        "data-updates.luau": data_updates_luau,
        "data-final-fixes.luau": data_final_fixes_luau,
        "control.luau": control_luau,
        "README.md": readme,
    }


def build_game_files(slug: str) -> dict[str, str]:
    ident = to_c_ident(slug)
    title = to_title(slug)
    target = f"{ident}_game"
    pack_id = f"{slug.replace('-', '_')}.tc"
    system_id = f"{slug.replace('-', '_')}.sim_step"
    magic = state_magic(slug)
    banner_upper = title.upper()

    cmake_lists = f"""cmake_minimum_required(VERSION 3.25)
project({ident}_project LANGUAGES C CXX)

find_package(OpenBOF CONFIG REQUIRED)

openbof_add_game({target} src/game.cpp PACK "${{CMAKE_CURRENT_SOURCE_DIR}}/pack")
target_compile_features({target} PRIVATE cxx_std_23)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    target_compile_options({target} PRIVATE -Wall -Wextra -Wconversion -Wsign-conversion -Werror)
endif()
"""

    game_cpp = f"""#define OPENBOF3_IMPLEMENT_GAME_MODULE
#include <openbof3/sdk/game_api.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <type_traits>

namespace {{

using f32 = float;
using f64 = double;
using u32 = decltype(GameModuleApi::struct_size);
using usize = decltype(EngineDrawList::quad_count);

constexpr u32 kStateSchemaVersion = 1u;
constexpr u32 kStateMagic = {magic};
constexpr f32 kMoveSpeed = 0.45f;
constexpr f32 kSpawnX = 0.50f;
constexpr f32 kSpawnY = 0.52f;
constexpr f32 kMinCoord = 0.08f;
constexpr f32 kMaxCoord = 0.92f;

struct GameSnapshot {{
    u32 magic = kStateMagic;
    u32 steps = 0u;
    u32 resets = 0u;
    f32 x = kSpawnX;
    f32 y = kSpawnY;
    f32 vx = 0.0f;
    f32 vy = 0.0f;
}};

struct GameState {{
    const EngineServices* services = nullptr;
    bool system_registered = false;
    GameSnapshot sim{{}};
}};

static_assert(std::is_trivially_copyable_v<GameSnapshot>);

GameState* get_state(const EngineServices* services) {{
    if (!engine_supports_play(services)) return nullptr;
    return static_cast<GameState*>(
        services->instance_storage(services->host, sizeof(GameState), alignof(GameState)));
}}

void sim_step(GameState& state, f64 dt) {{
    EngineGameInput input{{}};
    if (state.services && state.services->read_input) {{
        (void)state.services->read_input(state.services->host, &input);
    }}

    if ((input.pressed_mask & ENGINE_INPUT_CONFIRM) != 0u) {{
        state.sim.x = kSpawnX;
        state.sim.y = kSpawnY;
        state.sim.vx = 0.0f;
        state.sim.vy = 0.0f;
        ++state.sim.resets;
        ++state.sim.steps;
        return;
    }}

    f32 dx = input.move_x;
    f32 dy = input.move_y;
    if ((input.held_mask & ENGINE_INPUT_LEFT) != 0u) dx -= 1.0f;
    if ((input.held_mask & ENGINE_INPUT_RIGHT) != 0u) dx += 1.0f;
    if ((input.held_mask & ENGINE_INPUT_UP) != 0u) dy -= 1.0f;
    if ((input.held_mask & ENGINE_INPUT_DOWN) != 0u) dy += 1.0f;

    const f32 len = std::hypot(dx, dy);
    if (len > 1.0f) {{
        dx /= len;
        dy /= len;
    }}

    const f32 fdt = static_cast<f32>(dt);
    state.sim.vx = dx * kMoveSpeed;
    state.sim.vy = dy * kMoveSpeed;
    state.sim.x = std::clamp(state.sim.x + state.sim.vx * fdt, kMinCoord, kMaxCoord);
    state.sim.y = std::clamp(state.sim.y + state.sim.vy * fdt, kMinCoord, kMaxCoord);
    ++state.sim.steps;
}}

void sim_step_cb(f64 dt, void* user_data) {{
    if (!user_data) return;
    sim_step(*static_cast<GameState*>(user_data), dt);
}}

void render_frame(const EngineServices* services, const GameState& state) {{
    EngineGameInput input{{}};
    if (!services->read_input(services->host, &input) || !input.width || !input.height) return;

    std::array<EngineQuad, 4u> quads{{}};
    quads[0] = EngineQuad{{0.05f, 0.14f, 0.90f, 0.74f, EngineColor{{0.08f, 0.14f, 0.18f, 1.0f}}, 0u}};
    quads[1] = EngineQuad{{0.06f, 0.15f, 0.88f, 0.72f, EngineColor{{0.04f, 0.07f, 0.10f, 1.0f}}, 1u}};
    quads[2] = EngineQuad{{state.sim.x - 0.022f, state.sim.y - 0.032f, 0.044f, 0.064f,
                           EngineColor{{0.20f, 0.78f, 0.90f, 1.0f}}, 2u}};
    quads[3] = EngineQuad{{state.sim.x - 0.008f, state.sim.y - 0.012f, 0.016f, 0.024f,
                           EngineColor{{0.82f, 0.97f, 1.0f, 1.0f}}, 3u}};

    const EngineDrawList frame{{
        EngineColor{{0.02f, 0.04f, 0.06f, 1.0f}},
        quads.data(),
        quads.size(),
    }};
    if (!services->draw_2d(services->host, &frame)) return;
    if (!engine_supports_frame_hud(services)) return;

    std::array<EngineTriangle2D, 1u> triangles{{
        EngineTriangle2D{{
            EnginePoint2D{{state.sim.x, state.sim.y - 0.050f}},
            EnginePoint2D{{state.sim.x - 0.012f, state.sim.y - 0.034f}},
            EnginePoint2D{{state.sim.x + 0.012f, state.sim.y - 0.034f}},
            EngineColor{{1.0f, 0.84f, 0.30f, 0.95f}},
            4u,
        }},
    }};

    char steps_buf[40]{{}};
    std::snprintf(steps_buf, sizeof(steps_buf), "STEPS %u  RESETS %u", state.sim.steps, state.sim.resets);

    std::array<EngineLabel2D, 3u> labels{{
        EngineLabel2D{{0.05f, 0.04f, 0.036f, "{banner_upper}", EngineColor{{0.62f, 0.94f, 1.0f, 1.0f}}, 5u}},
        EngineLabel2D{{0.64f, 0.04f, 0.030f, steps_buf, EngineColor{{1.0f, 0.86f, 0.38f, 1.0f}}, 5u}},
        EngineLabel2D{{0.05f, 0.92f, 0.024f, "ARROWS / WASD MOVE   CONFIRM RESET   F7 RELOAD",
                      EngineColor{{0.72f, 0.84f, 0.90f, 0.90f}}, 5u}},
    }};

    const std::array<EngineCounter, 2u> counters{{
        EngineCounter{{"steps", static_cast<usize>(state.sim.steps)}},
        EngineCounter{{"resets", static_cast<usize>(state.sim.resets)}},
    }};

    const EngineFrameHud hud{{
        triangles.data(),
        triangles.size(),
        labels.data(),
        labels.size(),
        "{title}",
        "Running",
        "Arena",
        state.sim.x,
        0.0f,
        state.sim.y,
        counters.data(),
        counters.size(),
    }};
    (void)services->submit_hud(services->host, &hud);
}}

bool on_load(const EngineServices* services, bool is_reload) {{
    if (!engine_validate_services_abi(services) || !engine_supports_play(services)) return false;
    GameState* storage = get_state(services);
    if (!storage) return false;

    auto* state = new (storage) GameState{{}};
    state->services = services;
    if (!is_reload) {{
        state->sim = GameSnapshot{{}};
    }}

    if (engine_supports_system_registration(services)) {{
        if (!services->register_system(services->host, ENGINE_SIM_PHASE_SIM, "{system_id}", &sim_step_cb, state,
                                       0)) {{
            return false;
        }}
        state->system_registered = true;
    }}
    return true;
}}

void on_unload(const EngineServices*, bool) {{}}

void on_tick(const EngineServices* services, f64 dt) {{
    GameState* state = get_state(services);
    if (!state) return;
    if (!state->system_registered) {{
        sim_step(*state, dt);
    }}
}}

void on_render_extract(const EngineServices* services, f64) {{
    const GameState* state = get_state(services);
    if (!state) return;
    render_frame(services, *state);
}}

bool serialize_state(const EngineServices* services, const EngineStateWriter* writer) {{
    const GameState* state = get_state(services);
    if (!state || !writer || !writer->write) return false;
    return writer->write(writer->ctx, kStateSchemaVersion, &state->sim, sizeof(state->sim));
}}

bool deserialize_state(const EngineServices* services, const EngineStateView* view) {{
    if (!view || !view->data || view->schema_version != kStateSchemaVersion || view->size != sizeof(GameSnapshot)) {{
        return false;
    }}
    GameState* state = get_state(services);
    if (!state) return false;

    GameSnapshot snap{{}};
    std::memcpy(&snap, view->data, sizeof(snap));
    if (snap.magic != kStateMagic) return false;
    if (!std::isfinite(snap.x) || !std::isfinite(snap.y) || !std::isfinite(snap.vx) || !std::isfinite(snap.vy)) {{
        return false;
    }}
    state->sim = snap;
    return true;
}}

constexpr GameModuleApi kModuleApi{{
    ENGINE_CONTRACT_ABI_VERSION,
    static_cast<u32>(sizeof(GameModuleApi)),
    kStateSchemaVersion,
    ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE | ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER |
        ENGINE_GAME_MODULE_FLAG_RENDER_EXTRACT,
    "{pack_id}",
    "0.1.0",
    &on_load,
    nullptr,
    &on_unload,
    &on_tick,
    &on_render_extract,
    &serialize_state,
    &deserialize_state,
}};

}} // namespace

extern "C" {{

OPENBOF3_GAME_MODULE_EXPORT const GameModuleApi* engine_game_module_get_api(void) {{
    return &kModuleApi;
}}

}}
"""

    pack_toml = f"""[pack]
id = {toml_quote(pack_id)}
version = "0.1.0"
requires_sdk = "1.0.0"
type = "total_conversion"
title = {toml_quote(title)}
"""

    pack_data_luau = f"""--!strict
-- Stage 1 data declarations for {title}.

type UnitPrototype = {{
    type: "unit",
    id: string,
    speed: number,
}}

type UnitPrototypeList = {{ UnitPrototype }}

local prototypes: UnitPrototypeList = {{
    {{
        type = "unit",
        id = "entity.player",
        speed = 4.5,
    }},
}}

data.extend(prototypes)
"""

    pack_control_luau = f"""--!strict
-- Stage 2 runtime initialization for {title}.

assert(data.count("unit") >= 1, "expected at least one unit prototype before control")
local player: Entity = ecs.create()
ecs.set_transform(player, vector.create(0, 0, 0))
local pos: vector? = ecs.get_transform(player)
assert(pos ~= nil, "unexpected player transform")
log.info("{pack_id} control initialized")
"""

    readme = f"""# {title} (`{pack_id}`)

Standalone, F7-hot-reloadable game module using the flat C11 `GameModuleApi` contract.
Zero EnTT or engine-internal headers are required.

## Build against an installed OpenBOF SDK

From the engine repository root, install the SDK once:

```sh
make sdk
```

Then configure and build this project:

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/openbof/build/sdk
cmake --build build
cmake --build build --target {target}_run
```

## Hot-Reload

Launch in the graphical client with `--standalone --game build/lib{target}.so`.
Rebuild `build/` after editing `src/game.cpp` and press **F7** to reload while preserving state.
"""

    return {
        "CMakeLists.txt": cmake_lists,
        "src/game.cpp": game_cpp,
        "pack/pack.toml": pack_toml,
        "pack/data.luau": pack_data_luau,
        "pack/control.luau": pack_control_luau,
        "README.md": readme,
    }


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Scaffold OpenBOF strict Luau mod packs or flat C11 GameModuleApi games."
    )
    sub = parser.add_subparsers(dest="command", required=True)

    mod_parser = sub.add_parser(
        "mod", help="Generate an F6-hot-reloadable 2-stage strict Luau mod pack."
    )
    mod_parser.add_argument(
        "name", help="Lowercase identifier slug (letters, digits, '_', '-')."
    )
    mod_parser.add_argument(
        "--out",
        type=Path,
        default=None,
        help="Output directory (defaults to mods/<name>).",
    )
    mod_parser.add_argument(
        "--author", default=None, help="Optional author field written into pack.toml."
    )
    mod_parser.add_argument(
        "--force", action="store_true", help="Overwrite an existing output directory."
    )

    game_parser = sub.add_parser(
        "game",
        help="Generate a standalone F7-hot-reloadable GameModuleApi game project.",
    )
    game_parser.add_argument(
        "name", help="Lowercase identifier slug (letters, digits, '_', '-')."
    )
    game_parser.add_argument(
        "--out",
        type=Path,
        default=None,
        help="Output directory (defaults to games/<name>).",
    )
    game_parser.add_argument(
        "--force", action="store_true", help="Overwrite an existing output directory."
    )

    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    try:
        slug = validate_slug(args.name)
        if args.command == "mod":
            out_dir = args.out if args.out is not None else (REPO_ROOT / "mods" / slug)
            files = build_mod_files(slug, args.author)
        else:
            out_dir = args.out if args.out is not None else (REPO_ROOT / "games" / slug)
            files = build_game_files(slug)
        prepare_output_dir(out_dir, args.force)
        written = write_files(out_dir, files)
    except (ValueError, FileExistsError, OSError) as exc:
        print(f"scaffold.py: error: {exc}", file=sys.stderr)
        return 1

    print(f"Scaffolded {args.command} '{slug}' at {out_dir}")
    for path in written:
        print(f"  {path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
