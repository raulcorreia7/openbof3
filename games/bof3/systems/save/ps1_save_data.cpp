#include <bof3/systems/save/ps1_save_data.hpp>
#include <engine/core/bytes.hpp>

#include <algorithm>
#include <cstring>

namespace bof3::save {
namespace {

constexpr u32 kCrc32cPoly = 0x82F63B78u;
constexpr usize kCrcTableSize = 256u;
constexpr u32 kBitsPerByte = 8u;
constexpr u32 kByteMask = 0xFFu;
constexpr usize kObsVersionOffset = 4u;
constexpr usize kObsLengthOffset = 8u;
constexpr usize kObsCrcOffset = 12u;
constexpr u8 kSjisAlphaLead = 0x82u;
constexpr u8 kSjisUpperBase = 0x60u;
constexpr u8 kSjisLowerBase = 0x81u;
constexpr u8 kSjisDigitBase = 0x4Fu;
constexpr u8 kSjisSpaceLead = 0x81u;
constexpr u8 kSjisSpaceTrail = 0x40u;
constexpr u32 kChecksumMask16 = 0xFFFFu;
constexpr usize kPartyOrderCount = 3u;
constexpr u8 kIconDisplayThreeFrames = 0x13u;
constexpr usize kObsMaxBytes = kPs1MemCardBlockBytes - kObsExtensionOffset; // 512 bytes
constexpr usize kObsHeaderBytes = sizeof(u32) * 4u; // magic, version, payload_len, payload_crc32c
constexpr usize kMaxSjisChars = 31u;                // 62 bytes + NUL terminator in 64-byte title field

[[nodiscard]] consteval std::array<u32, kCrcTableSize> MakeCrc32cTable() noexcept {
    std::array<u32, kCrcTableSize> table{};
    for (usize i = 0u; i < kCrcTableSize; ++i) {
        u32 c = static_cast<u32>(i);
        for (u32 bit = 0u; bit < kBitsPerByte; ++bit) {
            c = (c & 1u) != 0u ? ((c >> 1u) ^ kCrc32cPoly) : (c >> 1u);
        }
        table[i] = c;
    }
    return table;
}

constexpr std::array<u32, kCrcTableSize> kCrc32cTable = MakeCrc32cTable();

void EncodeAsciiToFullWidthSjis(StrView ascii, u8* dst, usize dst_bytes) noexcept {
    std::memset(dst, 0, dst_bytes);
    usize out = 0u;
    for (usize i = 0u; i < ascii.size() && i < kMaxSjisChars && out + 2u < dst_bytes; ++i) {
        const auto ch = static_cast<u8>(ascii[i]);
        if (ch >= 'A' && ch <= 'Z') {
            dst[out++] = kSjisAlphaLead;
            dst[out++] = static_cast<u8>(kSjisUpperBase + (ch - 'A'));
        } else if (ch >= 'a' && ch <= 'z') {
            dst[out++] = kSjisAlphaLead;
            dst[out++] = static_cast<u8>(kSjisLowerBase + (ch - 'a'));
        } else if (ch >= '0' && ch <= '9') {
            dst[out++] = kSjisAlphaLead;
            dst[out++] = static_cast<u8>(kSjisDigitBase + (ch - '0'));
        } else {
            // Full-width space (0x81 0x40)
            dst[out++] = kSjisSpaceLead;
            dst[out++] = kSjisSpaceTrail;
        }
    }
}

void PutStr(std::vector<byte>& out, StrView s) {
    core::AppendLe<u16>(out, static_cast<u16>(s.size()));
    const auto* raw = reinterpret_cast<const byte*>(s.data());
    out.insert(out.end(), raw, raw + s.size());
}

[[nodiscard]] bool GetStr(core::ByteReader& r, Str& out) {
    const auto len = r.Le<u16>();
    if (!len || *len > r.Remaining()) return false;
    out.resize(*len);
    for (u16 i = 0u; i < *len; ++i) {
        const auto b = r.Le<u8>();
        if (!b) return false;
        out[i] = static_cast<char>(*b);
    }
    return true;
}

[[nodiscard]] std::vector<byte> SerializeObsPayload(const ObsExtension& ext) {
    std::vector<byte> out;
    core::AppendLe<u32>(out, ext.flags);
    core::AppendLe<u64>(out, ext.active_mod_hash);
    core::AppendLe<u32>(out, ext.sideband_rng_seed);
    PutStr(out, ext.area_slug);
    PutStr(out, ext.hero_full_name);
    core::AppendLe<u16>(out, static_cast<u16>(ext.enabled_mods.size()));
    for (const auto& mod : ext.enabled_mods) {
        PutStr(out, mod);
    }
    return out;
}

[[nodiscard]] Opt<ObsExtension> DeserializeObsPayload(ByteSpan payload, u32 version) {
    if (version != kObsExtensionVersion) return std::nullopt;
    core::ByteReader r{payload};
    ObsExtension ext{};
    ext.version = version;
    const auto flags = r.Le<u32>();
    const auto mod_hash = r.Le<u64>();
    const auto rng_seed = r.Le<u32>();
    if (!flags || !mod_hash || !rng_seed) return std::nullopt;
    ext.flags = *flags;
    ext.active_mod_hash = *mod_hash;
    ext.sideband_rng_seed = *rng_seed;
    if (!GetStr(r, ext.area_slug) || !GetStr(r, ext.hero_full_name)) return std::nullopt;
    const auto mod_count = r.Le<u16>();
    if (!mod_count || static_cast<usize>(*mod_count) > r.Remaining() / sizeof(u16)) return std::nullopt;
    ext.enabled_mods.resize(*mod_count);
    for (u16 i = 0u; i < *mod_count; ++i) {
        if (!GetStr(r, ext.enabled_mods[i])) return std::nullopt;
    }
    if (r.Remaining() != 0u) return std::nullopt;
    return ext;
}

} // namespace

u32 Crc32c(ByteSpan bytes) noexcept {
    u32 crc = ~0u;
    for (const byte b : bytes) {
        crc = kCrc32cTable[(crc ^ static_cast<u8>(b)) & kByteMask] ^ (crc >> kBitsPerByte);
    }
    return ~crc;
}

u16 ComputeRetailSaveChecksum(const RetailSaveData& data) noexcept {
    const auto* raw = reinterpret_cast<const u8*>(&data);
    u32 sum = 0u;
    for (usize i = 0u; i < kRetailSaveBlockSize; ++i) {
        if (i == kRetailSaveChecksumOffset || i == kRetailSaveChecksumOffset + 1u) {
            continue;
        }
        sum += raw[i];
    }
    return static_cast<u16>(sum & kChecksumMask16);
}

bool VerifyRetailSaveChecksum(const RetailSaveData& data) noexcept {
    return data.checksum == ComputeRetailSaveChecksum(data);
}

void FinalizeRetailSaveData(RetailSaveData& data) noexcept {
    const RetailCharacter& leader = data.characters[0];
    std::memcpy(data.summary.name, leader.name, sizeof(data.summary.name));
    for (usize i = 0u; i < kPartyOrderCount; ++i) {
        data.summary.party_order[i] = data.party.order[0][i];
    }
    data.summary.level = leader.level;
    data.summary.window_style = data.window_style;
    data.summary.window_clut = data.window_clut;
    data.summary.play_clock = data.play_clock;
    data.summary.exp = leader.exp;
    data.checksum = ComputeRetailSaveChecksum(data);
}

Ps1SaveFileHeader BuildRetailSaveHeader(StrView ascii_title) noexcept {
    Ps1SaveFileHeader hdr{};
    hdr.magic[0] = 'S';
    hdr.magic[1] = 'C';
    hdr.icon_display_flag = kIconDisplayThreeFrames;
    hdr.block_count = 1u;
    EncodeAsciiToFullWidthSjis(ascii_title, hdr.title_sjis, sizeof(hdr.title_sjis));
    return hdr;
}

Expected<std::array<byte, kPs1MemCardBlockBytes>, RetailSaveError>
EncodePs1SaveBlock(const RetailSaveData& data, StrView title, const ObsExtension* obs) {
    RetailSaveData copy = data;
    FinalizeRetailSaveData(copy);

    std::array<byte, kPs1MemCardBlockBytes> block{};
    const Ps1SaveFileHeader hdr = BuildRetailSaveHeader(title);
    std::memcpy(block.data(), &hdr, sizeof(hdr));
    std::memcpy(block.data() + kRetailSaveHeaderSize, &copy, sizeof(copy));

    if (obs != nullptr) {
        const std::vector<byte> payload = SerializeObsPayload(*obs);
        if (payload.size() > kObsMaxBytes - kObsHeaderBytes) {
            return std::unexpected(RetailSaveError::ObsTooLarge);
        }
        byte* ext_dst = block.data() + kObsExtensionOffset;
        core::StoreLe<u32>(ext_dst + 0u, kObsExtensionMagic);
        core::StoreLe<u32>(ext_dst + kObsVersionOffset, obs->version);
        core::StoreLe<u32>(ext_dst + kObsLengthOffset, static_cast<u32>(payload.size()));
        core::StoreLe<u32>(ext_dst + kObsCrcOffset, Crc32c(payload));
        if (!payload.empty()) {
            std::memcpy(ext_dst + kObsHeaderBytes, payload.data(), payload.size());
        }
    }
    return block;
}

Expected<DecodedPs1SaveBlock, RetailSaveError> DecodePs1SaveBlock(ByteSpan block_bytes) {
    if (block_bytes.size() < kRetailSaveFileSize) {
        return std::unexpected(RetailSaveError::InvalidSize);
    }

    DecodedPs1SaveBlock out{};
    std::memcpy(&out.header, block_bytes.data(), sizeof(out.header));
    if (out.header.magic[0] != 'S' || out.header.magic[1] != 'C') {
        return std::unexpected(RetailSaveError::InvalidHeaderMagic);
    }

    std::memcpy(&out.data, block_bytes.data() + kRetailSaveHeaderSize, sizeof(out.data));
    if (!VerifyRetailSaveChecksum(out.data)) {
        return std::unexpected(RetailSaveError::ChecksumMismatch);
    }

    if (block_bytes.size() >= kObsExtensionOffset + kObsHeaderBytes) {
        const byte* ext_src = block_bytes.data() + kObsExtensionOffset;
        const u32 magic = core::LoadLe<u32>(ext_src + 0u);
        if (magic == kObsExtensionMagic) {
            const u32 version = core::LoadLe<u32>(ext_src + kObsVersionOffset);
            const u32 payload_len = core::LoadLe<u32>(ext_src + kObsLengthOffset);
            const u32 expected_crc = core::LoadLe<u32>(ext_src + kObsCrcOffset);
            const usize remaining = block_bytes.size() - kObsExtensionOffset - kObsHeaderBytes;
            if (static_cast<usize>(payload_len) > kObsMaxBytes - kObsHeaderBytes ||
                static_cast<usize>(payload_len) > remaining) {
                return std::unexpected(RetailSaveError::ObsTooLarge);
            }
            const ByteSpan payload{ext_src + kObsHeaderBytes, static_cast<usize>(payload_len)};
            if (Crc32c(payload) != expected_crc) {
                return std::unexpected(RetailSaveError::ObsChecksumMismatch);
            }
            auto parsed = DeserializeObsPayload(payload, version);
            if (!parsed) {
                return std::unexpected(RetailSaveError::InvalidObsMagic);
            }
            out.obs = std::move(*parsed);
        }
    }
    return out;
}

} // namespace bof3::save
