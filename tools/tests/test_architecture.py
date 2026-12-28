"""Check the real directory filters in addition to the ast-grep rule examples."""

import json
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def _resolve_ast_grep() -> str | None:
    return shutil.which("ast-grep") or shutil.which("sg")


class ArchitectureTests(unittest.TestCase):
    def test_scoped_diagnostics(self):
        scanner = _resolve_ast_grep()
        self.assertIsNotNone(scanner, "ast-grep is required for architecture tests")
        # A rule parse failure or an unrelated diagnostic must not satisfy a rejection.
        rejected = {
            "engine/core/value.cpp": ("std::any x;", "no-std-any"),
            "engine/sim/world/world.cpp": (
                "std::unordered_map<int,int> m;",
                "hot-path-dense-maps",
            ),
            "sdk/abi/abi.h": (
                "struct GameApiV1 {};",
                "no-version-suffix-api",
            ),
            "games/bof3/party.hpp": (
                "std::array<i32, 3> party;",
                "no-retail-caps-in-game-cpp",
            ),
            "games/sample/src/module.cpp": (
                "auto load = &dlopen;",
                "no-platform-calls",
            ),
            "engine/sim/display.cpp": (
                "auto ticks = &SDL_GetTicks;",
                "no-sdl-symbols",
            ),
            "engine/client/system.hpp": (
                "SDL_Window *w;",
                "no-sdl-symbols",
            ),
            "hosts/headless/context.cpp": (
                "SDL_GPUDevice *d;",
                "no-sdl-symbols",
            ),
            "engine/sim/stream.inc": (
                "std::ifstream input;",
                "no-direct-file-process-calls",
            ),
            "engine/sim/loader.cpp": (
                'void f(){ std::filesystem::exists("x"); }',
                "no-direct-file-process-calls",
            ),
            "engine/modding/runtime/mod_loader.cpp": (
                "std::filesystem::path p;",
                "no-direct-file-process-calls",
            ),
            "engine/modding/package/package.cpp": (
                "#include <fstream>",
                "no-direct-file-process-calls",
            ),
            "engine/modding/host/package_host.cpp": (
                "void f(){ std::system(cmd); }",
                "no-process-spawn",
            ),
            "engine/sim/state.cpp": (
                "auto t = std::chrono::steady_clock::now();",
                "no-nondeterministic-time-random",
            ),
            "engine/core/sound.hpp": (
                "namespace sound = client;",
                "no-simulation-upward-references",
            ),
            "engine/client/audio/audio.cpp": (
                "void SoundWorld::render_audio_frames() noexcept { auto* p=new int; }",
                "no-rt-audio-heap-blocking",
            ),
            "engine/modding/runtime/test.c": (
                "void f(){ SDL_GetTicks(); }",
                "no-sdl-symbols",
            ),
            "games/sample/generated/raw.cpp": (
                "std::uint32_t value;",
                "no-raw-scalars",
            ),
            "benchmarks/measure.cc": ("std::int64_t ticks;", "no-raw-scalars"),
            "games/bof3/party_age.hpp": ("unsigned age;", "gameplay-scalars"),
            "games/bof3/systems/field/encounters.cpp": (
                "int hits;",
                "gameplay-scalars",
            ),
            "engine/core/clock.hpp": (
                "std::uint64_t ticks;",
                "no-raw-scalars",
            ),
            "games/bof3/assets/formats/abilities.hpp": (
                "std::uint8_t value;",
                "no-raw-scalars",
            ),
            "engine/core/dynlib_posix.cpp": (
                "auto load = &dlopen;",
                "no-platform-calls",
            ),
            "engine/core/leak.cpp": (
                'const char *hero = "Ryu";',
                "no-game-leaks-in-engine",
            ),
            "engine/sim/bof3_leak.hpp": (
                "struct PsxHeader {};",
                "no-game-leaks-in-engine",
            ),
            "games/bof3/importer/battle.hpp": (
                "uint16_t value;",
                "no-raw-scalars",
            ),
            "tests/properties/gameplay.cpp": (
                "size_t count = 0;",
                "no-raw-scalars",
            ),
            "games/bof3/src/world/bad.cpp": (
                "EngineCamera cam{};",
                "no-engine-prefix-in-cpp",
            ),
            "engine/sim/bad_prefix.cpp": (
                "class EngineCache {};",
                "natural-naming",
            ),
            "engine/core/bad_ns.hpp": (
                "namespace color_detail {}",
                "canonical-namespaces",
            ),
            "sdk/abi/bad_inc.hpp": (
                "#include <vector>",
                "strict-layer-includes-abi",
            ),
            "games/bof3/src/bad_inc.cpp": (
                "#include <engine/client/platform.hpp>",
                "strict-layer-includes-games",
            ),
            "games/bof3/src/bad_ns_ref.cpp": (
                "client::Device* dev = nullptr;",
                "cross-layer-namespaces-games",
            ),
            "engine/sim/bad_ns_ref.cpp": (
                "sdk::HostServices s{};",
                "cross-layer-namespaces-engine",
            ),
            "sdk/abi/bad_ns_ref.cpp": (
                "bof3::Game* g = nullptr;",
                "cross-layer-namespaces-sdk",
            ),
        }
        accepted = {
            "engine/modding/host/package_host.hpp": (
                "void load(const std::filesystem::path& path);"
            ),
            "engine/platform/sdl/window.cpp": "SDL_Window *window;",
            "engine/rhi/sdl_gpu/commands.cpp": "auto ticks = &SDL_GetTicks;",
            "engine/platform/posix/dynlib.cpp": "auto load = &dlopen;",
            "engine/platform/fs/adapter.cpp": "std::ifstream input;",
            "games/sample/simulation.hpp": 'const char *name = "SDL_GPU";',
            "engine/core/scalars.hpp": "using u32 = std::uint32_t;",
            "engine/core/audio_synth.h": "uint32_t frames;",
            "sdk/abi/game_api.h": "uint32_t abi_version;",
            "third_party/example/raw.cpp": "std::uint32_t value;",
            "engine/sample/note.cpp": (
                '// std::uint32_t unchanged\nconst char *note = "std::int64_t size_t";'
            ),
            "games/sample/src/alias.cpp": "u32 value = 0;",
            "engine/core/hero.cpp": 'const char *hero = "Hero";',
            "sdk/abi/ok.hpp": "#include <engine/sim/game_api_abi.h>",
            "games/bof3/src/ok_contract.cpp": "sdk::CameraView cam{};",
            "engine/sim/ok_abi.cpp": "contract::CameraView cam{};",
            "engine/sim/ok_coord.cpp": "class FooCoordinator {};",
        }
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            shutil.copyfile(ROOT / "sgconfig.yml", root / "sgconfig.yml")
            shutil.copytree(ROOT / "rules", root / "rules")
            samples = accepted | {p: text for p, (text, _) in rejected.items()}
            for path, snippet in samples.items():
                fixture = root / path
                fixture.parent.mkdir(parents=True, exist_ok=True)
                fixture.write_text(snippet + "\n", encoding="utf-8")
            proc = subprocess.run(
                [scanner, "scan", "--config", "sgconfig.yml", "--json=compact"],
                cwd=root,
                capture_output=True,
                text=True,
                check=False,
            )
        self.assertEqual(proc.returncode, 1, proc.stderr)
        actual = {
            (Path(d["file"]).as_posix(), d["ruleId"]) for d in json.loads(proc.stdout)
        }
        self.assertEqual(actual, {(p, rule) for p, (_, rule) in rejected.items()})


if __name__ == "__main__":
    unittest.main()
