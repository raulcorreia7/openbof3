"""Priority 08 E2E: AREA075 clean terrain boundary, animated palettes, paired captures & PCM, speech, and video."""

from pathlib import Path
import os
import struct
import sys
import tempfile
import time
import zlib

from client_playthrough import check_capture, client


def decode_rgba_png(path: Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    assert data.startswith(b"\x89PNG\r\n\x1a\n"), path
    width, height, depth, kind = struct.unpack_from(">IIBB", data, 16)
    assert depth == 8 and kind in (2, 6), (path, depth, kind)
    compressed = bytearray()
    offset = 8
    while offset < len(data):
        size, chunk = struct.unpack_from(">I4s", data, offset)
        if chunk == b"IDAT":
            compressed.extend(data[offset + 8 : offset + 8 + size])
        offset += size + 12
    raw = zlib.decompress(compressed)
    bpp = 4 if kind == 6 else 3
    stride = width * bpp
    out = bytearray(height * stride)
    prev = bytes(stride)
    pos = 0
    for y in range(height):
        filt = raw[pos]
        pos += 1
        row = bytearray(raw[pos : pos + stride])
        pos += stride
        if filt == 1:
            for i in range(bpp, stride):
                row[i] = (row[i] + row[i - bpp]) & 0xFF
        elif filt == 2:
            for i in range(stride):
                row[i] = (row[i] + prev[i]) & 0xFF
        elif filt == 3:
            for i in range(stride):
                a = row[i - bpp] if i >= bpp else 0
                row[i] = (row[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif filt == 4:
            for i in range(stride):
                a = row[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                row[i] = (row[i] + pr) & 0xFF
        out[y * stride : (y + 1) * stride] = row
        prev = row
    return width, height, bytes(out)


def pure_black_ratio(path: Path, x0: float, y0: float, x1: float, y1: float) -> float:
    w, h, pixels = decode_rgba_png(path)
    bpp = len(pixels) // (w * h)
    black = 0
    total = 0
    for y in range(int(h * y0), int(h * y1)):
        row = y * w * bpp
        for x in range(int(w * x0), int(w * x1)):
            off = row + x * bpp
            if pixels[off] < 6 and pixels[off + 1] < 6 and pixels[off + 2] < 6:
                black += 1
            total += 1
    return black / max(total, 1)


def main(executable: Path, output: Path) -> int:
    if not os.getenv("BOF3_DISC"):
        print("Set BOF3_DISC to run the rendering, text, and media parity test.")
        return 77
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        run = Path(temp)
        profile = run / "profile"

        # 1. Opening video + paired audio PCM synchronization (CAPCOM30.STR).
        with client(executable, run, profile, "--movie", "disc", "--dev") as step:
            vid = step("none", 120, shot="01-video-frame", playing_movie=1)
            assert int(vid["movie"]) >= 50, vid
            assert int(vid["audio"]) > 0 and int(vid["audible"]) > 0, vid
            assert int(vid["xruns"]) == 0, vid
            step("menu", playing_movie=0, mode="Title")

        # 2. AREA075 terrain boundary capture + animated palette ticks + paired PCM + Media XA speech & music.
        with client(executable, run, profile, "--dev") as step:
            # Enter Developer Test Area from Title (cursor 4).
            for _ in range(4):
                step("down", 1, mode="Title")
            step("confirm", mode="DevGym", area="dev_gym")

            # Open Pause Menu -> World Map (cursor 11).
            step("menu", mode="Menu", cursor=0)
            for _ in range(11):
                step("down", 1, mode="Menu")
            step("confirm", mode="WorldMap")

            # WorldMap starts at dev_gym (index 200); wrap to area000 (down 1) -> area075 (down 75).
            for _ in range(76):
                step("down", 1, mode="WorldMap")
            entered = step("confirm", mode="Field", area="area075", shot="02-area075-t0")
            assert int(entered["animations"]) > 0, f"Expected live 0x80 palette animations in area075: {entered}"
            assert int(entered["audio"]) > 0 and int(entered["xruns"]) == 0, entered

            # Advance 24 frames (half a 48-frame 0x80 palette cycle) and verify paired PCM growth and clean boundary.
            t1 = step("none", 24, mode="Field", area="area075", shot="03-area075-t24")
            assert int(t1["animations"]) > 0, t1
            assert int(t1["audio"]) > int(entered["audio"]), (entered, t1)
            assert int(t1["audible"]) > 0 and int(t1["xruns"]) == 0, t1

            # Verify the upper beach boundary region (x=25%..72%, y=0%..28%) has NO solid pitch-black patches!
            # Previously, the ABR=2 0x8000 quads covered >30% of this region in solid RGB(0,0,0) squares.
            ratio = pure_black_ratio(run / "02-area075-t0.png", 0.25, 0.0, 0.72, 0.28)
            assert ratio < 0.05, f"AREA075 upper beach boundary still has dark black patches: ratio={ratio:.3f}"

            # Open Pause Menu -> Media browser (cursor 15) and play a retail Music track and XA speech track.
            step("menu", mode="Menu", cursor=0)
            for _ in range(15):
                step("down", 1, mode="Menu")
            media = step("confirm", mode="Media")
            assert int(media["media"]) == 7032, media
            # Select track 1 (Music) and wait for async decode, then confirm paired audible PCM with zero xruns.
            step("confirm", mode="Media", track=1)
            deadline = time.monotonic() + 10.0
            while True:
                time.sleep(0.02)
                m1 = step("none", mode="Media")
                if m1["active_media"] == "1" or time.monotonic() >= deadline:
                    break
            assert m1["active_media"] == "1", m1
            m1_play = step("none", 30, mode="Media", shot="04-media-music")
            assert int(m1_play["audio"]) > int(m1["audio"]) and int(m1_play["audible"]) > 0, m1_play
            assert int(m1_play["xruns"]) == 0, m1_play

            # Jump by +100 three times to reach XA speech tracks (290 Music tracks -> tracks 291..319 are XA!).
            for _ in range(3):
                step("next", mode="Media")
            picked = step("confirm", mode="Media")
            want = picked["track"]
            assert int(want) > 290, picked
            deadline = time.monotonic() + 10.0
            while True:
                time.sleep(0.02)
                xa = step("none", mode="Media")
                if xa["active_media"] == want or time.monotonic() >= deadline:
                    break
            assert xa["active_media"] == want, xa
            xa_play = step("none", 30, mode="Media", shot="05-media-xa-speech")
            assert int(xa_play["audio"]) > int(xa["audio"]) and int(xa_play["xruns"]) == 0, xa_play

        captures = sorted(run.glob("*.png"))
        assert len(captures) == 5, captures
        for path in captures:
            check_capture(path, terrain=(path.name.startswith("02-area075") or path.name.startswith("03-area075")))
            path.replace(output / path.name)
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(f"Usage: {sys.argv[0]} CLIENT OUTPUT_DIR")
    sys.exit(main(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()))
