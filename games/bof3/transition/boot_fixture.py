"""Use the client replay compiler for the private machine test as well."""

import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from replay import BUTTONS, recording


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
    lines.extend(["};", "constexpr Install installs[]{"])
    for tick, image in case["images"]:
        if type(tick) is not int or not re.fullmatch("[a-z0-9_/]+", image):
            raise ValueError(f"invalid image event {tick} {image!r}")
        lines.append(f'    {{{tick}, "{image}"}},')
    lines.append("};")
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    Path(sys.argv[2]).write_text(compile_fixture(Path(sys.argv[1])))
