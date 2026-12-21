"""Use the client replay compiler for the private machine test as well."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from replay_runner.model import BUTTONS
from replay_runner.recording import recording


def compile_fixture(path: Path) -> str:
    case, commands = recording(path)
    if case["start"] != "blank":
        raise ValueError("the boot test starts with blank cards")
    bits = {
        button: "psx::PadBit::k" + key.capitalize() for key, button in BUTTONS.items()
    }
    bits["none"] = "0"
    lines = ["constexpr Hold holds[]{"]
    for command in commands:
        buttons, length, *_ = command.split()
        chord = " | ".join(bits[button] for button in buttons.split("+"))
        lines.append(f"    {{{length}, {chord}}},")
    if "residency" not in case:
        raise ValueError("the boot test needs a full image residency trace")
    lines.extend(["};", "constexpr ImageChange changes[]{"])
    for tick, op in case["residency"]:
        install = "true" if op[0] == "+" else "false"
        lines.append(f'    {{{tick}, "{op[1:]}", {install}}},')
    lines.append("};")
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    Path(sys.argv[2]).write_text(compile_fixture(Path(sys.argv[1])))
