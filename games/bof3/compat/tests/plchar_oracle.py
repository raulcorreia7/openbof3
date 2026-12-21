"""Compile each personal-action image and its own dispatch tables into one test fixture."""

import io
import re
import subprocess
import sys
import tarfile
from pathlib import PurePosixPath

import tomllib

folder = "src/overlays/plchar"
git = ["git", "--no-replace-objects", "-C", sys.argv[1]]
revision = sys.argv[2]


def pinned(path: str) -> str:
    return subprocess.check_output(
        [*git, "cat-file", "blob", f"{revision}:{path}"], text=True
    )


archive = subprocess.check_output([*git, "archive", revision, folder])
with tarfile.open(fileobj=io.BytesIO(archive)) as tar:
    files = {
        str(PurePosixPath(member.name).relative_to(folder)): tar.extractfile(member)
        .read()
        .decode()
        for member in tar
        if member.isfile()
    }


def image(name: str) -> None:
    base = f"{name}/00/"
    loaded = set()

    def source(path: str) -> str:
        if path in loaded:
            return ""
        loaded.add(path)

        def include(match: re.Match[str]) -> str:
            target = match[1]
            if target in {"game.h", "game/state.h", "hooks/mods.h", "menu/save_data.h"}:
                return ""
            return source(
                target.removeprefix("overlays/plchar/")
                if "/" in target
                else base + target
            )

        return re.sub(r'^#include "([^"]+)"', include, files[path], flags=re.MULTILINE)

    code = "\n".join(
        source(p)
        for p in sorted(files)
        if p.startswith(base + "plchar") and p.endswith(".c")
    )
    if code.count("void PlChar_UpdateCharacterMode(") != 1:
        raise ValueError(f"{name} has no unique character dispatch")
    # The game overlays share symbol names. Keep the pinned functions and
    # table initializers intact, qualifying only their image-local identifiers.
    print(re.sub(r"\b((?:g_)?PlChar\w*|PLCHAR_\w+)", name + r"_\1", code))
    for macro in sorted(set(re.findall(r"^ *#define +(\w+)", code, re.MULTILINE))):
        print("#undef", macro)


# Multiple images can reuse a numeric address. Match each callback in
# GAME against its own image before trusting the character order.
images = re.findall(r"BIN/PLCHAR/(PLP[0-9A-F]{3})[.]EMI", pinned("config/disc.toml"))
images = [name.lower() for name in images]
if len(images) != 19 or set(images) != {
    p.split("/")[0] for p in files if p.startswith("plp")
}:
    raise ValueError("personal-action image list disagrees with disc")
game = pinned("src/engine/game/00/data.c")
for i, name in enumerate(images):
    symbols = tomllib.loads(pinned(f"config/symbols/emi+plchar+{name}+00.toml"))[
        f"emi/plchar/{name}/00"
    ]
    for table, entry in (
        ("g_PersonalActions", "PlChar_UpdateCharacterMode"),
        ("g_PersonalActionHandlers", "PlChar_UpdateCharacterRouteMode"),
    ):
        (body,) = re.findall(
            rf"Callback {table}\[PERSONAL_ACTION_COUNT\]\s*=\s*([^;]+);", game
        )
        addresses = re.findall(r"func_([0-9A-F]{8})", body)
        if (
            len(addresses) != len(images)
            or int(addresses[i], 16) != symbols[entry]["addr"]
        ):
            raise ValueError(f"{table}[{i}] does not dispatch {name}.{entry}")
    image(name)
print("static const struct Overlay overlays[] = {")
for name in images:
    forms = ", ".join(str(int(c, 16)) for c in name[3:])
    print(
        f"    {{{{{forms}}}, {name}_PlChar_UpdateCharacterRouteMode, {name}_PlChar_UpdateCharacterMode}},"
    )
print("};")
