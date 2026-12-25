"""Binary and text asset format validators for the OpenBOF3 cooker."""

from __future__ import annotations

import struct
import zlib
from typing import Any

from .model import (
    KTX2_SIGNATURE,
    PNG_SIGNATURE,
    PNG_VALID_DEPTHS,
    UNSAFE_REQUIRE_RE,
    CookError,
)


def normalize_text_bytes(raw: bytes, rel_path: str) -> tuple[bytes, str]:
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError as exc:
        raise CookError(f"{rel_path}: invalid UTF-8 ({exc})") from exc
    if "\x00" in text:
        raise CookError(f"{rel_path}: NUL byte disallowed in text file")
    normalized = text.replace("\r\n", "\n").replace("\r", "\n")
    return normalized.encode("utf-8"), normalized


def _read_png_chunk(raw: bytes, pos: int, rel_path: str) -> tuple[bytes, bytes, int]:
    if pos + 12 > len(raw):
        raise CookError(f"{rel_path}: truncated PNG chunk header at offset {pos}")
    length = struct.unpack(">I", raw[pos : pos + 4])[0]
    chunk_type = raw[pos + 4 : pos + 8]
    data_start = pos + 8
    data_end = data_start + length
    crc_end = data_end + 4
    if crc_end > len(raw):
        raise CookError(
            f"{rel_path}: truncated PNG chunk {chunk_type!r} (length {length})"
        )
    chunk_data = raw[data_start:data_end]
    expected_crc = struct.unpack(">I", raw[data_end:crc_end])[0]
    actual_crc = zlib.crc32(chunk_type + chunk_data) & 0xFFFFFFFF
    if actual_crc != expected_crc:
        raise CookError(
            f"{rel_path}: PNG CRC32 mismatch in {chunk_type.decode('latin1')} chunk"
        )
    return chunk_type, chunk_data, crc_end


def _parse_png_ihdr(
    chunk_type: bytes, chunk_data: bytes, rel_path: str
) -> dict[str, Any]:
    if chunk_type != b"IHDR" or len(chunk_data) != 13:
        raise CookError(f"{rel_path}: PNG must begin with 13-byte IHDR chunk")
    width, height, bit_depth, color_type, comp, filt, interlace = struct.unpack(
        ">IIBBBBB", chunk_data
    )
    if width == 0 or height == 0:
        raise CookError(f"{rel_path}: PNG dimensions must be non-zero")
    if (
        color_type not in PNG_VALID_DEPTHS
        or bit_depth not in PNG_VALID_DEPTHS[color_type]
    ):
        raise CookError(
            f"{rel_path}: invalid PNG color_type={color_type} bit_depth={bit_depth}"
        )
    if comp != 0 or filt != 0 or interlace not in (0, 1):
        raise CookError(f"{rel_path}: unsupported PNG IHDR flags")
    return {
        "bit_depth": bit_depth,
        "color_type": color_type,
        "height": height,
        "width": width,
    }


def validate_png(raw: bytes, rel_path: str) -> dict[str, Any]:
    if len(raw) < 33 or not raw.startswith(PNG_SIGNATURE):
        raise CookError(f"{rel_path}: invalid PNG signature")

    pos = 8
    seen_ihdr = False
    seen_idat = False
    seen_iend = False
    meta: dict[str, Any] = {}

    while pos < len(raw):
        chunk_type, chunk_data, crc_end = _read_png_chunk(raw, pos, rel_path)
        if not seen_ihdr:
            meta = _parse_png_ihdr(chunk_type, chunk_data, rel_path)
            seen_ihdr = True
        elif chunk_type == b"IDAT":
            seen_idat = True
        elif chunk_type == b"IEND":
            if len(chunk_data) != 0:
                raise CookError(f"{rel_path}: PNG IEND chunk must have zero length")
            seen_iend = True
            pos = crc_end
            break
        pos = crc_end

    if not seen_ihdr or not seen_idat or not seen_iend:
        raise CookError(f"{rel_path}: PNG missing required IHDR/IDAT/IEND chunks")
    if pos != len(raw):
        raise CookError(f"{rel_path}: trailing bytes after PNG IEND chunk")
    return meta


def validate_ktx2(raw: bytes, rel_path: str) -> dict[str, Any]:
    if len(raw) < 80 or not raw.startswith(KTX2_SIGNATURE):
        raise CookError(f"{rel_path}: invalid KTX2 signature or truncated header")
    (
        vk_format,
        type_size,
        pixel_width,
        pixel_height,
        _pixel_depth,
        _layer_count,
        face_count,
        level_count,
        supercompression_scheme,
    ) = struct.unpack("<IIIIIIIII", raw[12:48])
    if pixel_width == 0 or pixel_height == 0:
        raise CookError(f"{rel_path}: KTX2 dimensions must be non-zero")
    if face_count not in (0, 1, 6):
        raise CookError(f"{rel_path}: invalid KTX2 face_count={face_count}")
    if supercompression_scheme not in (0, 1, 2, 3):
        raise CookError(
            f"{rel_path}: unsupported KTX2 supercompression_scheme={supercompression_scheme}"
        )
    levels = max(1, level_count)
    level_index_end = 80 + levels * 24
    if len(raw) < level_index_end:
        raise CookError(f"{rel_path}: truncated KTX2 level index table")
    for idx in range(levels):
        off = 80 + idx * 24
        byte_offset, byte_length, _uncomp_len = struct.unpack(
            "<QQQ", raw[off : off + 24]
        )
        if byte_offset + byte_length > len(raw):
            raise CookError(
                f"{rel_path}: KTX2 level {idx} range [{byte_offset}, {byte_offset + byte_length}) exceeds file size"
            )
    return {
        "height": pixel_height,
        "level_count": levels,
        "supercompression_scheme": supercompression_scheme,
        "type_size": type_size,
        "vk_format": vk_format,
        "width": pixel_width,
    }


