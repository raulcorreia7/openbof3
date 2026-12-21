"""Battle/03 slot availability, target cycling, command order and command-member selection."""

from pathlib import Path

from . import Projection, bridge, remove_handlers

BATTLE = "src/overlays/battle/battle/03"


def _attach(
    out: Projection, path: str, handlers: tuple[str, ...], fragment: str, marker: str
) -> None:
    text = out.current(path)
    if "session_battle_selection" in text or marker in text:
        raise ValueError(f"battle selection source is already projected in {path}")
    for signature in handlers:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(
                f"expected one battle selection handler in {path}: {signature}"
            )
    text = remove_handlers(text, *handlers)
    for signature in handlers:
        if f"MATCH {signature}(" in text:
            raise ValueError(
                f"battle selection handler remained in {path}: {signature}"
            )
    out.files[path] = (
        text.rstrip() + "\n\n" + bridge("battle_selection_state.inc.c", fragment)
    )


def install(out: Projection) -> None:
    attachments = (
        (
            f"{BATTLE}/battle_turn_order.c",
            (
                "u8 Battle_SlotIsBlocked",
                "u32 Battle_TargetNext",
                "u8 Battle_TargetPrev",
                "u8 Battle_CanBattlerCommand",
                "u8 Battle_CanBattlerAct",
            ),
            "battle_selection_turn_order.inc.c",
            "battle_selection_read_state",
        ),
        (
            f"{BATTLE}/battle_draw.c",
            ("void Battle_BuildCommandOrder",),
            "battle_selection_draw.inc.c",
            "battle_selection_build_command_order",
        ),
        (
            f"{BATTLE}/battle_commands.c",
            ("void Battle_NextCommandMember",),
            "battle_selection_commands.inc.c",
            "battle_selection_next_command_member",
        ),
    )
    for path, handlers, fragment, marker in attachments:
        _attach(out, path, handlers, fragment, marker)
    folder = Path(f"{BATTLE}/battle_turn_order.c").parent.as_posix()
    out.headers(folder, "session_battle_selection.h")
