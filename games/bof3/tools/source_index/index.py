"""Definition, edge and constant indexing for the source map."""

import bisect
import re
import subprocess
from collections import defaultdict

from .catalog import catalog, placements
from .model import EXE, GAME, REVISION
from .parser import definition, entries, enums, syntax
from .schema import SCHEMA


def _resolve_definition_address(source, line, image, name, symbols):
    address = symbols.get((image, name))
    if address is not None:
        return address
    lines = source.splitlines()
    hint = (
        re.search(r"(?:func|D)_([\dA-Fa-f]{8})\s*\*/\s*$", lines[line - 2])
        if line > 1
        else None
    )
    if hint:
        return int(hint[1], 16)
    if re.fullmatch(r"(?:func|D)_[\dA-Fa-f]{8}", name):
        return int(name.split("_")[1], 16)
    return None


def _index_scene_objects(db, files, names, symbols):
    # This X-macro binds resident and area functions in one table. Store
    # virtual addresses. Resolving by address alone would mix overlays.
    for image, path, key in names.get("g_SceneObjects", []):
        if image != GAME:
            continue
        block = files[path].split("#define SCENE_HANDLERS(SCENE_HANDLER)", 1)[1]
        block = block.split("DECLARE_SCENE_HANDLERS", 1)[0]
        callbacks = list(re.finditer(r"SCENE_HANDLER\(([A-Za-z_]\w*)\)", block))
        if len(callbacks) != 66:
            raise ValueError("Unexpected g_SceneObjects shape")
        start = (
            files[path].count("\n", 0, files[path].index("#define SCENE_HANDLERS(")) + 1
        )
        for slot, match in enumerate(callbacks):
            name = match[1]
            if re.fullmatch(r"func_[0-9A-Fa-f]{8}", name):
                address = int(name[5:], 16)
            else:
                address = symbols.get((image, name))
                if address is None:
                    raise ValueError(
                        f"Unknown g_SceneObjects callback {name} at slot {slot}"
                    )
            db.execute(
                "INSERT INTO constants VALUES(?,?,?,?)",
                (key, slot, address, start + block.count("\n", 0, match.start())),
            )


def _iter_syntax_nodes(files):
    parsed = set()
    for row in syntax(files):
        if row[3] == "function":
            parsed.add(row[:2])
        yield row
    # A conditional with alternative opening braces can confuse Tree-sitter.
    # Recover only a top-level MATCH signature and its unindented terminator.
    for path, source in files.items():
        if not path.endswith(".c"):
            continue
        for decl in re.finditer(r"(?m)^MATCH\s+[^\n;{]+\([^\n;]*\)\s*\{", source):
            line = source.count("\n", 0, decl.start()) + 1
            if (path, line) in parsed:
                continue
            stop = source.find("\n}", decl.end())
            if stop != -1:
                text = source[decl.start() : stop + 2]
                yield path, line, line + text.count("\n"), "function", text, 0, 1


def index(db, files):
    db.executescript(SCHEMA)
    parser = subprocess.check_output(["ast-grep", "--version"], text=True).strip()
    db.execute("INSERT INTO metadata VALUES (?,?)", (REVISION, parser))
    owners, symbols, imports = catalog(db, files)
    symbol_owners = defaultdict(list)
    for image, name in symbols:
        symbol_owners[name].append(image)
    definitions = defaultdict(list)
    calls = defaultdict(list)
    names = defaultdict(list)
    images = placements(files, owners)

    for path, line, end, kind, text, col, last in _iter_syntax_nodes(files):
        if kind == "enum":
            enums(db, path, line, text)
        elif kind in ("call", "lookup"):
            calls[path].append((line, col, kind, text))
        elif name := definition(kind, text):
            known = symbol_owners.get(name, [])
            images_here = sorted(images[path]) or (known if len(known) == 1 else [None])
            matched = int(
                kind == "function"
                and bool(re.search(r"\bMATCH\b", text.partition("{")[0]))
            )
            for image in images_here:
                address = _resolve_definition_address(
                    files[path], line, image, name, symbols
                )
                key = db.execute(
                    "INSERT INTO definitions VALUES(NULL,?,?,?,?,?,?,?)",
                    (image, name, kind, path, line, address, matched),
                ).lastrowid
                names[name].append((image, path, key))
                definitions[path].append((line, end, key, image, kind, text, col, last))
    link(db, definitions, calls, names, symbols, imports)
    _index_scene_objects(db, files, names, symbols)

    db.executescript("""
    CREATE INDEX by_owner ON constants(owner,slot);
    CREATE INDEX by_name ON definitions(name);
    CREATE INDEX by_address ON definitions(address);
    CREATE INDEX by_target ON edges(target);
    CREATE INDEX by_caller ON edges(caller);
    CREATE INDEX by_enum ON ids(name);
    CREATE INDEX by_slot ON edges(name);
    CREATE INDEX by_symbol ON symbols(name);
    """)


