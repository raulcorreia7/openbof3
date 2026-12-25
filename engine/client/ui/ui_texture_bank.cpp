#include <engine/client/ui_texture_bank.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <utility>

namespace client {

namespace {

[[nodiscard]] Expected<void, UITextureError> ValidateCommon(StrView name, u32 width, u32 height, UIUVRect uv,
                                                            Opt<UINineSliceBorders> nine_slice) noexcept {
    if (name.empty()) return std::unexpected(UITextureError::EmptyName);
    if (width == 0u || height == 0u) return std::unexpected(UITextureError::InvalidDimensions);
    if (!uv.IsValid()) return std::unexpected(UITextureError::InvalidUvRect);
    if (nine_slice.has_value() && !nine_slice->IsValidFor(width, height)) {
        return std::unexpected(UITextureError::InvalidNineSlice);
    }
    return {};
}

[[nodiscard]] f32 Lerp(f32 a, f32 b, f32 t) noexcept {
    return a + (b - a) * t;
}

} // namespace

struct UITextureBank::Impl {
    struct Slot {
        UISpriteSpec spec{};
        StrID name_id{};
        u32 generation = 1u;
        bool alive = false;
    };

    [[nodiscard]] u32 AllocateSlotIndex() {
        if (!free_list.empty()) {
            const u32 idx = free_list.back();
            free_list.pop_back();
            return idx;
        }
        const u32 idx = static_cast<u32>(slots.size());
        slots.emplace_back();
        return idx;
    }

    [[nodiscard]] Expected<UITextureHandle, UITextureError> InsertSpec(UISpriteSpec spec) {
        const StrID key{spec.name};
        if (name_index.contains(key)) return std::unexpected(UITextureError::DuplicateName);

        const u32 idx = AllocateSlotIndex();
        Slot& slot = slots[idx];
        if (slot.generation == 0u) slot.generation = 1u;
        slot.spec = std::move(spec);
        slot.name_id = key;
        slot.alive = true;
        name_index.emplace(key, idx);
        ++live_count;
        return UITextureHandle{.index = idx, .generation = slot.generation};
    }

