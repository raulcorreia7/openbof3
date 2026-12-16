"""Route repeat queries and explicit menu resets in the private build snapshots."""

import re
import subprocess
import sys
from pathlib import Path


def source(repo: str, revision: str, path: str) -> str:
    return subprocess.check_output(
        ["git", "--no-replace-objects", "-C", repo, "show", f"{revision}:{path}"],
        text=True,
    )


def publish(path: Path, text: str) -> None:
    if path.read_text() != text:
        path.write_text(text)


def install(decomp: str, revision: str, enhanced: str, host_revision: str) -> None:
    game = Path(f"decomp-{revision}")
    host = Path(f"enhanced-{host_revision}")
    header = "src/console/bus/console.h"
    console = source(enhanced, host_revision, header)
    anchor = "struct Console\n{"
    if console.count(anchor) != 1:
        raise ValueError("unexpected console declaration")
    console = "namespace bof3 { struct SessionControls; }\n" + console.replace(
        anchor, anchor + "\n    const bof3::SessionControls* controls = nullptr;"
    )
    publish(host / header, console)

    # Read the pin every time. Never transform an already adapted source.
    files = subprocess.check_output(
        [
            "git",
            "--no-replace-objects",
            "-C",
            decomp,
            "grep",
            "-l",
            "-E",
            "g_InputRepeat(Delay|Buttons)",
            revision,
            "--",
            "src/*.c",
        ],
        text=True,
    )
    query = "src/engine/input/pad/input_repeated_buttons.c"
    replacements = {}
    for entry in files.splitlines():
        path = entry.split(":", 1)[1]
        text = source(decomp, revision, path)
        if path == query:
            signature = "MATCH s32 INPUT_GetRepeatedButtons(s32 button_mask) {"
            if text.count(signature) != 1 or text.count("MATCH ") != 1:
                raise ValueError("unexpected repeat implementation")
            text = (
                text.split(signature)[0]
                + """extern int session_repeat(unsigned held, unsigned pressed);
MATCH s32 INPUT_GetRepeatedButtons(s32 button_mask) {
    return session_repeat(g_PadStates[0].held, button_mask & HALF_MASK);
}
"""
            )
        else:
            text = re.sub(
                r"g_InputRepeatButtons\s*=\s*0u?;\s*g_InputRepeatDelay\s*=\s*0u?;",
                "session_repeat_reset(1);",
                text,
            )
            text = re.sub(
                r"g_InputRepeatButtons\s*=\s*0u?;", "session_repeat_reset(0);", text
            )
            if "g_InputRepeat" in text or "session_repeat_reset(" not in text:
                raise ValueError(f"unhandled repeat state access in {path}")
            text = "extern void session_repeat_reset(int clear_delay);\n" + text
        replacements[path] = text
    if query not in replacements:
        raise ValueError("repeat input source missing")
    for path, text in replacements.items():
        publish(game / path, text)


if __name__ == "__main__":
    install(*sys.argv[1:])
