"""Resolve a recording's CUE or extract the verified data track with the pinned disc tools."""

import re
import sys
import tempfile
from pathlib import Path


def resolve_disc(value: str) -> str:
    """Accept an exact path first, then a quoted home path with shell escapes."""
    if not value or "://" in value:
        return value
    source = Path(value)
    if not source.exists():
        if value.startswith("~/"):
            source = source.expanduser()
        if not source.exists():
            source = Path(re.sub(r"\\([ ()])", r"\1", str(source)))
    return str(source.resolve())


def cue_tracks(source: Path) -> tuple[Path, list[Path]]:
    if source.is_dir():
        cues = [
            p for p in source.iterdir() if p.suffix.lower() == ".cue" and p.is_file()
        ]
        if len(cues) != 1:
            raise ValueError(
                "select a single USA CUE file or a directory containing one"
            )
        source = cues[0]
    if source.suffix.lower() != ".cue":
        raise ValueError("track verification requires a CUE file")
    names = re.findall(
        r'^\s*FILE\s+"([^"]+)"\s+BINARY\s*$',
        source.read_text(),
        re.IGNORECASE | re.MULTILINE,
    )
    if not names:
        raise ValueError(f"missing CUE tracks in {source}")
    return source, [source.parent / name for name in names]


def extract(campaign: Path, source: Path, output: Path) -> None:
    revision = (
        (Path(__file__).resolve().parents[1] / "compat/revision.txt")
        .read_text()
        .strip()
    )
    snapshot = campaign / f"decomp-{revision}"
    sys.path.insert(0, str(snapshot / "tools"))
    from bof3.core import disc, disc_image

    catalog = disc.load_manifest(snapshot)
    if source.suffix.lower() == ".bin" and source.is_file():
        track = source
        if disc.file_digest(track, "sha1") != catalog["disc"]["tracks"][0]["sha1"]:
            raise ValueError("expected the original USA data track (Track 1)")
    else:
        _, tracks = cue_tracks(source)
        errors = disc.verify_tracks(catalog, tracks)
        if errors:
            raise ValueError(errors[0])
        track = tracks[0]

    # Never overwrite loose edits or expose a partially extracted tree.
    output.parent.mkdir(parents=True, exist_ok=True)
    if output.exists():
        errors = disc.verify_files(catalog, output)
        if errors:
            raise ValueError(f"preserving existing {output}: {errors[0]}")
    else:
        with tempfile.TemporaryDirectory(dir=output.parent) as temp:
            tree = Path(temp) / "disc"
            disc_image.extract_files(catalog, track, tree)
            errors = disc.verify_files(catalog, tree)
            if errors:
                raise ValueError(errors[0])
            tree.rename(output)
    print(f"Verified {len(catalog['iso']['files'])} files in {output}")


if __name__ == "__main__":
    try:
        if len(sys.argv) == 2:
            print(resolve_disc(sys.argv[1]))
        else:
            extract(*map(Path, sys.argv[1:]))
    except (OSError, ValueError) as error:
        sys.exit(str(error))
