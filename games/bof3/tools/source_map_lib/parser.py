"""C source scanning helpers and ast-grep rules for the source-map index."""

import ast
import bisect
import json
import operator
import re
import subprocess

RULES = """
id: function
language: C
rule: {kind: function_definition}
---
id: global
language: C
rule:
  kind: init_declarator
  not:
    inside: {kind: function_definition, stopBy: end}
---
id: lookup
language: C
rule: {kind: subscript_expression}
---
id: enum
language: C
rule: {kind: enumerator_list}
---
id: call
language: C
rule: {kind: call_expression}
"""


def syntax(files):
    # Batch whole files in memory. Attribute each node by its first line and
    # reject parser recovery ranges extending into another translation unit.
    starts, paths, parts = [], [], []
    line = 0
    for path, text in files.items():
        if not path.endswith((".c", ".h")):
            continue
        starts.append(line)
        paths.append(path)
        # The C parser treats a postfix ALIGNED annotation as a function
        # declarator. Blank only that attribute and retain all source offsets.
        text = re.sub(
            r"(?<=\])[ \t]*ALIGNED\([0-9]+\)(?=[ \t]*=)",
            lambda match: " " * len(match[0]),
            text,
        )
        parts.append(text + "\n\n")
        line += text.count("\n") + 2
        if line >= 5500:
            yield from scan(starts, paths, parts)
            starts, paths, parts = [], [], []
            line = 0
    if paths:
        yield from scan(starts, paths, parts)


def scan(starts, paths, parts):
    output = subprocess.check_output(
        ["ast-grep", "scan", "--stdin", "--inline-rules", RULES, "--json=stream"],
        input="".join(parts).encode(),
    )
    for item in sorted(
        map(json.loads, output.splitlines()),
        key=lambda row: row["range"]["byteOffset"]["start"],
    ):
        begin = item["range"]["start"]["line"]
        end = item["range"]["end"]["line"]
        i = bisect.bisect_right(starts, begin) - 1
        if i + 1 == len(starts) or end < starts[i + 1]:
            yield (
                paths[i],
                begin - starts[i] + 1,
                end - starts[i] + 1,
                item["ruleId"],
                item["text"],
                item["range"]["start"]["column"],
                item["range"]["end"]["column"],
            )


def entries(text):
    """Split top-level initializer fields, preserving zero-based slot and line."""
    depth = start = line = slot = 0
    text = re.sub(
        r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
        lambda m: " " + "\n" * m[0].count("\n"),
        text,
        flags=re.DOTALL,
    )
    for token in re.finditer(r"[][(){},]", text + ","):
        if token[0] != ",":
            depth += 1 if token[0] in "[({" else -1
        elif depth == 0:
            field = text[start : token.start()]
            value = field.strip()
            if value:
                yield (
                    slot,
                    line + field[: len(field) - len(field.lstrip())].count("\n"),
                    value,
                )
            start = token.end()
            line += field.count("\n")
            slot += 1


OPS = {
    ast.Add: operator.add,
    ast.Sub: operator.sub,
    ast.BitOr: operator.or_,
    ast.BitAnd: operator.and_,
    ast.LShift: operator.lshift,
}


def enum_value(expr, known):
    # Never execute source expressions. Keep unsupported C arithmetic unknown.
    def read(node):
        if isinstance(node, ast.Constant) and type(node.value) is int:
            return node.value
        if isinstance(node, ast.Name):
            return known[node.id]
        if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.USub):
            return -read(node.operand)
        if isinstance(node, ast.BinOp):
            right = read(node.right)
            if isinstance(node.op, ast.LShift) and not 0 <= right <= 31:
                raise ValueError
            return OPS[type(node.op)](read(node.left), right)
        raise ValueError

    expr = re.sub(r"\b(0x[\da-f]+|\d+)[ul]+\b", r"\1", expr, flags=re.IGNORECASE)
    try:
        value = read(ast.parse(expr, mode="eval").body)
        if -(2**31) <= value < 2**32:
            return value
    except (ValueError, KeyError, SyntaxError):
        return None


def enums(db, path, line, text):
    known = {}
    value = 0
    for _, offset, field in entries(text[1:-1]):
        name, sep, expr = field.partition("=")
        name = name.strip()
        if not name.isidentifier():
            value = None
            continue
        if sep:
            value = enum_value(expr.strip(), known)
        db.execute(
            "INSERT INTO ids VALUES (?,?,?,?)", (name, value, path, line + offset)
        )
        if value is not None:
            known[name] = value
            value += 1


def definition(kind, text):
    if kind == "function":
        match = re.search(r"(\w+)\s*\(", text.partition("{")[0])
    else:
        match = re.match(r"\**\s*(\w+)\s*(?:\[[^\]]*\]\s*)*=", text)
    return match[1] if match else None
