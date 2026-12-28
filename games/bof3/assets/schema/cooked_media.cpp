#include "cooked_codec_internal.hpp"

#include <algorithm>

namespace bof3 {

using namespace ::core;
namespace internal {

constexpr usize kMinRenderImageWireBytes = 32u;
constexpr usize kMinBattleStepWireBytes = 8u;
constexpr usize kMinSparseRenderImageWireBytes = 36u;
constexpr usize kMinBattleAnimShardEntryWireBytes = 28u;

void WriteRenderImage(std::vector<byte>& out, const sim::RenderImage& img) {
    WriteF32(out, img.x);
    WriteF32(out, img.y);
    WriteF32(out, img.w);
    WriteF32(out, img.h);
    AppendLe<u32>(out, img.width);
    AppendLe<u32>(out, img.height);
    AppendLe<u32>(out, img.layer);
    const ByteSpan src = img.view.empty() ? ByteSpan{img.rgba} : img.view;
    WriteBytes(out, src);
}

bool ReadRenderImage(CookedReader& r, sim::RenderImage& img) {
    img.view = {};
    return ReadF32(r, img.x) && ReadF32(r, img.y) && ReadF32(r, img.w) && ReadF32(r, img.h) && ReadU32(r, img.width) &&
           ReadU32(r, img.height) && ReadU32(r, img.layer) && ReadBytes(r, img.rgba);
}

void WriteClip(std::vector<byte>& out, const BattleClip& clip) {
    AppendLe<u32>(out, clip.loop_start);
    AppendLe<u32>(out, static_cast<u32>(clip.frames.size()));
    for (const sim::RenderImage& img : clip.frames) WriteRenderImage(out, img);
    AppendLe<u32>(out, static_cast<u32>(clip.steps.size()));
    for (const BattleStep& step : clip.steps) {
        AppendLe<u32>(out, step.end_tick);
        AppendLe<u32>(out, step.frame);
    }
}

bool ReadClip(CookedReader& r, BattleClip& clip) {
    if (!ReadU32(r, clip.loop_start)) return false;
    u32 nf = 0u;
    if (!ReadCount<sim::RenderImage>(r, nf, kMaxReasonableCount, kMinRenderImageWireBytes)) return false;
    clip.frames.resize(nf);
    for (sim::RenderImage& img : clip.frames) {
        if (!ReadRenderImage(r, img)) return false;
    }
    u32 ns = 0u;
    if (!ReadCount<BattleStep>(r, ns, kMaxReasonableCount, kMinBattleStepWireBytes)) return false;
    clip.steps.resize(ns);
    for (BattleStep& step : clip.steps) {
        if (!ReadU32(r, step.end_tick) || !ReadU32(r, step.frame)) return false;
    }
    return true;
}

} // namespace internal

namespace {

bool IsPopulated(const BattleAnimation& anim) noexcept {
    return !anim.idle.frames.empty() || !anim.attack.frames.empty();
}

} // namespace

std::vector<byte> EncodeRenderImageTable(Span<const sim::RenderImage> images, bool sparse) {
    std::vector<byte> out;
    internal::WriteBool(out, sparse);
    AppendLe<u32>(out, static_cast<u32>(images.size()));
    if (!sparse) {
        for (const sim::RenderImage& img : images) internal::WriteRenderImage(out, img);
        return out;
    }
    u32 populated = 0u;
    for (const sim::RenderImage& img : images) {
        if (!img.rgba.empty() || !img.view.empty() || img.width != 0u) ++populated;
    }
    AppendLe<u32>(out, populated);
    for (u32 i = 0u; i < static_cast<u32>(images.size()); ++i) {
        const sim::RenderImage& img = images[i];
        if (img.rgba.empty() && img.view.empty() && img.width == 0u) continue;
        AppendLe<u32>(out, i);
        internal::WriteRenderImage(out, img);
    }
    return out;
}

Expected<std::vector<sim::RenderImage>, Str> DecodeRenderImageTable(ByteSpan bytes) {
    internal::CookedReader r(bytes);
    bool sparse = false;
    u32 total = 0u;
    if (!internal::ReadBool(r, sparse)) return std::unexpected(Str{"corrupt image table header"});
    const bool ok_total = sparse ? internal::ReadCount<sim::RenderImage>(r, total, internal::kMaxSparseTableSlots, 0u)
                                 : internal::ReadCount<sim::RenderImage>(r, total, internal::kMaxReasonableCount,
                                                                         internal::kMinRenderImageWireBytes);
    if (!ok_total) return std::unexpected(Str{"corrupt image table header"});
    std::vector<sim::RenderImage> out(total);
    if (!sparse) {
        for (sim::RenderImage& img : out) {
            if (!internal::ReadRenderImage(r, img)) return std::unexpected(Str{"corrupt dense image"});
        }
        return out;
    }
    u32 populated = 0u;
    if (!internal::ReadCount<sim::RenderImage>(r, populated, total, internal::kMinSparseRenderImageWireBytes)) {
        return std::unexpected(Str{"corrupt sparse image count"});
    }
    for (u32 i = 0u; i < populated; ++i) {
        u32 slot = 0u;
        if (!internal::ReadU32(r, slot) || slot >= total || !internal::ReadRenderImage(r, out[slot])) {
            return std::unexpected(Str{"corrupt sparse image entry"});
        }
    }
    return out;
}

std::vector<std::vector<byte>> EncodeBattleAnimationShards(Span<const BattleAnimation> anims,
                                                           u32 max_populated_per_shard) {
    const u32 cap = std::max(1u, max_populated_per_shard);
    std::vector<u32> populated;
    for (u32 i = 0u; i < static_cast<u32>(anims.size()); ++i) {
        if (IsPopulated(anims[i])) populated.push_back(i);
    }
    std::vector<std::vector<byte>> shards;
    for (usize offset = 0u; offset < populated.size(); offset += cap) {
        const usize count = std::min<usize>(cap, populated.size() - offset);
        std::vector<byte> buf;
        AppendLe<u32>(buf, static_cast<u32>(anims.size()));
        AppendLe<u32>(buf, static_cast<u32>(count));
        for (usize j = 0u; j < count; ++j) {
            const u32 slot = populated[offset + j];
            AppendLe<u32>(buf, slot);
            internal::WriteClip(buf, anims[slot].idle);
            internal::WriteClip(buf, anims[slot].attack);
        }
        shards.push_back(std::move(buf));
    }
    return shards;
}

Expected<void, Str> DecodeBattleAnimationShard(ByteSpan bytes, std::vector<BattleAnimation>& out) {
    internal::CookedReader r(bytes);
    u32 total = 0u;
    u32 count = 0u;
    if (!internal::ReadCount<BattleAnimation>(r, total, internal::kMaxSparseTableSlots, 0u) ||
        !internal::ReadCount<BattleAnimation>(r, count, total, internal::kMinBattleAnimShardEntryWireBytes)) {
        return std::unexpected(Str{"corrupt animation shard"});
    }
    if (out.size() < total) out.resize(total);
    for (u32 i = 0u; i < count; ++i) {
        u32 slot = 0u;
        if (!internal::ReadU32(r, slot) || slot >= total || !internal::ReadClip(r, out[slot].idle) ||
            !internal::ReadClip(r, out[slot].attack)) {
            return std::unexpected(Str{"corrupt animation entry"});
        }
    }
    return {};
}

} // namespace bof3
