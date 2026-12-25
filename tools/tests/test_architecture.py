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
            "engine/base/src/value.cpp": ("std::any x;", "no-std-any"),
            "engine/sim/src/world.cpp": (
                "std::unordered_map<int,int> m;",
                "hot-path-dense-maps",
            ),
            "sdk/abi/include/example/abi.h": (
                "struct GameApiV1 {};",
                "no-version-suffix-api",
            ),
            "games/bof3/include/party.hpp": (
                "std::array<i32, 3> party;",
                "no-retail-caps-in-game-cpp",
            ),
            "games/sample/src/module.cpp": (
                "auto load = &dlopen;",
                "no-platform-calls",
            ),
            "engine/sim/src/display.cpp": (
                "auto ticks = &SDL_GetTicks;",
                "no-sdl-symbols",
            ),
            "engine/client/include/client/system.hpp": (
                "SDL_Window *w;",
                "no-sdl-symbols",
            ),
            "engine/hosts/headless/src/context.cpp": (
                "SDL_GPUDevice *d;",
                "no-sdl-symbols",
            ),
            "engine/sim/src/stream.inc": (
                "std::ifstream input;",
                "no-direct-file-process-calls",
            ),
            "engine/sim/src/loader.cpp": (
                'void f(){ std::filesystem::exists("x"); }',
                "no-direct-file-process-calls",
            ),
            "sdk/modding/src/loader/mod_loader.cpp": (
                "std::filesystem::path p;",
                "no-direct-file-process-calls",
            ),
            "sdk/modding/src/portable/package/package.cpp": (
                "#include <fstream>",
                "no-direct-file-process-calls",
            ),
            "sdk/modding/src/host/package_host.cpp": (
                "void f(){ std::system(cmd); }",
                "no-process-spawn",
            ),
            "engine/sim/src/state.cpp": (
                "auto t = std::chrono::steady_clock::now();",
                "no-nondeterministic-time-random",
            ),
            "engine/base/include/base/sound.hpp": (
                "namespace sound = client;",
                "no-simulation-upward-references",
            ),
            "engine/client/src/audio/audio.cpp": (
                "void SoundWorld::render_audio_frames() noexcept { auto* p=new int; }",
                "no-rt-audio-heap-blocking",
            ),
            "sdk/modding/src/runtime/test.c": (
                "void f(){ SDL_GetTicks(); }",
                "no-sdl-symbols",
            ),
            "games/sample/generated/raw.cpp": (
                "std::uint32_t value;",
                "no-raw-scalars",
            ),
            "benchmarks/measure.cc": ("std::int64_t ticks;", "no-raw-scalars"),
            "games/bof3/include/bof3/party.hpp": ("unsigned age;", "gameplay-scalars"),
            "games/bof3/src/field/encounters.cpp": ("int hits;", "gameplay-scalars"),
            "engine/base/include/engine/base/clock.hpp": (
                "std::uint64_t ticks;",
                "no-raw-scalars",
            ),
            "games/bof3/content/retail/include/bof3/content/retail/abilities.hpp": (
                "std::uint8_t value;",
                "no-raw-scalars",
            ),
            "engine/base/src/leak.cpp": (
                'const char *hero = "Ryu";',
                "no-game-leaks-in-engine",
            ),
            "engine/sim/include/bof3_leak.hpp": (
                "struct PsxHeader {};",
                "no-game-leaks-in-engine",
            ),
            "games/bof3/importer/include/bof3/importer/battle.hpp": (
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
            "engine/sim/src/bad_prefix.cpp": (
                "class EngineCache {};",
                "natural-naming",
            ),
            "engine/base/include/engine/base/bad_ns.hpp": (
                "namespace color_detail {}",
                "canonical-namespaces",
            ),
            "sdk/abi/include/contract/bad_inc.hpp": (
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
            "engine/sim/src/bad_ns_ref.cpp": (
                "openbof::HostServices s{};",
                "cross-layer-namespaces-engine",
            ),
            "sdk/modding/src/bad_ns_ref.cpp": (
                "bof3::Game* g = nullptr;",
                "cross-layer-namespaces-sdk",
            ),
        }
        accepted = {
            "sdk/modding/include/openbof/modding/package_host.hpp": (
                "void load(const std::filesystem::path& path);"
            ),
            "engine/client/src/platform/platform.cpp": "SDL_Window *window;",
            "engine/rhi/src/sdl_gpu/commands.cpp": "auto ticks = &SDL_GetTicks;",
            "engine/base/src/dynlib_posix.cpp": "auto load = &dlopen;",
            "engine/base/src/platform/adapter.cpp": "std::ifstream input;",
            "games/sample/include/simulation.hpp": 'const char *name = "SDL_GPU";',
            "engine/base/include/engine/base/scalars.hpp": (
                "using u32 = std::uint32_t;"
            ),
            "engine/base/include/engine/base/audio_synth.h": "uint32_t frames;",
            "sdk/abi/include/openbof/sdk/game_api.h": "uint32_t abi_version;",
            "third_party/example/raw.cpp": "std::uint32_t value;",
            "engine/sample/src/note.cpp": (
                '// std::uint32_t unchanged\nconst char *note = "std::int64_t size_t";'
            ),
            "games/sample/src/alias.cpp": "u32 value = 0;",
            "engine/base/src/hero.cpp": 'const char *hero = "Hero";',
            "sdk/abi/include/contract/ok.hpp": "#include <engine/sim/game_api_abi.h>",
            "games/bof3/src/ok_contract.cpp": "openbof::CameraView cam{};",
            "engine/sim/src/ok_abi.cpp": "contract::CameraView cam{};",
            "engine/sim/src/ok_coord.cpp": "class FooCoordinator {};",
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
