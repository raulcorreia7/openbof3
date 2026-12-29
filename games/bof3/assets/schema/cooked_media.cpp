#include "cooked_codec_internal.hpp"

#include <algorithm>

namespace bof3 {

using namespace ::core;
namespace internal {

constexpr usize kMinRenderImageWireBytes = 32u;
constexpr usize kMinBattleStepWireBytes = 8u;
constexpr usize kMinSparseRenderImageWireBytes = 36u;
constexpr usize kMinBattleAnimShardEntryWireBytes = 28u;

void WriteRenderImage(CookedWriter& w, const sim::RenderImage& img) {
    w(img.x, img.y, img.w, img.h, img.width, img.height, img.layer);
    w.Bytes(img.view.empty() ? ByteSpan{img.rgba} : img.view);
}

bool ReadRenderImage(CookedReader& r, sim::RenderImage& img) {
    img.view = {};
    return r(img.x, img.y, img.w, img.h, img.width, img.height, img.layer, img.rgba);
}

template <class Ar, class ClipT> void VisitClip(Ar& ar, ClipT& clip) {
    ar(clip.loop_start);
    ar.Vec(clip.frames, [](Ar& a, auto& img) { ArchiveRenderImage(a, img); }, kMinRenderImageWireBytes);
    ar.Vec(clip.steps, [](Ar& a, auto& step) { a(step.end_tick, step.frame); }, kMinBattleStepWireBytes);
}

void WriteClip(CookedWriter& w, const BattleClip& clip) {
    VisitClip(w, clip);
}

bool ReadClip(CookedReader& r, BattleClip& clip) {
    VisitClip(r, clip);
    return r.Ok();
}

} // namespace internal

namespace {

bool IsPopulated(const BattleAnimation& anim) noexcept {
    return !anim.idle.frames.empty() || !anim.attack.frames.empty();
}

} // namespace

std::vector<byte> EncodeRenderImageTable(Span<const sim::RenderImage> images, bool sparse) {
    std::vector<byte> out;
    internal::CookedWriter w(out);
    w(sparse, static_cast<u32>(images.size()));
    if (!sparse) {
        for (const sim::RenderImage& img : images) internal::WriteRenderImage(w, img);
        return out;
    }
    u32 populated = 0u;
    for (const sim::RenderImage& img : images) {
        if (!img.rgba.empty() || !img.view.empty() || img.width != 0u) ++populated;
    }
    w.Scalar(populated);
    for (u32 i = 0u; i < static_cast<u32>(images.size()); ++i) {
        const sim::RenderImage& img = images[i];
        if (img.rgba.empty() && img.view.empty() && img.width == 0u) continue;
        w.Scalar(i);
        internal::WriteRenderImage(w, img);
    }
    return out;
}

Expected<std::vector<sim::RenderImage>, Str> DecodeRenderImageTable(ByteSpan bytes) {
    internal::CookedReader r(bytes);
    bool sparse = false;
    u32 total = 0u;
    if (!r.Scalar(sparse)) return std::unexpected(Str{"corrupt image table header"});
    const bool ok_total = sparse ? r.ReadCount<sim::RenderImage>(total, internal::kMaxSparseTableSlots, 0u)
                                 : r.ReadCount<sim::RenderImage>(total, internal::kMaxReasonableCount,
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
    if (!r.ReadCount<sim::RenderImage>(populated, total, internal::kMinSparseRenderImageWireBytes)) {
        return std::unexpected(Str{"corrupt sparse image count"});
    }
    for (u32 i = 0u; i < populated; ++i) {
        u32 slot = 0u;
        if (!r.Scalar(slot) || slot >= total || !internal::ReadRenderImage(r, out[slot])) {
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
        internal::CookedWriter w(buf);
        w(static_cast<u32>(anims.size()), static_cast<u32>(count));
        for (usize j = 0u; j < count; ++j) {
            const u32 slot = populated[offset + j];
            w.Scalar(slot);
            internal::WriteClip(w, anims[slot].idle);
            internal::WriteClip(w, anims[slot].attack);
        }
        shards.push_back(std::move(buf));
    }
    return shards;
}

Expected<void, Str> DecodeBattleAnimationShard(ByteSpan bytes, std::vector<BattleAnimation>& out) {
    internal::CookedReader r(bytes);
    u32 total = 0u;
    u32 count = 0u;
    if (!r.ReadCount<BattleAnimation>(total, internal::kMaxSparseTableSlots, 0u) ||
        !r.ReadCount<BattleAnimation>(count, total, internal::kMinBattleAnimShardEntryWireBytes)) {
        return std::unexpected(Str{"corrupt animation shard"});
    }
    if (out.size() < total) out.resize(total);
    for (u32 i = 0u; i < count; ++i) {
        u32 slot = 0u;
        if (!r.Scalar(slot) || slot >= total || !internal::ReadClip(r, out[slot].idle) ||
            !internal::ReadClip(r, out[slot].attack)) {
            return std::unexpected(Str{"corrupt animation entry"});
        }
    }
    return {};
}

} // namespace bof3