def _unique_key(found):
    return found[0][2] if len(found) == 1 else None


def _filter_same_file(candidates, path, image):
    return [r for r in candidates if r[1] == path and r[0] == image]


def _filter_same_image(candidates, image):
    return [r for r in candidates if image and r[0] == image]


def _filter_aliases(candidates, symbols, image, name):
    address = symbols.get((image, name))
    return [r for r in candidates if address and symbols.get((r[0], name)) == address]


def _filter_fallback(candidates, imports, image):
    resident = [r for r in candidates if r[0] in (GAME, EXE)]
    if resident:
        return resident
    allowed = imports.get(image, [])
    return [r for r in candidates if r[0] in allowed]


def _resolve_edge_target(candidates, names, symbols, imports, path, image, name):
    del names
    found = (
        _filter_same_file(candidates, path, image)
        or _filter_same_image(candidates, image)
        or _filter_aliases(candidates, symbols, image, name)
        or _filter_fallback(candidates, imports, image)
    )
    return _unique_key(found)


def _insert_edge(
    db, names, symbols, imports, path, image, key, name, role, where, slot=None
):
    candidates = names.get(name, [])
    if not candidates:
        return
    target = _resolve_edge_target(
        candidates, names, symbols, imports, path, image, name
    )
    db.execute(
        "INSERT INTO edges VALUES(?,?,?,?,?,?)",
        (key, role, name, target, where, slot),
    )


def _link_global_initializer(db, names, symbols, imports, path, image, key, line, text):
    value = text.partition("=")[2].strip()
    if not value.startswith("{"):
        return
    for slot, offset, field in entries(value[1:-1]):
        if field.startswith("["):
            break
        # Scene actor and trigger arrays cast through a void
        # callback before converting to the table's signed type.
        ref = re.fullmatch(
            r"(?:\(\w+\*?\)\s*|\(\w+\s*\(\*\)\(void\)\)\s*)*&?(\w+)", field
        )
        if ref and ref[1] in names:
            _insert_edge(
                db,
                names,
                symbols,
                imports,
                path,
                image,
                key,
                ref[1],
                "slot",
                line + offset,
                slot,
            )
        elif re.fullmatch(r"-?(?:0[xX][0-9a-fA-F]+|0|[1-9]\d*)[uUlL]*", field):
            number = int(field.rstrip("uUlL"), 0)
            if -(2**31) <= number < 2**32:
                db.execute(
                    "INSERT INTO constants VALUES(?,?,?,?)",
                    (key, slot, number, line + offset),
                )


def _link_function_sites(
    db, names, symbols, imports, path, image, key, sites, line, col, end, last
):
    start = bisect.bisect_left(sites, (line, col))
    for i in range(start, len(sites)):
        where, column, role, expr = sites[i]
        if (where, column) >= (end, last):
            break
        direct = re.match(r"(\w+)\s*\(", expr)
        indexed = re.match(r"(\w+)\s*\[", expr)
        dispatch = re.match(r"SYS_DISPATCH\w*\s*\(\s*(\w+)", expr)
        if role == "lookup":
            if indexed:
                _insert_edge(
                    db,
                    names,
                    symbols,
                    imports,
                    path,
                    image,
                    key,
                    indexed[1],
                    "lookup",
                    where,
                )
        elif dispatch or indexed:
            _insert_edge(
                db,
                names,
                symbols,
                imports,
                path,
                image,
                key,
                (dispatch or indexed)[1],
                "dispatch",
                where,
            )
        elif direct:
            _insert_edge(
                db, names, symbols, imports, path, image, key, direct[1], "call", where
            )


def link(db, definitions, calls, names, symbols, imports):
    for path, rows in definitions.items():
        sites = sorted(calls[path])
        for line, end, key, image, kind, text, col, last in rows:
            if kind == "global":
                _link_global_initializer(
                    db, names, symbols, imports, path, image, key, line, text
                )
            else:
                _link_function_sites(
                    db,
                    names,
                    symbols,
                    imports,
                    path,
                    image,
                    key,
                    sites,
                    line,
                    col,
                    end,
                    last,
                )
