#!/usr/bin/env python3
"""Embed GLSL shader snippets under engine/client/shaders/ into a C++ header.

When --glslang is provided, assembles each full stage and validates it with
glslangValidator -V -o /dev/null so broken GLSL fails the build immediately.
"""

from __future__ import annotations

import argparse
import os
import pathlib
import subprocess
import sys
import tempfile

SHADER_SUFFIXES = {".glsl", ".vert", ".frag", ".comp"}


def collect_shaders(shader_dir: pathlib.Path) -> list[tuple[str, str]]:
    entries: list[tuple[str, str]] = []
    for path in sorted(shader_dir.rglob("*")):
        if not path.is_file():
            continue
        if path.suffix not in SHADER_SUFFIXES:
            continue
        rel = path.relative_to(shader_dir).as_posix()
        entries.append((rel, path.read_text(encoding="utf-8")))
    # Validate the same expanded source that ships in the embedded shader library.
    shared = dict(entries)["common/color.glsl"]
    return [
        (key, source.replace('#include "common/color.glsl"', shared))
        for key, source in entries
    ]


def build_stage_list(entries: dict[str, str]) -> list[tuple[str, str, str]]:
    header = entries["common/scene_header.glsl"]
    hd_header = entries["scene/hd_header.glsl"]
    world_header = header.replace(" in vec2 uv;", " noperspective in vec2 uv;").replace(
        " in vec4 tint;", " noperspective in vec4 tint;"
    )
    world_hd_header = hd_header.replace(
        " in vec2 uv;", " noperspective in vec2 uv;"
    ).replace(" in vec4 tint;", " noperspective in vec4 tint;")
    world_vert_precise = (
        entries["scene/world.vert"]
        .replace("noperspective out vec2 uv;", "out vec2 uv;")
        .replace("noperspective out vec4 tint;", "out vec4 tint;")
    )
    helpers = entries["common/present_helpers.glsl"]
    stages: list[tuple[str, str, str]] = [
        ("scene.vert", "vert", entries["scene/scene.vert"]),
        ("scene_world.vert", "vert", entries["scene/world.vert"]),
        ("scene_world_precise.vert", "vert", world_vert_precise),
        ("scene_world.frag", "frag", world_header + entries["scene/scene.frag"]),
        (
            "scene_world_cutout.frag",
            "frag",
            world_header + entries["scene/cutout.frag"],
        ),
        (
            "scene_world_flash.frag",
            "frag",
            world_header + entries["scene/flash.frag"],
        ),
        (
            "scene_world_flash_cutout.frag",
            "frag",
            world_header + entries["scene/flash_cutout.frag"],
        ),
        (
            "scene_world_hd.frag",
            "frag",
            world_hd_header + entries["scene/hd.frag"],
        ),
        (
            "scene_world_hd_cutout.frag",
            "frag",
            world_hd_header + entries["scene/hd_cutout.frag"],
        ),
        (
            "scene_world_hd_flash.frag",
            "frag",
            world_hd_header + entries["scene/hd_flash.frag"],
        ),
        (
            "scene_world_hd_flash_cutout.frag",
            "frag",
            world_hd_header + entries["scene/hd_flash_cutout.frag"],
        ),
        ("scene_world_precise.frag", "frag", header + entries["scene/scene.frag"]),
        (
            "scene_world_cutout_precise.frag",
            "frag",
            header + entries["scene/cutout.frag"],
        ),
        (
            "scene_world_flash_precise.frag",
            "frag",
            header + entries["scene/flash.frag"],
        ),
        (
            "scene_world_flash_cutout_precise.frag",
            "frag",
            header + entries["scene/flash_cutout.frag"],
        ),
        ("scene_world_hd_precise.frag", "frag", hd_header + entries["scene/hd.frag"]),
        (
            "scene_world_hd_cutout_precise.frag",
            "frag",
            hd_header + entries["scene/hd_cutout.frag"],
        ),
        (
            "scene_world_hd_flash_precise.frag",
            "frag",
            hd_header + entries["scene/hd_flash.frag"],
        ),
        (
            "scene_world_hd_flash_cutout_precise.frag",
            "frag",
            hd_header + entries["scene/hd_flash_cutout.frag"],
        ),
        ("scene.frag", "frag", header + entries["scene/scene.frag"]),
        ("scene_cutout.frag", "frag", header + entries["scene/cutout.frag"]),
        ("scene_flash.frag", "frag", header + entries["scene/flash.frag"]),
        (
            "scene_flash_cutout.frag",
            "frag",
            header + entries["scene/flash_cutout.frag"],
        ),
        ("scene_hd.frag", "frag", hd_header + entries["scene/hd.frag"]),
        (
            "scene_hd_cutout.frag",
            "frag",
            hd_header + entries["scene/hd_cutout.frag"],
        ),
        (
            "scene_hd_flash.frag",
            "frag",
            hd_header + entries["scene/hd_flash.frag"],
        ),
        (
            "scene_hd_flash_cutout.frag",
            "frag",
            hd_header + entries["scene/hd_flash_cutout.frag"],
        ),
        ("fullscreen.vert", "vert", entries["post/fullscreen.vert"]),
        ("light_rc.comp", "comp", entries["post/light_rc.comp"]),
        ("light_ao_shadow.frag", "frag", entries["post/light_ao_shadow.frag"]),
        ("hd2d_bloom_extract.frag", "frag", entries["post/hd2d_bloom_extract.frag"]),
        ("hd2d_bloom_blur.frag", "frag", entries["post/hd2d_bloom_blur.frag"]),
        ("aura_resolve.frag", "frag", entries["scene/aura_tailored_resolve.frag"]),
        ("hd2d_composite.frag", "frag", entries["post/hd2d_composite.frag"]),
        ("present_nearest.frag", "frag", header + entries["post/present_nearest.frag"]),
        (
            "present_linear.frag",
            "frag",
            header + helpers + entries["post/present_linear.frag"],
        ),
        (
            "present_sharp.frag",
            "frag",
            header + helpers + entries["post/present_sharp.frag"],
        ),
        (
            "present_cubic.frag",
            "frag",
            header + helpers + entries["post/present_cubic.frag"],
        ),
        (
            "present_crt.frag",
            "frag",
            header + helpers + entries["post/present_crt.frag"],
        ),
        (
            "present_scale2x.frag",
            "frag",
            header + helpers + entries["post/present_scale2x.frag"],
        ),
    ]

    return stages


