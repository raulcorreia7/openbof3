"""Render first-party link dependencies from a configured OpenBOF build."""

import argparse
from pathlib import Path

DOC = Path(__file__).resolve().parents[1] / "docs/architecture/subsystems.md"
SECTIONS = {
    "Engine and hosts": {"base", "sim", "net", "devices", "client", "hosts"},
    "SDK and packs": {"contract", "pack", "package", "sdk"},
    "Game modules and standalone libraries": {
        "gameplay",
        "schema",
        "field_assets",
        "game",
    },
    "Content and retail adapters": {"content", "retail", "adapters"},
}


def reachable(edges: dict[str, list[str]], start: str) -> set[str]:
    pending = [start]
    selected = set()
    while pending:
        target = pending.pop()
        if target not in selected:
            selected.add(target)
            pending.extend(edges.get(target, []))
    return selected


def diagram(edges: dict[str, list[str]], targets: set[str], *, reduce=False) -> str:
    lines = ["flowchart LR"]
    visible = {target: edges[target] for target in targets}
    external = set()
    for target in sorted(targets):
        if not edges[target]:
            lines.append(f"    {target}")
        redundant = set()
        if reduce:
            for child in edges[target]:
                redundant.update(reachable(visible, child) - {child})
        for dependency in edges[target]:
            if dependency not in redundant:
                lines.append(f"    {target} --> {dependency}")
                if dependency not in targets:
                    external.add(dependency)
    for node in sorted(external):
        lines.append(f'    {node}(["{node}"])')
    return "\n".join(lines)


def _load_inventory(
    build_dir: Path, parser: argparse.ArgumentParser
) -> tuple[dict[str, str], dict[str, list[str]]]:
    inventory = build_dir / "engine-dependencies.tsv"
    if not inventory.is_file():
        parser.error(f"configure {build_dir} first")
    layers: dict[str, str] = {}
    edges: dict[str, list[str]] = {}
    for row in inventory.read_text().splitlines():
        target, layer, dependencies = row.split("\t")
        layers[target] = layer
        edges[target] = dependencies.split(";") if dependencies else []
    return layers, edges


def _update_diagrams(
    args: argparse.Namespace,
    parser: argparse.ArgumentParser,
    layers: dict[str, str],
    edges: dict[str, list[str]],
) -> None:
    if args.build.name != "linux-release" or "bof3_importer" not in edges:
        parser.error("use the linux-release preset for the published diagrams")
    unknown = set(layers.values()).difference(*SECTIONS.values())
    if unknown:
        parser.error(f"unassigned layers {sorted(unknown)}")
    sections = []
    for title, group in SECTIONS.items():
        targets = {target for target, layer in layers.items() if layer in group}
        graph = diagram(edges, targets, reduce=True)
        sections.append(f"### {title}\n\n```mermaid\n{graph}\n```")
    original = DOC.read_text()
    start = original.index("<!-- dependencies -->") + len("<!-- dependencies -->")
    end = original.index("<!-- /dependencies -->", start)
    updated = (
        original[:start] + "\n\n" + "\n\n".join(sections) + "\n\n" + original[end:]
    )
    if args.write:
        DOC.write_text(updated)
    elif original != updated:
        parser.error("dependency diagrams are stale. Run make graph")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="configured CMake build directory")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--target", help="show the given target and all its dependencies")
    mode.add_argument(
        "--write", action="store_true", help="update the campaign diagrams"
    )
    mode.add_argument(
        "--check", action="store_true", help="check the campaign diagrams"
    )
    args = parser.parse_args()
    layers, edges = _load_inventory(args.build, parser)

    if args.check or args.write:
        _update_diagrams(args, parser, layers, edges)
        return
    if not args.target:
        print(diagram(edges, set(edges)))
        return
    if args.target not in edges:
        parser.error(
            f"unknown target {args.target}. Choose from {', '.join(sorted(edges))}"
        )
    print(diagram(edges, reachable(edges, args.target)))


if __name__ == "__main__":
    main()
