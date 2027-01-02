#pragma once

// Offline compact save export/import codec (Zstd-19 + IEEE CRC-32 + Base64url),
// offline QR code matrix/RGBA8 rendering with ISO/IEC 18004 quiet zone,
// paged QR chunking + order-independent reassembly, and 128 KiB card slot/bundle helpers.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <vector>

namespace core {

enum class SaveShareKind : u8 {
    MemoryCard = 1u,
    SaveSlot = 2u,
    SaveState = 3u,
    MemoryCardBundle = 4u,
};

inline constexpr usize kSaveShareHeaderBytes = 16u;
inline constexpr u8 kSaveShareVersion = 1u;
inline constexpr i32 kSaveShareZstdLevel = 19;
inline constexpr usize kSaveShareMaxCards = 8u;
inline constexpr usize kSaveShareMaxDecompressedBytes = (1024u * 1024u) + 1024u;
inline constexpr usize kSaveShareMaxEncodedChars = 2u * 1024u * 1024u;

inline constexpr usize kSaveShareSingleQrMaxChars = 2200u;
inline constexpr usize kSaveShareQrChunkChars = 1500u;
inline constexpr u32 kSaveShareQrQuietZone = 4u;
inline constexpr u32 kSaveShareMaxQrPages = 255u;

inline constexpr usize kMemoryCardBytes = 128u * 1024u;
inline constexpr usize kMemoryCardFrameBytes = 128u;
inline constexpr usize kMemoryCardBlockBytes = 8192u;
inline constexpr usize kMemoryCardSlotBytes = kMemoryCardFrameBytes + kMemoryCardBlockBytes;
inline constexpr u32 kMemoryCardSlots = 15u;

struct SaveShareFormat {
    Str prefix{};
    Str page_prefix{};
    std::array<char, 4u> magic{'S', 'V', 'S', 'V'};

    [[nodiscard]] bool Valid() const noexcept { return !prefix.empty() && !page_prefix.empty(); }

    // Derives stable, game-agnostic wire prefixes and 4-byte magic from an active game_id.
    [[nodiscard]] static SaveShareFormat ForGameId(StrView game_id);
};

struct SaveShareDecoded {
    SaveShareKind kind = SaveShareKind::MemoryCard;
    u16 flags = 0u;
    std::vector<byte> raw_bytes{};
};

struct SaveShareCardEntry {
    u8 card_index = 0u;
    std::vector<byte> bytes{};
};

struct SaveShareQrPage {
    u32 index = 0u;
    u32 total = 0u;
    Str id{};
    Str chunk{};
};

struct QrCodeBitmap {
    u32 module_size = 0u;
    u32 quiet_zone = kSaveShareQrQuietZone;
    std::vector<u8> modules{}; // Row-major module_size x module_size (0 = light, 1 = dark).
};

// Order-independent reassembler accepting either a single share string or paged QR chunks
// (<page_prefix><idx>/<total>:<id>:<chunk>) in any order and verifying CRC-32 id on completion.
class SaveShareQrAssembler {
public:
    struct FeedResult {
        bool complete = false;
        u32 received = 0u;
        u32 total = 0u;
        Str id{};
        Str reassembled{};
    };

    void Reset() noexcept;
    [[nodiscard]] bool Active() const noexcept { return !m_id.empty(); }
    [[nodiscard]] u32 ReceivedCount() const noexcept { return m_received; }
    [[nodiscard]] u32 TotalCount() const noexcept { return m_total; }
    [[nodiscard]] Expected<FeedResult, Str> Feed(StrView text, const SaveShareFormat& format);

private:
    Str m_id{};
    u32 m_total = 0u;
    u32 m_received = 0u;
    std::vector<Str> m_chunks{};
    std::vector<u8> m_present{};
};

[[nodiscard]] StrView SaveShareKindName(SaveShareKind kind) noexcept;

// Encodes raw save bytes as `<prefix><base64url-no-padding>` over a Zstd-19 compressed
// 16-byte little-endian header (magic[4], version=1, kind, flags=0, raw_len, crc32) + body.
[[nodiscard]] Expected<Str, Str> EncodeSaveString(SaveShareKind kind, ByteSpan raw_bytes,
                                                  const SaveShareFormat& format);

// Strips surrounding and internal ASCII whitespace, verifies prefix, base64url, bounded Zstd
// decompression (zip-bomb safe), 16-byte header invariants, length, and IEEE 802.3 CRC-32.
[[nodiscard]] Expected<SaveShareDecoded, Str> DecodeSaveString(StrView encoded, const SaveShareFormat& format);

// Splits a complete share string into 1 page (when <= 2200 ASCII chars) or sequential 1500-char
// paged QR strings (`<page_prefix><idx>/<total>:<id>:<chunk>` where <id> is 8-hex IEEE CRC-32).
[[nodiscard]] Expected<std::vector<Str>, Str> SplitSaveStringForQr(StrView share_string, const SaveShareFormat& format);
[[nodiscard]] Expected<SaveShareQrPage, Str> ParseSaveShareQrPage(StrView text, const SaveShareFormat& format);

// Encodes ASCII text into an ISO/IEC 18004 QR code bitmap (ECC-L) and renders crisp nearest-neighbor RGBA8.
[[nodiscard]] Expected<QrCodeBitmap, Str> EncodeQrCode(StrView ascii_text);
[[nodiscard]] std::vector<u8> RenderQrCodeRgba8(const QrCodeBitmap& qr, u32 scale, u32& out_width, u32& out_height);

// Packs/unpacks multi-card bundles (kind = 4):
// [u8 card_count (1..8) | u8 reserved[3] | repeated { u8 card_index, u8 reserved[3], u32 card_len, u8 bytes[] }]
[[nodiscard]] Expected<std::vector<byte>, Str> PackCardBundle(Span<const SaveShareCardEntry> cards);
[[nodiscard]] Expected<std::vector<SaveShareCardEntry>, Str> UnpackCardBundle(ByteSpan raw_bytes);

// Standard 128 KiB block-addressed memory card slot helpers (128 B directory frame + 8,192 B data block = 8,320 B).
void FormatBlankMemoryCard(MutByteSpan card_128k) noexcept;
[[nodiscard]] Opt<u32> FindFirstOccupiedMemoryCardSlot(ByteSpan card_128k) noexcept;
[[nodiscard]] Expected<std::vector<byte>, Str> ExtractMemoryCardSlot(ByteSpan card_128k, u32 slot_1based);
[[nodiscard]] Expected<u32, Str> InsertMemoryCardSlot(MutByteSpan card_128k, ByteSpan slot_8320,
                                                      Opt<u32> target_slot_1based = std::nullopt);

} // namespace core
