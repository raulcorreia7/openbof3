"""Repository snapshot and image-ownership catalog readers."""

import io
import re
import subprocess
from collections import defaultdict

import tomllib

from .model import EXE, GAME, REVISION


def snapshot(repo):
    git = ["git", "--no-replace-objects", "--no-lazy-fetch", "-C", str(repo)]
    paths = subprocess.check_output(
        [*git, "ls-tree", "-r", "--name-only", REVISION, "config", "include", "src"],
        text=True,
    ).splitlines()
    paths = [
        p
        for p in paths
        if p.endswith((".h", ".c", "/splat.yaml"))
        or p.startswith("config/symbols/")
        and p.endswith(".toml")
    ]
    requests = "".join(f"{REVISION}:{p}\n" for p in paths).encode()
    data = io.BytesIO(
        subprocess.check_output([*git, "cat-file", "--batch"], input=requests)
    )
    files = {}
    for path in paths:
        _, kind, size = data.readline().split()
        if kind != b"blob":
            raise ValueError(path)
        files[path] = data.read(int(size)).decode("utf-8", errors="replace")
        if data.read(1) != b"\n":
            raise ValueError(path)
    return files


def catalog(db, files):
    owners = {}
    addresses = {}
    imports = {}
    for path, text in files.items():
        if path.endswith("/splat.yaml"):
            image = path[7 : -len("/splat.yaml")]
            digest = re.search(r"(?m)^sha1:\s*([0-9a-f]{40})", text)
            db.execute(
                "INSERT INTO images VALUES (?,?)",
                (image, digest[1] if digest else None),
            )
            imports[image] = re.findall(r"(?m)^\s*- ((?:exe|emi)/[\w/]+)\s*$", text)
            if image.startswith("emi/"):
                owners["/".join(image.split("/")[-2:])] = image
            for source in re.findall(
                r"(?m)^\s*- \[\w+,\s*[\w.]+,\s*(engine/[\w/]+)", text
            ):
                owners[f"src/{source}.c"] = image
        if path.startswith("config/symbols/"):
            for image, entries in tomllib.loads(text).items():
                for name, row in entries.items():
                    addresses[image, name] = row["addr"]
                    db.execute(
                        "INSERT INTO symbols VALUES (?,?,?,?,?)",
                        (image, name, row["addr"], row.get("type"), row.get("size")),
                    )
    return owners, addresses, imports


def owner(path, owners):
    if path.startswith("src/logo/"):
        return "exe/logo"
    if path.startswith("src/engine/slus/"):
        return EXE
    if path.startswith("src/engine/game/00/"):
        return GAME
    return owners.get(path) or owners.get("/".join(path.split("/")[-3:-1]))


def placements(files, owners):
    result = defaultdict(set)
    for path, text in files.items():
        image = owner(path, owners)
        if not image or not path.endswith(".c") or path.endswith(".inc.c"):
            continue
        result[path].add(image)
        for ref in re.findall(r'(?m)^#include\s+"([^"]+\.inc\.c)"', text):
            result["src/" + ref].add(image)
    return result