def validate_stages(entries: dict[str, str], glslang: str) -> None:
    stages = build_stage_list(entries)
    with tempfile.TemporaryDirectory(prefix="openbof_glsl_") as tmp:
        tmp_path = pathlib.Path(tmp)
        for name, stage, source in stages:
            src_file = tmp_path / name
            src_file.write_text(source, encoding="utf-8")
            result = subprocess.run(
                [glslang, "-V", "-S", stage, "-o", os.devnull, str(src_file)],
                capture_output=True,
                text=True,
                check=False,
            )
            if result.returncode != 0:
                sys.stderr.write(
                    f"glslangValidator failed for {name}:\n{result.stdout}{result.stderr}\n"
                )
                raise SystemExit(1)


def format_header(entries: list[tuple[str, str]]) -> str:
    lines: list[str] = [
        "#pragma once",
        "",
        "// Generated by tools/embed_shaders.py. Do not edit manually.",
        "",
        "#include <engine/core/scalars.hpp>",
        "#include <engine/core/strings.hpp>",
        "",
        "#include <array>",
        "",
        "namespace client::embedded_shaders {",
        "",
        "struct EmbeddedShaderEntry {",
        "    core::StrView key;",
        "    core::StrView source;",
        "};",
        "",
        f"inline constexpr std::array<EmbeddedShaderEntry, {len(entries)}u> kAllShaders = {{{{",
    ]
    for key, body in entries:
        escaped = body.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
        lines.append(f'    {{"{key}", "{escaped}"}},')
    lines.extend(
        [
            "}};",
            "",
            "} // namespace client::embedded_shaders",
            "",
        ]
    )
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--shader-dir", type=pathlib.Path, required=True)
    parser.add_argument("--output", type=pathlib.Path, required=True)
    parser.add_argument("--glslang", type=str, default="")
    args = parser.parse_args()

    entries = collect_shaders(args.shader_dir)
    if not entries:
        sys.stderr.write(f"No shader files found under {args.shader_dir}\n")
        return 1

    if args.glslang:
        validate_stages(dict(entries), args.glslang)

    args.output.parent.mkdir(parents=True, exist_ok=True)
    content = format_header(entries)
    if not args.output.exists() or args.output.read_text(encoding="utf-8") != content:
        args.output.write_text(content, encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
