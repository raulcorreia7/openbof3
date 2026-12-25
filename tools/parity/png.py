"""PNG decode/encode and pixel-comparison helpers for parity checks."""

import struct
import zlib
from pathlib import Path
from typing import Any


def _paeth_predictor(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def _unfilter_scanline(
    flt: int, cur: bytearray, prev: bytearray, bpp: int, path: Path
) -> None:
    stride = len(cur)
    if flt == 0:
        return
    if flt == 1:
        for i in range(bpp, stride):
            cur[i] = (cur[i] + cur[i - bpp]) & 0xFF
        return
    if flt == 2:
        for i in range(stride):
            cur[i] = (cur[i] + prev[i]) & 0xFF
        return
    if flt == 3:
        for i in range(stride):
            left = cur[i - bpp] if i >= bpp else 0
            cur[i] = (cur[i] + ((left + prev[i]) >> 1)) & 0xFF
        return
    if flt == 4:
        for i in range(stride):
            left = cur[i - bpp] if i >= bpp else 0
            up_left = prev[i - bpp] if i >= bpp else 0
            cur[i] = (cur[i] + _paeth_predictor(left, prev[i], up_left)) & 0xFF
        return
    raise ValueError(f"unsupported PNG filter {flt}: {path}")


def _write_rgba_row(
    out: bytearray, dst: int, cur: bytearray, width: int, bpp: int
) -> None:
    if bpp == 4:
        out[dst : dst + width * 4] = cur
        return
    for x in range(width):
        s = x * 3
        d = dst + x * 4
        out[d] = cur[s]
        out[d + 1] = cur[s + 1]
        out[d + 2] = cur[s + 2]
        out[d + 3] = 255


def _extract_idat_bytes(data: bytes) -> bytes:
    compressed = bytearray()
    pos = 8
    while pos < len(data):
        size, chunk = struct.unpack_from(">I4s", data, pos)
        if chunk == b"IDAT":
            compressed.extend(data[pos + 8 : pos + 8 + size])
        pos += size + 12
    return bytes(compressed)


def decode_png_rgba(path: Path) -> tuple[int, int, bytes]:
    """Decode an 8-bit RGB or RGBA PNG into packed RGBA8 bytes."""
    data = path.read_bytes()
    if not data.startswith(b"\x89PNG\r\n\x1a\n"):
        raise ValueError(f"not a PNG file: {path}")
    width, height, depth, color_type = struct.unpack_from(">IIBB", data, 16)
    if depth != 8 or color_type not in (2, 6):
        raise ValueError(
            f"unsupported PNG format ({depth}-bit type {color_type}): {path}"
        )
    bpp = 4 if color_type == 6 else 3
    raw = zlib.decompress(_extract_idat_bytes(data))
    stride = width * bpp
    if len(raw) != height * (1 + stride):
        raise ValueError(f"corrupt PNG scanlines: {path}")

    out = bytearray(width * height * 4)
    prev = bytearray(stride)
    for y in range(height):
        row_start = y * (1 + stride)
        cur = bytearray(raw[row_start + 1 : row_start + 1 + stride])
        _unfilter_scanline(raw[row_start], cur, prev, bpp, path)
        prev = cur
        _write_rgba_row(out, y * width * 4, cur, width, bpp)
    return width, height, bytes(out)


def encode_png_rgba(path: Path, width: int, height: int, rgba: bytes) -> None:
    """Write packed RGBA8 bytes to an 8-bit RGBA PNG file."""

    def chunk(kind: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(kind + payload) & 0xFFFFFFFF
        return (
            struct.pack(">I4s", len(payload), kind) + payload + struct.pack(">I", crc)
        )

    stride = width * 4
    scanlines = bytearray()
    for y in range(height):
        scanlines.append(0)
        scanlines.extend(rgba[y * stride : (y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    idat = zlib.compress(bytes(scanlines), level=6)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", idat)
        + chunk(b"IEND", b"")
    )


def resize_nearest(
    width: int, height: int, rgba: bytes, dst_w: int, dst_h: int
) -> bytes:
    """Nearest-neighbor resize of packed RGBA8 pixels."""
    if width == dst_w and height == dst_h:
        return rgba
    out = bytearray(dst_w * dst_h * 4)
    for dy in range(dst_h):
        sy = (dy * height) // dst_h
        srow = sy * width * 4
        drow = dy * dst_w * 4
        for dx in range(dst_w):
            sx = (dx * width) // dst_w
            s = srow + sx * 4
            d = drow + dx * 4
            out[d : d + 4] = rgba[s : s + 4]
    return bytes(out)


def compare_pngs(
    reference_path: Path,
    openbof_path: Path,
    side_by_side_path: Path,
    cmp_w: int = 320,
    cmp_h: int = 240,
) -> dict[str, Any]:
    """Compare two PNGs on a common grid and write a left/right comparison PNG."""
    rw, rh, rrgba = decode_png_rgba(reference_path)
    ow, oh, orgba = decode_png_rgba(openbof_path)
    rr = resize_nearest(rw, rh, rrgba, cmp_w, cmp_h)
    orr = resize_nearest(ow, oh, orgba, cmp_w, cmp_h)

    total_diff = 0
    over_thresh = 0
    pixels = cmp_w * cmp_h
    for i in range(0, pixels * 4, 4):
        dr = abs(rr[i] - orr[i])
        dg = abs(rr[i + 1] - orr[i + 1])
        db = abs(rr[i + 2] - orr[i + 2])
        total_diff += dr + dg + db
        if max(dr, dg, db) > 16:
            over_thresh += 1

    combined = bytearray(cmp_w * 2 * cmp_h * 4)
    row_bytes = cmp_w * 4
    for y in range(cmp_h):
        src = y * row_bytes
        dst = y * row_bytes * 2
        combined[dst : dst + row_bytes] = rr[src : src + row_bytes]
        combined[dst + row_bytes : dst + row_bytes * 2] = orr[src : src + row_bytes]
    encode_png_rgba(side_by_side_path, cmp_w * 2, cmp_h, bytes(combined))

    return {
        "reference": str(reference_path),
        "openbof": str(openbof_path),
        "compare_png": str(side_by_side_path),
        "reference_size": [rw, rh],
        "openbof_size": [ow, oh],
        # The reduced grid is for inspection only. A single source pixel matters.
        "identical": (rw, rh, rrgba) == (ow, oh, orgba),
        "mean_abs_rgb_diff": round(total_diff / (pixels * 3), 3),
        "pixels_diff_gt16_ratio": round(over_thresh / pixels, 4),
    }
