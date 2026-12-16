"""Share personal actions across party compositions in the private campaign build."""

from __future__ import annotations

from . import PARTY, Projection, bridge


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
