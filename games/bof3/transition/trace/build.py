"""Relink two isolated Linux trace binaries from the pinned Ninja builds."""

import argparse
import hashlib
import json
import shlex
import shutil
import subprocess
from pathlib import Path

REGISTRY_SHA256 = "3769f6ba9e57ffdf076bd1a589ed13b0435b02fd7bf6af86798df8b0aa2692f1"


def instrument(source: Path) -> str:
    data = source.read_bytes()
    if hashlib.sha256(data).hexdigest() != REGISTRY_SHA256:
        raise ValueError(f"review changed overlay registry {source}")
    code = data.decode()
    body = Path(__file__).with_name("registry.inc").read_text()
    for before, after in (
        ("namespace machine\n{", body + "\nnamespace machine\n{"),
        (
            "    m_installed.push_back(&image);",
            '    m_installed.push_back(&image);\n    TraceStack(*this, image, "activate", reset_mutable);',
        ),
        (
            "    std::erase(m_installed, &image);",
            '    if (std::erase(m_installed, &image) != 0U) TraceStack(*this, image, "evict", false);',
        ),
    ):
        if code.count(before) != 1:
            raise ValueError(f"expected a unique instrumentation site for {before!r}")
        code = code.replace(before, after)
    return code


def relink(build: Path, binary: str, dest: Path) -> None:
    """Replace only the registry object, keeping private source copies and outputs."""
    entries = json.loads(
        subprocess.check_output(["ninja", "-t", "compdb", "-x"], cwd=build)
    )

    def command(suffix: str) -> list[str]:
        (entry,) = (item for item in entries if item["output"].endswith(suffix))
        return shlex.split(entry["command"])

    dest.mkdir()
    compile_cmd = command("/overlay_registry.cpp.o")
    source = build / compile_cmd[-1]
    unit = dest / "overlay_registry.cpp"
    unit.write_text(instrument(source))
    obj = dest / "overlay_registry.cpp.o"
    prefix = compile_cmd[: compile_cmd.index("-MD")]
    subprocess.run(
        [
            *prefix,
            f'-DTRACE_FILENAME="{dest.name}.tsv"',
            "-I",
            source.parent,
            "-o",
            obj,
            "-c",
            unit,
        ],
        cwd=build,
        check=True,
    )

    link = command(binary)
    if link[:2] != [":", "&&"] or link[-2:] != ["&&", ":"] or link.count("-o") != 1:
        raise ValueError("unrecognized Ninja link command")
    (archive,) = {arg for arg in link if arg.endswith("libbof3_machine.a")}
    private = dest / "libbof3_machine.a"
    shutil.copyfile(build / archive, private)
    subprocess.run(["ar", "rs", private, obj], check=True)
    # Linker dependency and map outputs belong to the production build.
    args = [
        str(private) if arg == archive else arg
        for arg in link[2:-2]
        if not arg.startswith(("-Wl,--dependency-file=", "-Wl,-Map,"))
    ]
    args[args.index("-o") + 1] = str(dest / Path(binary).name)
    subprocess.run(args, cwd=build, check=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--campaign", type=Path, default=Path("build/linux-game/campaign")
    )
    parser.add_argument(
        "--enhanced", type=Path, required=True, help="pinned Enhanced build directory"
    )
    parser.add_argument(
        "--out",
        type=Path,
        required=True,
        help="new directory for both private binaries",
    )
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True)
    relink(args.campaign.resolve(), "libbof3_transition.so", out / "openbof")
    relink(args.enhanced.resolve(), "bin/bof3-enhanced", out / "enhanced")
    shutil.copyfile(args.enhanced / "bin/game.so", out / "enhanced/game.so")


if __name__ == "__main__":
    main()
