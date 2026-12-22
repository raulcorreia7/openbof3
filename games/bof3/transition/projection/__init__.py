"""Private source projections used while compiling the campaign adapter."""

import re
import subprocess
from dataclasses import dataclass, field
from pathlib import Path

PARTY = "src/engine/party/party"
MODE = "src/engine/state/mode"
MOTION = "src/engine/actor/motion"
MENU = "src/overlays/menu/start/08"
DATA = "src/engine/game/00/data.c"


def bridge(*names: str) -> str:
    root = Path(__file__).parent.parent
    return "\n".join((root / name).read_text() for name in names)


@dataclass
class Projection:
    """Always read the pin (or live working tree). Compose changes only in this run's output files."""

    repo: str
    revision: str
    files: dict[str, str] = field(default_factory=dict)
    live: bool = False

    def git(self, *args: str) -> str:
        return subprocess.check_output(
            ["git", "--no-replace-objects", "-C", self.repo, *args], text=True
        )

    def source(self, path: str) -> str:
        if self.live:
            return (Path(self.repo) / path).read_text()
        return self.git("show", f"{self.revision}:{path}")

    def current(self, path: str) -> str:
        """Compose transformations in memory. A previous build is never a source."""
        return self.files[path] if path in self.files else self.source(path)

    def drop_resident(self, *names: str) -> None:
        """The native emitter allocates resident symbols even after their last reader moves."""
        path = "config/symbols/exe+slus_004_22.toml"
        text = self.current(path)
        for name in names:
            text, removed = re.subn(
                rf"^{re.escape(name)} = \{{[^\n]+\}}\n", "", text, flags=re.MULTILINE
            )
            if removed != 1:
                raise ValueError(f"unexpected resident storage for {name}")
        self.files[path] = text

    def headers(self, folder: str, *names: str) -> None:
        for name in names:
            self.files[f"{folder}/{name}"] = bridge(name)

    def take_table(self, pattern: str, name: str) -> str:
        """Remove one table from GAME data and return its initializer or declaration."""
        matches = re.findall(pattern, self.files[DATA])
        if len(matches) != 1:
            raise ValueError(f"unexpected {name}")
        # Keep the caller's captures unqualified. A detached PORT(const)
        # would silently qualify the next declaration in the native build.
        declaration = rf"^[ \t]*(?:PORT\(const\)[ \t]+)?{pattern}"
        text, removed = re.subn(declaration, "", self.files[DATA], flags=re.MULTILINE)
        if removed != 1 or re.search(r"(?m)^[ \t]*PORT\(const\)[ \t]*;?[ \t]*$", text):
            raise ValueError(f"{DATA}: malformed qualifier on {name}")
        self.files[DATA] = text
        return matches[0]


def replace_handler(text: str, signature: str, body: str = "") -> str:
    """Replace one pinned MATCH definition. A macro may fill the entire body on the signature line."""
    anchor = f"MATCH {signature}("
    if text.count(anchor) != 1:
        raise ValueError(f"expected a single definition of {signature}")
    start = text.index(anchor)
    line = text[start:].partition("\n")[0]
    if "{" in line and line.rstrip().endswith("}"):
        end = start + len(line)
    else:
        end = text.index("\n}", start) + 2
    if text[start:end].count("MATCH ") != 1:
        raise ValueError(f"unexpected boundary for {signature}")
    return text[:start] + body.rstrip() + text[end:]


def remove_handlers(text: str, *signatures: str) -> str:
    for signature in signatures:
        text = replace_handler(text, signature)
    return text