    std::vector<Slot> slots;
    std::vector<u32> free_list;
    ankerl::unordered_dense::map<StrID, u32> name_index;
    usize live_count = 0u;
    u32 next_texture_slot = 1u;
};

UITextureBank::UITextureBank() : m_impl(core::MakeHeapBox<Impl>()) {}
UITextureBank::~UITextureBank() = default;
UITextureBank::UITextureBank(UITextureBank&&) noexcept = default;
UITextureBank& UITextureBank::operator=(UITextureBank&&) noexcept = default;

usize UITextureBank::LiveCount() const noexcept {
    return m_impl ? m_impl->live_count : 0u;
}

Expected<UITextureHandle, UITextureError> UITextureBank::RegisterRgba(StrView name, u32 width, u32 height,
                                                                      ByteSpan rgba8, UIUVRect uv,
                                                                      Opt<UINineSliceBorders> nine_slice) {
    if (auto ok = ValidateCommon(name, width, height, uv, nine_slice); !ok) return std::unexpected(ok.error());
    const usize expected_bytes = static_cast<usize>(width) * static_cast<usize>(height) * 4u;
    if (rgba8.size() != expected_bytes) return std::unexpected(UITextureError::InvalidPixelBuffer);

    UISpriteSpec spec{};
    spec.name = Str{name};
    spec.texture_slot = m_impl->next_texture_slot++;
    spec.width = width;
    spec.height = height;
    spec.uv = uv;
    spec.has_nine_slice = nine_slice.has_value();
    if (nine_slice.has_value()) spec.nine_slice = *nine_slice;
    spec.rgba8.assign(rgba8.begin(), rgba8.end());
    return m_impl->InsertSpec(std::move(spec));
}

Expected<UITextureHandle, UITextureError> UITextureBank::RegisterSlot(StrView name, u32 texture_slot, u32 width,
                                                                      u32 height, UIUVRect uv,
                                                                      Opt<UINineSliceBorders> nine_slice) {
    if (auto ok = ValidateCommon(name, width, height, uv, nine_slice); !ok) return std::unexpected(ok.error());
    if (texture_slot >= m_impl->next_texture_slot) m_impl->next_texture_slot = texture_slot + 1u;

    UISpriteSpec spec{};
    spec.name = Str{name};
    spec.texture_slot = texture_slot;
    spec.width = width;
    spec.height = height;
    spec.uv = uv;
    spec.has_nine_slice = nine_slice.has_value();
    if (nine_slice.has_value()) spec.nine_slice = *nine_slice;
    return m_impl->InsertSpec(std::move(spec));
}

bool UITextureBank::Unregister(UITextureHandle handle) {
    if (!IsAlive(handle)) return false;
    Impl::Slot& slot = m_impl->slots[handle.index];
    m_impl->name_index.erase(slot.name_id);
    slot.alive = false;
    slot.spec = UISpriteSpec{};
    slot.name_id = StrID{};
    ++slot.generation;
    if (slot.generation == 0u) slot.generation = 1u;
    m_impl->free_list.push_back(handle.index);
    --m_impl->live_count;
    return true;
}

bool UITextureBank::UnregisterByName(StrView name) {
    const UITextureHandle handle = find(name);
    return handle.IsValid() && Unregister(handle);
}

void UITextureBank::clear() noexcept {
    m_impl->name_index.clear();
    m_impl->free_list.clear();
    for (u32 i = 0u; i < static_cast<u32>(m_impl->slots.size()); ++i) {
        Impl::Slot& slot = m_impl->slots[i];
        slot.alive = false;
        slot.spec = UISpriteSpec{};
        slot.name_id = StrID{};
        ++slot.generation;
        if (slot.generation == 0u) slot.generation = 1u;
        m_impl->free_list.push_back(i);
    }
    m_impl->live_count = 0u;
}

bool UITextureBank::IsAlive(UITextureHandle handle) const noexcept {
    if (!handle.IsValid() || handle.index >= m_impl->slots.size()) return false;
    const Impl::Slot& slot = m_impl->slots[handle.index];
    return slot.alive && slot.generation == handle.generation;
}

UITextureHandle UITextureBank::find(StrView name) const noexcept {
    if (name.empty()) return {};
    const auto it = m_impl->name_index.find(StrID{name});
    if (it == m_impl->name_index.end()) return {};
    const u32 idx = it->second;
    if (idx >= m_impl->slots.size() || !m_impl->slots[idx].alive) return {};
    return UITextureHandle{.index = idx, .generation = m_impl->slots[idx].generation};
}

const UISpriteSpec* UITextureBank::get(UITextureHandle handle) const noexcept {
    return IsAlive(handle) ? &m_impl->slots[handle.index].spec : nullptr;
}

const UISpriteSpec* UITextureBank::GetByName(StrView name) const noexcept {
    return get(find(name));
}

constexpr usize kNineSliceEdgeCount = 4u;
constexpr usize kNineSliceCellCount = 3u;

usize EmitNineSliceGrid(ArenaUIDrawList& draw_list, const UISpriteSpec& sprite,
                        const std::array<f32, kNineSliceEdgeCount>& xs, const std::array<f32, kNineSliceEdgeCount>& ys,
                        const std::array<f32, kNineSliceEdgeCount>& us, const std::array<f32, kNineSliceEdgeCount>& vs,
                        Vec4 tint, u32 layer) noexcept {
    usize emitted = 0u;
    for (usize r = 0u; r < kNineSliceCellCount; ++r) {
        const f32 qh = ys[r + 1u] - ys[r];
        if (qh <= 0.0f) continue;
        for (usize c = 0u; c < kNineSliceCellCount; ++c) {
            const f32 qw = xs[c + 1u] - xs[c];
            if (qw <= 0.0f) continue;
            const UIDrawQuad quad{
                .rect = UIRect{xs[c], ys[r], qw, qh},
                .rgba = tint,
                .layer = layer,
                .texture_slot = sprite.texture_slot,
                .uv_min = Vec2{us[c], vs[r]},
                .uv_max = Vec2{us[c + 1u], vs[r + 1u]},
            };
            if (!draw_list.PushQuad(quad)) return emitted;
            ++emitted;
        }
    }
    return emitted;
}

usize EmitSpriteQuads(ArenaUIDrawList& draw_list, const UISpriteSpec& sprite, UIRect dest, Vec4 tint,
                      u32 layer) noexcept {
    if (dest.w <= 0.0f || dest.h <= 0.0f || sprite.width == 0u || sprite.height == 0u) return 0u;
    if (!sprite.has_nine_slice) {
        const UIDrawQuad quad{
            .rect = dest,
            .rgba = tint,
            .layer = layer,
            .texture_slot = sprite.texture_slot,
            .uv_min = Vec2{sprite.uv.u0, sprite.uv.v0},
            .uv_max = Vec2{sprite.uv.u1, sprite.uv.v1},
        };
        return draw_list.PushQuad(quad) ? 1u : 0u;
    }

    const f32 src_w = static_cast<f32>(sprite.width);
    const f32 src_h = static_cast<f32>(sprite.height);
    const f32 border_w = sprite.nine_slice.left + sprite.nine_slice.right;
    const f32 border_h = sprite.nine_slice.top + sprite.nine_slice.bottom;
    const f32 scale_x = (border_w > dest.w && border_w > 0.0f) ? (dest.w / border_w) : 1.0f;
    const f32 scale_y = (border_h > dest.h && border_h > 0.0f) ? (dest.h / border_h) : 1.0f;

    const std::array<f32, 4> xs{
        dest.x,
        dest.x + sprite.nine_slice.left * scale_x,
        dest.x + dest.w - sprite.nine_slice.right * scale_x,
        dest.x + dest.w,
    };
    const std::array<f32, 4> ys{
        dest.y,
        dest.y + sprite.nine_slice.top * scale_y,
        dest.y + dest.h - sprite.nine_slice.bottom * scale_y,
        dest.y + dest.h,
    };
    const std::array<f32, 4> us{
        sprite.uv.u0,
        Lerp(sprite.uv.u0, sprite.uv.u1, sprite.nine_slice.left / src_w),
        Lerp(sprite.uv.u0, sprite.uv.u1, (src_w - sprite.nine_slice.right) / src_w),
        sprite.uv.u1,
    };
    const std::array<f32, 4> vs{
        sprite.uv.v0,
        Lerp(sprite.uv.v0, sprite.uv.v1, sprite.nine_slice.top / src_h),
        Lerp(sprite.uv.v0, sprite.uv.v1, (src_h - sprite.nine_slice.bottom) / src_h),
        sprite.uv.v1,
    };
    return EmitNineSliceGrid(draw_list, sprite, xs, ys, us, vs, tint, layer);
}

} // namespace client
