#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/save_share.hpp>
#include <engine/core/vfs/async_vfs.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <qrcodegen.h>

namespace core {
namespace {

constexpr u8 kInvalidBase64 = 0xFFu;
constexpr usize kBase64GroupIn = 3u;
constexpr usize kBase64GroupOut = 4u;
constexpr usize kBase64RemThree = 3u;
constexpr usize kBundleReservedByte3 = 3u;
constexpr usize kAsciiTableSize = 128u;
constexpr u32 kSixBitMask = 0x3Fu;
constexpr u32 kByteMask = 0xFFu;
constexpr u32 kShift18 = 18u;
constexpr u32 kShift12 = 12u;
constexpr u32 kShift6 = 6u;
constexpr u32 kShift16 = 16u;
constexpr u32 kShift8 = 8u;
constexpr u32 kShift4 = 4u;
constexpr u32 kShift2 = 2u;
constexpr u8 kTrailing2BitMask = 0x03u;
constexpr u8 kTrailing4BitMask = 0x0Fu;

constexpr usize kHeaderVersionOffset = 4u;
constexpr usize kHeaderKindOffset = 5u;
constexpr usize kHeaderFlagsOffset = 6u;
constexpr usize kHeaderRawLenOffset = 8u;
constexpr usize kHeaderCrcOffset = 12u;

constexpr usize kBundleHeaderBytes = 4u;
constexpr usize kBundleEntryHeaderBytes = 8u;
constexpr usize kBundleEntryLenOffset = 4u;

constexpr u32 kCardBlockStateMask = 0xF0u;
constexpr u32 kCardBlockStateInUseFirst = 0x51u;
constexpr u32 kCardBlockStateFree = 0xA0u;
constexpr u32 kCardBrokenSectorWord = 0xFFFFFFFFu;
constexpr u16 kCardNextBlockEnd = 0xFFFFu;
constexpr usize kCardDirSizeOffset = 4u;
constexpr usize kCardDirNextOffset = 8u;
constexpr usize kCardFrameChecksumOffset = kMemoryCardFrameBytes - 1u;
constexpr usize kCardBrokenFrameEnd = 36u;
constexpr usize kCardTestSectorFrame = 63u;
constexpr usize kQrIdHexChars = 8u;
constexpr u8 kRgbaOpaque = 255u;
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr usize kRgbaAlphaOffset = 3u;

constexpr std::array<char, 64u> kBase64UrlAlphabet{
    'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V',
    'W', 'X', 'Y', 'Z', 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o', 'p', 'q', 'r',
    's', 't', 'u', 'v', 'w', 'x', 'y', 'z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', '-', '_',
};

constexpr std::array<u8, kAsciiTableSize> kBase64UrlDecodeAscii{
    0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
    0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
    0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 62u,   0xFFu, 0xFFu,
    52u,   53u,   54u,   55u,   56u,   57u,   58u,   59u,   60u,   61u,   0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
    0xFFu, 0u,    1u,    2u,    3u,    4u,    5u,    6u,    7u,    8u,    9u,    10u,   11u,   12u,   13u,   14u,
    15u,   16u,   17u,   18u,   19u,   20u,   21u,   22u,   23u,   24u,   25u,   0xFFu, 0xFFu, 0xFFu, 0xFFu, 63u,
    0xFFu, 26u,   27u,   28u,   29u,   30u,   31u,   32u,   33u,   34u,   35u,   36u,   37u,   38u,   39u,   40u,
    41u,   42u,   43u,   44u,   45u,   46u,   47u,   48u,   49u,   50u,   51u,   0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
};

[[nodiscard]] constexpr u8 DecodeBase64UrlChar(char ch) noexcept {
    const auto uc = static_cast<u8>(ch);
    return uc < kBase64UrlDecodeAscii.size() ? kBase64UrlDecodeAscii[uc] : kInvalidBase64;
}

[[nodiscard]] Str EncodeBase64Url(ByteSpan input) {
    const usize full_groups = input.size() / kBase64GroupIn;
    const usize rem = input.size() % kBase64GroupIn;
    Str out;
    out.reserve(full_groups * kBase64GroupOut + (rem == 0u ? 0u : rem + 1u));
    usize pos = 0u;
    for (usize g = 0u; g < full_groups; ++g) {
        const u32 b0 = std::to_integer<u8>(input[pos]);
        const u32 b1 = std::to_integer<u8>(input[pos + 1u]);
        const u32 b2 = std::to_integer<u8>(input[pos + 2u]);
        const u32 triple = (b0 << kShift16) | (b1 << kShift8) | b2;
        out.push_back(kBase64UrlAlphabet[(triple >> kShift18) & kSixBitMask]);
        out.push_back(kBase64UrlAlphabet[(triple >> kShift12) & kSixBitMask]);
        out.push_back(kBase64UrlAlphabet[(triple >> kShift6) & kSixBitMask]);
        out.push_back(kBase64UrlAlphabet[triple & kSixBitMask]);
        pos += kBase64GroupIn;
    }
    if (rem == 1u) {
        const u32 b0 = std::to_integer<u8>(input[pos]);
        out.push_back(kBase64UrlAlphabet[b0 >> kShift2]);
        out.push_back(kBase64UrlAlphabet[(b0 << kShift4) & kSixBitMask]);
    } else if (rem == 2u) {
        const u32 b0 = std::to_integer<u8>(input[pos]);
        const u32 b1 = std::to_integer<u8>(input[pos + 1u]);
        out.push_back(kBase64UrlAlphabet[b0 >> kShift2]);
        out.push_back(kBase64UrlAlphabet[((b0 << kShift4) | (b1 >> kShift4)) & kSixBitMask]);
        out.push_back(kBase64UrlAlphabet[(b1 << kShift2) & kSixBitMask]);
    }
    return out;
}

[[nodiscard]] Expected<std::vector<byte>, Str> DecodeBase64Url(StrView input) {
    if (input.empty()) return std::unexpected(Str{"save share payload is empty"});
    const usize rem = input.size() % kBase64GroupOut;
    if (rem == 1u) return std::unexpected(Str{"invalid base64url payload length"});

    const usize full_groups = input.size() / kBase64GroupOut;
    const usize out_bytes = full_groups * kBase64GroupIn + (rem == 0u ? 0u : rem - 1u);
    std::vector<byte> out;
    out.reserve(out_bytes);

    usize pos = 0u;
    for (usize g = 0u; g < full_groups; ++g) {
        const u8 v0 = DecodeBase64UrlChar(input[pos]);
        const u8 v1 = DecodeBase64UrlChar(input[pos + 1u]);
        const u8 v2 = DecodeBase64UrlChar(input[pos + 2u]);
        const u8 v3 = DecodeBase64UrlChar(input[pos + 3u]);
        if ((v0 | v1 | v2 | v3) == kInvalidBase64) {
            return std::unexpected(Str{"invalid base64url character in save share payload"});
        }
        const u32 triple = (static_cast<u32>(v0) << kShift18) | (static_cast<u32>(v1) << kShift12) |
                           (static_cast<u32>(v2) << kShift6) | static_cast<u32>(v3);
        out.push_back(static_cast<byte>((triple >> kShift16) & kByteMask));
        out.push_back(static_cast<byte>((triple >> kShift8) & kByteMask));
        out.push_back(static_cast<byte>(triple & kByteMask));
        pos += kBase64GroupOut;
    }

    if (rem == 2u) {
        const u8 v0 = DecodeBase64UrlChar(input[pos]);
        const u8 v1 = DecodeBase64UrlChar(input[pos + 1u]);
        if ((v0 | v1) == kInvalidBase64) {
            return std::unexpected(Str{"invalid base64url character in save share payload"});
        }
        if ((v1 & kTrailing4BitMask) != 0u) {
            return std::unexpected(Str{"non-canonical base64url trailing bits"});
        }
        out.push_back(static_cast<byte>((static_cast<u32>(v0) << kShift2) | (static_cast<u32>(v1) >> kShift4)));
    } else if (rem == kBase64RemThree) {
        const u8 v0 = DecodeBase64UrlChar(input[pos]);
        const u8 v1 = DecodeBase64UrlChar(input[pos + 1u]);
        const u8 v2 = DecodeBase64UrlChar(input[pos + 2u]);
        if ((v0 | v1 | v2) == kInvalidBase64) {
            return std::unexpected(Str{"invalid base64url character in save share payload"});
        }
        if ((v2 & kTrailing2BitMask) != 0u) {
            return std::unexpected(Str{"non-canonical base64url trailing bits"});
        }
        out.push_back(static_cast<byte>((static_cast<u32>(v0) << kShift2) | (static_cast<u32>(v1) >> kShift4)));
        out.push_back(
            static_cast<byte>(((static_cast<u32>(v1) << kShift4) | (static_cast<u32>(v2) >> kShift2)) & kByteMask));
    }

    return out;
}

[[nodiscard]] bool IsValidKind(u8 raw_kind) noexcept {
    return raw_kind >= static_cast<u8>(SaveShareKind::MemoryCard) &&
           raw_kind <= static_cast<u8>(SaveShareKind::MemoryCardBundle);
}

[[nodiscard]] char ToUpperAsciiChar(char ch) noexcept {
    if (ch >= 'a' && ch <= 'z') return static_cast<char>(ch - 'a' + 'A');
    return ch;
}

[[nodiscard]] bool IsAsciiAlnum(char ch) noexcept {
    return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
}

[[nodiscard]] u8 ComputeCardFrameChecksum(const byte* frame) noexcept {
    u8 sum = 0u;
    for (usize i = 0u; i < kCardFrameChecksumOffset; ++i) {
        sum = static_cast<u8>(sum ^ std::to_integer<u8>(frame[i]));
    }
    return sum;
}

void WriteCardDirFrame(byte* frame, u32 state, u32 size, u16 next) noexcept {
    std::memset(frame, 0, kMemoryCardFrameBytes);
    StoreLe<u32>(frame, state);
    StoreLe<u32>(frame + kCardDirSizeOffset, size);
    StoreLe<u16>(frame + kCardDirNextOffset, next);
    frame[kCardFrameChecksumOffset] = byte{ComputeCardFrameChecksum(frame)};
}

[[nodiscard]] bool IsCardHeaderValid(ByteSpan card) noexcept {
    return card.size() == kMemoryCardBytes && card[0u] == byte{'M'} && card[1u] == byte{'C'} &&
           std::to_integer<u8>(card[kCardFrameChecksumOffset]) == ComputeCardFrameChecksum(card.data());
}

[[nodiscard]] Str StripAsciiWhitespace(StrView text) {
    Str compact;
    compact.reserve(text.size());
    for (const char ch : text) {
        if (!IsAsciiSpace(ch)) compact.push_back(ch);
    }
    return compact;
}

[[nodiscard]] Str FormatCrcHexId(StrView ascii_text) {
    const ByteSpan span{reinterpret_cast<const byte*>(ascii_text.data()), ascii_text.size()};
    return std::format("{:08x}", Crc32(span));
}

} // namespace

SaveShareFormat SaveShareFormat::ForGameId(StrView game_id) {
    const usize dot = game_id.find('.');
    const StrView raw_stem = dot == StrView::npos ? game_id : game_id.substr(0u, dot);
    Str stem;
    stem.reserve(raw_stem.size());
    for (const char ch : raw_stem) {
        if (IsAsciiAlnum(ch)) stem.push_back(ToUpperAsciiChar(ch));
    }
    if (stem.empty())
        return SaveShareFormat{.prefix = "SAVES1:", .page_prefix = "SAVEP1:", .magic = {'S', 'V', 'S', 'V'}};
    const char first = stem.front();
    const char last = stem.size() >= 2u ? stem.back() : 'V';
    return SaveShareFormat{
        .prefix = stem + "S1:",
        .page_prefix = stem + "P1:",
        .magic = {first, last, 'S', 'V'},
    };
}

StrView SaveShareKindName(SaveShareKind kind) noexcept {
    switch (kind) {
    case SaveShareKind::MemoryCard:
        return "memory_card";
    case SaveShareKind::SaveSlot:
        return "save_slot";
    case SaveShareKind::SaveState:
        return "save_state";
    case SaveShareKind::MemoryCardBundle:
        return "memory_card_bundle";
    }
    return "unknown";
}

Expected<Str, Str> EncodeSaveString(SaveShareKind kind, ByteSpan raw_bytes, const SaveShareFormat& format) {
    if (!format.Valid()) return std::unexpected(Str{"save share format prefix is empty"});
    if (!IsValidKind(static_cast<u8>(kind))) return std::unexpected(Str{"invalid save share kind"});
    if (raw_bytes.size() > kSaveShareMaxDecompressedBytes - kSaveShareHeaderBytes) {
        return std::unexpected(Str{"save payload exceeds maximum shareable size"});
    }

    std::vector<byte> frame(kSaveShareHeaderBytes + raw_bytes.size());
    std::memcpy(frame.data(), format.magic.data(), format.magic.size());
    frame[kHeaderVersionOffset] = byte{kSaveShareVersion};
    frame[kHeaderKindOffset] = byte{static_cast<u8>(kind)};
    StoreLe<u16>(frame.data() + kHeaderFlagsOffset, 0u);
    StoreLe<u32>(frame.data() + kHeaderRawLenOffset, static_cast<u32>(raw_bytes.size()));
    StoreLe<u32>(frame.data() + kHeaderCrcOffset, Crc32(raw_bytes));
    if (!raw_bytes.empty()) std::memcpy(frame.data() + kSaveShareHeaderBytes, raw_bytes.data(), raw_bytes.size());

    const auto compressed = io::ZstdCompress(frame, kSaveShareZstdLevel);
    if (!compressed) return std::unexpected(Str{"zstd compression failed for save share payload"});

    Str encoded = format.prefix;
    encoded += EncodeBase64Url(*compressed);
    return encoded;
}

Expected<SaveShareDecoded, Str> DecodeSaveString(StrView encoded, const SaveShareFormat& format) {
    if (!format.Valid()) return std::unexpected(Str{"save share format prefix is empty"});
    if (encoded.size() > kSaveShareMaxEncodedChars) {
        return std::unexpected(Str{"save share string exceeds maximum size"});
    }

    const Str compact = StripAsciiWhitespace(encoded);

    const StrView view{compact};
    if (!view.starts_with(format.prefix)) {
        return std::unexpected(Str{"save share string missing expected prefix "} + format.prefix);
    }

    const auto compressed = DecodeBase64Url(view.substr(format.prefix.size()));
    if (!compressed) return std::unexpected(compressed.error());

    const auto frame = io::ZstdDecompress(*compressed, kSaveShareMaxDecompressedBytes);
    if (!frame) {
        if (frame.error() == io::ZstdError::OutputTooLarge) {
            return std::unexpected(Str{"save share payload exceeds safe decompressed size limit"});
        }
        return std::unexpected(Str{"save share zstd decompression failed"});
    }

    if (frame->size() < kSaveShareHeaderBytes) {
        return std::unexpected(Str{"decoded save share header is truncated"});
    }
    if (std::memcmp(frame->data(), format.magic.data(), format.magic.size()) != 0) {
        return std::unexpected(Str{"save share magic mismatch"});
    }
    if (std::to_integer<u8>((*frame)[kHeaderVersionOffset]) != kSaveShareVersion) {
        return std::unexpected(Str{"unsupported save share version"});
    }
    const u8 raw_kind = std::to_integer<u8>((*frame)[kHeaderKindOffset]);
    if (!IsValidKind(raw_kind)) {
        return std::unexpected(Str{"unsupported save share kind"});
    }
    const u16 flags = LoadLe<u16>(frame->data() + kHeaderFlagsOffset);
    if (flags != 0u) {
        return std::unexpected(Str{"unsupported save share header flags"});
    }
    const u32 raw_len = LoadLe<u32>(frame->data() + kHeaderRawLenOffset);
    const usize body_len = frame->size() - kSaveShareHeaderBytes;
    if (static_cast<usize>(raw_len) != body_len) {
        return std::unexpected(Str{"save share payload length mismatch"});
    }

    const ByteSpan body{frame->data() + kSaveShareHeaderBytes, body_len};
    const u32 expected_crc = LoadLe<u32>(frame->data() + kHeaderCrcOffset);
    if (Crc32(body) != expected_crc) {
        return std::unexpected(Str{"save share CRC-32 verification failed"});
    }

    SaveShareDecoded decoded;
    decoded.kind = static_cast<SaveShareKind>(raw_kind);
    decoded.flags = flags;
    decoded.raw_bytes.assign(body.begin(), body.end());
    return decoded;
}

Expected<std::vector<byte>, Str> PackCardBundle(Span<const SaveShareCardEntry> cards) {
    if (cards.empty() || cards.size() > kSaveShareMaxCards) {
        return std::unexpected(Str{"card bundle must contain between 1 and 8 cards"});
    }

    std::array<bool, kSaveShareMaxCards> seen{};
    usize total_bytes = kBundleHeaderBytes;
    for (const auto& entry : cards) {
        if (entry.card_index >= kSaveShareMaxCards) {
            return std::unexpected(Str{"card bundle index out of range (0..7)"});
        }
        if (seen[entry.card_index]) {
            return std::unexpected(Str{"duplicate card index in card bundle"});
        }
        seen[entry.card_index] = true;
        if (entry.bytes.empty() || entry.bytes.size() > kSaveShareMaxDecompressedBytes) {
            return std::unexpected(Str{"invalid card image size in card bundle"});
        }
        if (total_bytes + kBundleEntryHeaderBytes + entry.bytes.size() >
            kSaveShareMaxDecompressedBytes - kSaveShareHeaderBytes) {
            return std::unexpected(Str{"card bundle exceeds maximum shareable size"});
        }
        total_bytes += kBundleEntryHeaderBytes + entry.bytes.size();
    }

    std::vector<byte> out(total_bytes, byte{0u});
    out[0u] = byte{static_cast<u8>(cards.size())};
    usize offset = kBundleHeaderBytes;
    for (const auto& entry : cards) {
        out[offset] = byte{entry.card_index};
        StoreLe<u32>(out.data() + offset + kBundleEntryLenOffset, static_cast<u32>(entry.bytes.size()));
        offset += kBundleEntryHeaderBytes;
        std::memcpy(out.data() + offset, entry.bytes.data(), entry.bytes.size());
        offset += entry.bytes.size();
    }
    return out;
}

Expected<std::vector<SaveShareCardEntry>, Str> UnpackCardBundle(ByteSpan raw_bytes) {
    if (raw_bytes.size() < kBundleHeaderBytes) {
        return std::unexpected(Str{"card bundle header is truncated"});
    }
    const u8 card_count = std::to_integer<u8>(raw_bytes[0u]);
    if (card_count == 0u || card_count > kSaveShareMaxCards) {
        return std::unexpected(Str{"card bundle count must be between 1 and 8"});
    }
    if (raw_bytes[1u] != byte{0u} || raw_bytes[2u] != byte{0u} || raw_bytes[kBundleReservedByte3] != byte{0u}) {
        return std::unexpected(Str{"card bundle header reserved bytes must be zero"});
    }

    std::array<bool, kSaveShareMaxCards> seen{};
    std::vector<SaveShareCardEntry> out;
    out.reserve(card_count);
    usize offset = kBundleHeaderBytes;

    for (u8 i = 0u; i < card_count; ++i) {
        if (raw_bytes.size() - offset < kBundleEntryHeaderBytes) {
            return std::unexpected(Str{"card bundle entry header is truncated"});
        }
        const u8 card_index = std::to_integer<u8>(raw_bytes[offset]);
        if (card_index >= kSaveShareMaxCards || seen[card_index]) {
            return std::unexpected(Str{"invalid or duplicate card index in card bundle"});
        }
        if (raw_bytes[offset + 1u] != byte{0u} || raw_bytes[offset + 2u] != byte{0u} ||
            raw_bytes[offset + kBundleReservedByte3] != byte{0u}) {
            return std::unexpected(Str{"card bundle entry reserved bytes must be zero"});
        }
        const u32 card_len = LoadLe<u32>(raw_bytes.data() + offset + kBundleEntryLenOffset);
        offset += kBundleEntryHeaderBytes;
        if (card_len == 0u || card_len > raw_bytes.size() - offset) {
            return std::unexpected(Str{"card bundle entry length out of bounds"});
        }
        seen[card_index] = true;
        SaveShareCardEntry entry;
        entry.card_index = card_index;
        entry.bytes.assign(raw_bytes.begin() + static_cast<isize>(offset),
                           raw_bytes.begin() + static_cast<isize>(offset + card_len));
        out.push_back(std::move(entry));
        offset += card_len;
    }

    if (offset != raw_bytes.size()) {
        return std::unexpected(Str{"card bundle contains trailing bytes"});
    }
    return out;
}

void FormatBlankMemoryCard(MutByteSpan card_128k) noexcept {
    if (card_128k.size() != kMemoryCardBytes) return;
    std::ranges::fill(card_128k, byte{0u});
    std::array<byte, kMemoryCardFrameBytes> header{};
    header[0u] = byte{'M'};
    header[1u] = byte{'C'};
    header[kCardFrameChecksumOffset] = byte{ComputeCardFrameChecksum(header.data())};
    std::ranges::copy(header, card_128k.begin());
    std::ranges::copy(header, card_128k.begin() + static_cast<isize>(kCardTestSectorFrame * kMemoryCardFrameBytes));

    std::array<byte, kMemoryCardFrameBytes> free_dir{};
    WriteCardDirFrame(free_dir.data(), kCardBlockStateFree, 0u, kCardNextBlockEnd);
    std::array<byte, kMemoryCardFrameBytes> broken_dir{};
    WriteCardDirFrame(broken_dir.data(), kCardBrokenSectorWord, 0u, kCardNextBlockEnd);
    for (usize frame = 1u; frame < kCardBrokenFrameEnd; ++frame) {
        const auto& src = frame <= kMemoryCardSlots ? free_dir : broken_dir;
        std::ranges::copy(src, card_128k.begin() + static_cast<isize>(frame * kMemoryCardFrameBytes));
    }
}

Opt<u32> FindFirstOccupiedMemoryCardSlot(ByteSpan card_128k) noexcept {
    if (!IsCardHeaderValid(card_128k)) return std::nullopt;
    for (u32 slot = 1u; slot <= kMemoryCardSlots; ++slot) {
        const byte* frame = card_128k.data() + (static_cast<usize>(slot) * kMemoryCardFrameBytes);
        if (std::to_integer<u8>(frame[kCardFrameChecksumOffset]) != ComputeCardFrameChecksum(frame)) continue;
        if (LoadLe<u32>(frame) == kCardBlockStateInUseFirst) return slot;
    }
    return std::nullopt;
}

Expected<std::vector<byte>, Str> ExtractMemoryCardSlot(ByteSpan card_128k, u32 slot_1based) {
    if (!IsCardHeaderValid(card_128k)) {
        return std::unexpected(Str{"invalid 128 KiB memory card image"});
    }
    if (slot_1based < 1u || slot_1based > kMemoryCardSlots) {
        return std::unexpected(Str{"memory card slot must be in range 1..15"});
    }
    const auto slot_idx = static_cast<usize>(slot_1based);
    const byte* frame = card_128k.data() + (slot_idx * kMemoryCardFrameBytes);
    if (std::to_integer<u8>(frame[kCardFrameChecksumOffset]) != ComputeCardFrameChecksum(frame)) {
        return std::unexpected(Str{"memory card slot directory checksum mismatch"});
    }
    if (LoadLe<u32>(frame) != kCardBlockStateInUseFirst) {
        return std::unexpected(Str{"requested memory card slot is empty"});
    }

    std::vector<byte> out(kMemoryCardSlotBytes);
    std::memcpy(out.data(), frame, kMemoryCardFrameBytes);
    std::memcpy(out.data() + kMemoryCardFrameBytes, card_128k.data() + (slot_idx * kMemoryCardBlockBytes),
                kMemoryCardBlockBytes);
    return out;
}

Expected<u32, Str> InsertMemoryCardSlot(MutByteSpan card_128k, ByteSpan slot_8320, Opt<u32> target_slot_1based) {
    if (card_128k.size() != kMemoryCardBytes) {
        return std::unexpected(Str{"destination memory card must be 131072 bytes"});
    }
    if (slot_8320.size() != kMemoryCardSlotBytes) {
        return std::unexpected(Str{"single save slot payload must be 8320 bytes"});
    }
    const u32 dir_state = LoadLe<u32>(slot_8320.data());
    if (dir_state != kCardBlockStateInUseFirst) {
        return std::unexpected(Str{"single save slot directory state is invalid"});
    }
    if (std::to_integer<u8>(slot_8320[kCardFrameChecksumOffset]) != ComputeCardFrameChecksum(slot_8320.data())) {
        return std::unexpected(Str{"single save slot directory checksum mismatch"});
    }
    if (!IsCardHeaderValid(card_128k)) {
        FormatBlankMemoryCard(card_128k);
    }

    u32 dest_slot = 0u;
    if (target_slot_1based.has_value()) {
        if (*target_slot_1based < 1u || *target_slot_1based > kMemoryCardSlots) {
            return std::unexpected(Str{"target memory card slot must be in range 1..15"});
        }
        dest_slot = *target_slot_1based;
    } else {
        for (u32 slot = 1u; slot <= kMemoryCardSlots; ++slot) {
            const byte* frame = card_128k.data() + (static_cast<usize>(slot) * kMemoryCardFrameBytes);
            const u32 state = LoadLe<u32>(frame);
            if ((state & kCardBlockStateMask) == kCardBlockStateFree) {
                dest_slot = slot;
                break;
            }
        }
        if (dest_slot == 0u) {
            return std::unexpected(Str{"memory card has no free slots available"});
        }
    }

    const auto slot_idx = static_cast<usize>(dest_slot);
    byte* dst_frame = card_128k.data() + (slot_idx * kMemoryCardFrameBytes);
    std::memcpy(dst_frame, slot_8320.data(), kMemoryCardFrameBytes);
    dst_frame[kCardFrameChecksumOffset] = byte{ComputeCardFrameChecksum(dst_frame)};
    std::memcpy(card_128k.data() + (slot_idx * kMemoryCardBlockBytes), slot_8320.data() + kMemoryCardFrameBytes,
                kMemoryCardBlockBytes);
    return dest_slot;
}

Expected<std::vector<Str>, Str> SplitSaveStringForQr(StrView share_string, const SaveShareFormat& format) {
    if (!format.Valid()) return std::unexpected(Str{"save share format is invalid"});
    const Str compact = StripAsciiWhitespace(share_string);
    if (compact.empty()) return std::unexpected(Str{"save share string is empty"});
    if (!StrView{compact}.starts_with(format.prefix)) {
        return std::unexpected(Str{"save share string missing expected prefix "} + format.prefix);
    }
    if (compact.size() <= kSaveShareSingleQrMaxChars) {
        return std::vector<Str>{compact};
    }

    const usize total_pages = (compact.size() + kSaveShareQrChunkChars - 1u) / kSaveShareQrChunkChars;
    if (total_pages > kSaveShareMaxQrPages) {
        return std::unexpected(Str{"save share string requires too many QR pages"});
    }
    const Str id = FormatCrcHexId(compact);
    std::vector<Str> pages;
    pages.reserve(total_pages);
    for (usize page_idx = 0u; page_idx < total_pages; ++page_idx) {
        const usize offset = page_idx * kSaveShareQrChunkChars;
        const usize len = std::min(kSaveShareQrChunkChars, compact.size() - offset);
        pages.push_back(std::format("{}{}/{}:{}:{}", format.page_prefix, page_idx + 1u, total_pages, id,
                                    StrView{compact}.substr(offset, len)));
    }
    return pages;
}

Expected<SaveShareQrPage, Str> ParseSaveShareQrPage(StrView text, const SaveShareFormat& format) {
    if (!format.Valid()) return std::unexpected(Str{"save share format is invalid"});
    const Str compact = StripAsciiWhitespace(text);
    const StrView view{compact};
    if (!view.starts_with(format.page_prefix)) {
        return std::unexpected(Str{"QR page missing expected prefix "} + format.page_prefix);
    }
    const StrView rest = view.substr(format.page_prefix.size());
    const usize slash = rest.find('/');
    if (slash == StrView::npos) return std::unexpected(Str{"QR page missing index/total separator"});
    const usize colon1 = rest.find(':', slash + 1u);
    if (colon1 == StrView::npos) return std::unexpected(Str{"QR page missing id separator"});
    const usize colon2 = rest.find(':', colon1 + 1u);
    if (colon2 == StrView::npos) return std::unexpected(Str{"QR page missing chunk separator"});

    const auto idx = ParseIntegerExact<u32>(rest.substr(0u, slash));
    const auto total = ParseIntegerExact<u32>(rest.substr(slash + 1u, colon1 - (slash + 1u)));
    if (!idx || !total || *total == 0u || *total > kSaveShareMaxQrPages || *idx == 0u || *idx > *total) {
        return std::unexpected(Str{"QR page index/total out of valid range"});
    }
    const StrView id = rest.substr(colon1 + 1u, colon2 - (colon1 + 1u));
    const bool valid_id = id.size() == kQrIdHexChars && std::ranges::all_of(id, [](char c) noexcept {
                              return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
                          });
    if (!valid_id) {
        return std::unexpected(Str{"QR page id must be 8 lowercase hex digits"});
    }
    const StrView chunk = rest.substr(colon2 + 1u);
    if (chunk.empty() || chunk.size() > kSaveShareQrChunkChars) {
        return std::unexpected(Str{"QR page chunk size is invalid"});
    }
    return SaveShareQrPage{
        .index = *idx,
        .total = *total,
        .id = Str{id},
        .chunk = Str{chunk},
    };
}

void SaveShareQrAssembler::Reset() noexcept {
    m_id.clear();
    m_total = 0u;
    m_received = 0u;
    m_chunks.clear();
    m_present.clear();
}

Expected<SaveShareQrAssembler::FeedResult, Str> SaveShareQrAssembler::Feed(StrView text,
                                                                           const SaveShareFormat& format) {
    if (!format.Valid()) return std::unexpected(Str{"save share format is invalid"});
    const Str compact = StripAsciiWhitespace(text);
    const StrView view{compact};
    if (view.starts_with(format.prefix)) {
        Reset();
        return FeedResult{
            .complete = true,
            .received = 1u,
            .total = 1u,
            .id = FormatCrcHexId(view),
            .reassembled = compact,
        };
    }

    const auto page = ParseSaveShareQrPage(view, format);
    if (!page) return std::unexpected(page.error());

    if (m_id.empty()) {
        m_id = page->id;
        m_total = page->total;
        m_received = 0u;
        m_chunks.assign(m_total, {});
        m_present.assign(m_total, 0u);
    } else if (m_id != page->id || m_total != page->total) {
        return std::unexpected(Str{"QR page belongs to a different save export session"});
    }

    const auto slot = static_cast<usize>(page->index - 1u);
    if (m_present[slot] == 0u) {
        m_present[slot] = 1u;
        ++m_received;
    }
    m_chunks[slot] = page->chunk;

    FeedResult res{
        .complete = false,
        .received = m_received,
        .total = m_total,
        .id = m_id,
    };
    if (m_received < m_total) return res;

    Str combined;
    usize total_len = 0u;
    for (const Str& part : m_chunks) total_len += part.size();
    combined.reserve(total_len);
    for (const Str& part : m_chunks) combined += part;

    const Str actual_id = FormatCrcHexId(combined);
    const Str expected_id = m_id;
    Reset();
    if (actual_id != expected_id) {
        return std::unexpected(Str{"reassembled QR payload CRC-32 id mismatch"});
    }
    res.complete = true;
    res.reassembled = std::move(combined);
    return res;
}

Expected<QrCodeBitmap, Str> EncodeQrCode(StrView ascii_text) {
    if (ascii_text.empty()) return std::unexpected(Str{"QR payload is empty"});
    const Str owned{ascii_text};
    std::array<u8, qrcodegen_BUFFER_LEN_MAX> temp_buf{};
    std::array<u8, qrcodegen_BUFFER_LEN_MAX> qr_buf{};
    const bool ok = qrcodegen_encodeText(owned.c_str(), temp_buf.data(), qr_buf.data(), qrcodegen_Ecc_LOW,
                                         qrcodegen_VERSION_MIN, qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true);
    if (!ok) return std::unexpected(Str{"QR payload exceeds ISO/IEC 18004 capacity"});

    const i32 size = qrcodegen_getSize(qr_buf.data());
    if (size <= 0) return std::unexpected(Str{"invalid QR matrix dimension"});
    const auto u_size = static_cast<u32>(size);
    QrCodeBitmap out{
        .module_size = u_size,
        .quiet_zone = kSaveShareQrQuietZone,
        .modules = std::vector<u8>(static_cast<usize>(u_size) * u_size, 0u),
    };
    for (i32 y = 0; y < size; ++y) {
        for (i32 x = 0; x < size; ++x) {
            out.modules[static_cast<usize>(y) * u_size + static_cast<usize>(x)] =
                qrcodegen_getModule(qr_buf.data(), x, y) ? 1u : 0u;
        }
    }
    return out;
}

std::vector<u8> RenderQrCodeRgba8(const QrCodeBitmap& qr, u32 scale, u32& out_width, u32& out_height) {
    const u32 effective_scale = std::max(1u, scale);
    const u32 total_modules = qr.module_size + (2u * qr.quiet_zone);
    out_width = total_modules * effective_scale;
    out_height = total_modules * effective_scale;
    std::vector<u8> rgba(static_cast<usize>(out_width) * out_height * kRgbaBytesPerPixel, kRgbaOpaque);
    if (qr.module_size == 0u || qr.modules.size() < static_cast<usize>(qr.module_size) * qr.module_size) return rgba;

    for (u32 my = 0u; my < qr.module_size; ++my) {
        for (u32 mx = 0u; mx < qr.module_size; ++mx) {
            if (qr.modules[static_cast<usize>(my) * qr.module_size + mx] == 0u) continue;
            const u32 px0 = (qr.quiet_zone + mx) * effective_scale;
            const u32 py0 = (qr.quiet_zone + my) * effective_scale;
            for (u32 sy = 0u; sy < effective_scale; ++sy) {
                const usize row_base = static_cast<usize>(py0 + sy) * out_width;
                for (u32 sx = 0u; sx < effective_scale; ++sx) {
                    const usize dst = (row_base + px0 + sx) * kRgbaBytesPerPixel;
                    rgba[dst] = 0u;
                    rgba[dst + 1u] = 0u;
                    rgba[dst + 2u] = 0u;
                    rgba[dst + kRgbaAlphaOffset] = kRgbaOpaque;
                }
            }
        }
    }
    return rgba;
}

} // namespace core
