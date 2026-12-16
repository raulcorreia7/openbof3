"""Project common overlay families into the private campaign build."""

from __future__ import annotations

import io
import re
import subprocess
import tarfile

from . import PARTY, Projection, bridge


def project_header(source: str) -> str:
    """Only retire complete units that define a single cached EMI word."""
    word = (
        r"(?:0[xX][a-fA-F0-9]+|[0-9]+|ETC_OVERLAY_[A-Z0-9_]+|AREA_MODULE_ID\([0-9]+\))"
    )
    match = re.fullmatch(
        r'\s*(#include "[\w./]+\.h")\s+(?:const\s+)?'
        r"((?:EMIModuleId\s+g_AreaModuleId|u32\s+g_(?:AreaModuleId|PlCharModuleId|SceneOverlayHeader)"
        r"|OverlayHeader\s+g_(?:EmiOverlayHeader|SceneOverlayHeader|BMagicModule))"
        rf"\s*=\s*(?:{word}|\{{\s*{word}\s*\}})\s*;)\s*",
        re.sub(r"/\*.*?\*/|//[^\n]*", " ", source, flags=re.DOTALL),
    )
    if not match:
        return source
    # The generator needs the declaration to bind the image on load. A const
    # declaration preserves that lookup without reserving a snapshot region.
    return f"/* EMI identifier only */\n{match[1]}\nconst {match[2]}\n"


def overlay_headers(out: Projection) -> None:
    # Native slot generation treats even an unused writable ID as snapshot state.
    # The disc supplies it in both the EMI table and the original payload.
    archive = subprocess.check_output(
        [
            "git",
            "--no-replace-objects",
            "-C",
            out.repo,
            "archive",
            out.revision,
            "--",
            "src/*/overlay_header.c",
        ]
    )
    with tarfile.open(fileobj=io.BytesIO(archive)) as files:
        for entry in files:
            if not entry.isfile() or entry.name in out.files:
                continue
            source = files.extractfile(entry).read().decode()
            # Republish retained sources so a reconfigure restores previously
            # omitted declarations when the selection rules change.
            out.files[entry.name] = project_header(source)


def plchar(out: Projection) -> None:
    """Replace personal action handlers at their two GAME entry points."""
    # The slot generator discovers writable dispatch tables by reading the
    # individual units. Drop those definitions before it emits snapshot spans.
    paths = out.git(
        "ls-tree", "-r", "--name-only", out.revision, "--", "src/overlays/plchar"
    )
    units = [
        path
        for path in paths.splitlines()
        if "/00/plchar" in path and path.endswith(".c")
    ]
    if len(units) != 143:
        raise ValueError(
            "review the changed personal action sources against the pinned oracle"
        )
    for path in units:
        out.files[path] = ""

    out.take_table(
        r"Callback g_PersonalActions\[PERSONAL_ACTION_COUNT\]\s*=\s*\{[^}]+\};",
        "personal action dispatch table",
    )
    out.take_table(
        r"Callback g_PersonalActionHandlers\[PERSONAL_ACTION_COUNT\]\s*=\s*\{[^}]+\};",
        "personal action route dispatch table",
    )

    out.headers(PARTY, "session_forage.h")
    leader = f"{PARTY}/party_leader.c"
    out.files[leader] += '\n#include "hooks/mods.h"\n' + bridge(
        "forage.inc", "families/plchar.inc"
    )

    # Party modes already share the leader translation unit.
    replacements = (
        (
            "src/engine/area/collision/area_climb_ladder.c",
            "g_PersonalActions[hint & 0x7F]();",
            "bof3_plchar_character_mode(hint & 0x7F);",
        ),
        (
            leader,
            "g_PersonalActionHandlers[g_SaveData.emi_loaded_character_index & EMI_LOADED_INDEX_MASK]();",
            "bof3_plchar_route_mode(g_SaveData.emi_loaded_character_index & EMI_LOADED_INDEX_MASK);",
        ),
    )
    for path, old, new in replacements:
        folder = path.rsplit("/", 1)[0]
        out.files[f"{folder}/plchar.h"] = bridge("families/plchar.h")
        text = out.files.get(path, out.source(path))
        if text.count(old) != 1:
            raise ValueError(f"unexpected plchar call site in {path}")
        out.files[path] = '#include "plchar.h"\n' + text.replace(old, new)