def _parse_wav_fmt(
    raw: bytes, data_start: int, chunk_size: int, rel_path: str
) -> dict[str, Any]:
    if chunk_size < 16:
        raise CookError(f"{rel_path}: WAV fmt chunk too small ({chunk_size})")
    audio_fmt, channels, sample_rate, _byte_rate, _block_align, bits = struct.unpack(
        "<HHIIHH", raw[data_start : data_start + 16]
    )
    if audio_fmt not in (1, 3):
        raise CookError(
            f"{rel_path}: unsupported WAV format tag {audio_fmt} (expected PCM=1 or IEEE float=3)"
        )
    if channels < 1 or channels > 8:
        raise CookError(f"{rel_path}: invalid WAV channel count {channels}")
    if sample_rate < 8000 or sample_rate > 192000:
        raise CookError(f"{rel_path}: invalid WAV sample rate {sample_rate}")
    if bits not in (8, 16, 24, 32):
        raise CookError(f"{rel_path}: unsupported WAV bit depth {bits}")
    return {
        "audio_format": "pcm" if audio_fmt == 1 else "float",
        "bits_per_sample": bits,
        "channels": channels,
        "sample_rate": sample_rate,
    }


def validate_wav(raw: bytes, rel_path: str) -> dict[str, Any]:
    if len(raw) < 44 or raw[0:4] != b"RIFF" or raw[8:12] != b"WAVE":
        raise CookError(f"{rel_path}: invalid RIFF/WAVE header")

    pos = 12
    fmt_meta: dict[str, Any] | None = None
    data_bytes = 0
    seen_data = False

    while pos + 8 <= len(raw):
        chunk_id = raw[pos : pos + 4]
        chunk_size = struct.unpack("<I", raw[pos + 4 : pos + 8])[0]
        data_start = pos + 8
        data_end = data_start + chunk_size
        if data_end > len(raw):
            raise CookError(f"{rel_path}: truncated WAV chunk {chunk_id!r}")
        if chunk_id == b"fmt ":
            fmt_meta = _parse_wav_fmt(raw, data_start, chunk_size, rel_path)
        elif chunk_id == b"data":
            seen_data = True
            data_bytes = chunk_size
        # RIFF chunks are word-aligned (pad byte when odd size).
        pos = data_end + (chunk_size & 1)

    if fmt_meta is None:
        raise CookError(f"{rel_path}: WAV missing fmt chunk")
    if not seen_data or data_bytes == 0:
        raise CookError(f"{rel_path}: WAV missing non-empty data chunk")

    fmt_meta["data_bytes"] = data_bytes
    return fmt_meta


def validate_ogg(raw: bytes, rel_path: str) -> dict[str, Any]:
    if len(raw) < 28 or raw[0:4] != b"OggS":
        raise CookError(f"{rel_path}: invalid OggS capture pattern")

    pos = 0
    pages = 0
    codec = "unknown"

    while pos < len(raw):
        if pos + 27 > len(raw):
            raise CookError(f"{rel_path}: truncated Ogg page header at offset {pos}")
        if raw[pos : pos + 4] != b"OggS":
            raise CookError(f"{rel_path}: expected OggS page marker at offset {pos}")
        version = raw[pos + 4]
        if version != 0:
            raise CookError(f"{rel_path}: unsupported Ogg stream version {version}")
        num_segments = raw[pos + 26]
        seg_table_end = pos + 27 + num_segments
        if seg_table_end > len(raw):
            raise CookError(f"{rel_path}: truncated Ogg segment table")
        body_len = sum(raw[pos + 27 : seg_table_end])
        page_end = seg_table_end + body_len
        if page_end > len(raw):
            raise CookError(f"{rel_path}: truncated Ogg page payload")

        if pages == 0:
            payload = raw[seg_table_end:page_end]
            if payload.startswith(b"\x01vorbis"):
                codec = "vorbis"
            elif payload.startswith(b"OpusHead"):
                codec = "opus"

        pages += 1
        pos = page_end

    if pages == 0:
        raise CookError(f"{rel_path}: empty Ogg stream")
    return {"codec": codec, "pages": pages}


def validate_luau(text: str, rel_path: str) -> dict[str, Any]:
    if UNSAFE_REQUIRE_RE.search(text):
        raise CookError(f"{rel_path}: disallowed path traversal in require()")
    return {"lines": text.count("\n") + (0 if not text or text.endswith("\n") else 1)}
