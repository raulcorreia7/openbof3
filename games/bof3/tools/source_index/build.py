"""Source-map database build pipeline."""

import sqlite3
import tempfile
from contextlib import closing
from pathlib import Path

from .catalog import snapshot
from .index import index
from .model import ROOT
from .ports import PORTS


def build(repo, output):
    files = snapshot(repo)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        path = Path(temp) / "map.sqlite"
        with closing(sqlite3.connect(path)) as db:
            index(db, files)
            for image, name, impl, test, scope in PORTS:
                if not db.execute(
                    "SELECT 1 FROM symbols WHERE image=? AND name=?", (image, name)
                ).fetchone():
                    raise ValueError(name)
                for file in (impl, test):
                    if not (ROOT / "games/bof3" / file).is_file():
                        raise FileNotFoundError(file)
                db.execute(
                    "INSERT INTO ports VALUES(?,?,?,?,?)",
                    (image, name, impl, test, scope),
                )
            db.commit()
            for table in (
                "images",
                "symbols",
                "definitions",
                "edges",
                "constants",
                "ids",
                "ports",
            ):
                print(table, db.execute(f"SELECT count(*) FROM {table}").fetchone()[0])
        path.replace(output)
