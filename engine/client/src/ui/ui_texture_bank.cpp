#include <engine/client/ui_texture_bank.hpp>

#include <algorithm>
#include <array>
#include <utility>

namespace engine::client {

namespace {

[[nodiscard]] Expected<void, UiTextureError> validate_common(StrView name, u32 width, u32 height, UiUvRect uv,
                                                             Opt<UiNineSliceBorders> nine_slice) noexcept {
    if (name.empty()) return std::unexpected(UiTextureError::EmptyName);
    if (width == 0u || height == 0u) return std::unexpected(UiTextureError::InvalidDimensions);
    if (!uv.is_valid()) return std::unexpected(UiTextureError::InvalidUvRect);
    if (nine_slice.has_value() && !nine_slice->is_valid_for(width, height)) {
        return std::unexpected(UiTextureError::InvalidNineSlice);
    }
    return {};
}

[[nodiscard]] f32 lerp(f32 a, f32 b, f32 t) noexcept {
    return a + (b - a) * t;
}

} // namespace

u32 UiTextureBank::allocate_slot_index() {
    if (!free_list_.empty()) {
        const u32 idx = free_list_.back();
        free_list_.pop_back();
        return idx;
    }
    const u32 idx = static_cast<u32>(slots_.size());
    slots_.emplace_back();
    return idx;
}

Expected<UiTextureHandle, UiTextureError> UiTextureBank::insert_spec(UiSpriteSpec spec) {
    const StrId key{spec.name};
    if (name_index_.contains(key)) return std::unexpected(UiTextureError::DuplicateName);

    const u32 idx = allocate_slot_index();
    Slot& slot = slots_[idx];
    if (slot.generation == 0u) slot.generation = 1u;
    slot.spec = std::move(spec);
    slot.name_id = key;
    slot.alive = true;
    name_index_.emplace(key, idx);
    ++live_count_;
    return UiTextureHandle{.index = idx, .generation = slot.generation};
}

Expected<UiTextureHandle, UiTextureError> UiTextureBank::register_rgba(StrView name, u32 width, u32 height,
                                                                       ByteSpan rgba8, UiUvRect uv,
                                                                       Opt<UiNineSliceBorders> nine_slice) {
    if (auto ok = validate_common(name, width, height, uv, nine_slice); !ok) return std::unexpected(ok.error());
    const usize expected_bytes = static_cast<usize>(width) * static_cast<usize>(height) * 4u;
    if (rgba8.size() != expected_bytes) return std::unexpected(UiTextureError::InvalidPixelBuffer);

    UiSpriteSpec spec{};
    spec.name = Str{name};
    spec.texture_slot = next_texture_slot_++;
    spec.width = width;
    spec.height = height;
    spec.uv = uv;
    spec.has_nine_slice = nine_slice.has_value();
    if (nine_slice.has_value()) spec.nine_slice = *nine_slice;
    spec.rgba8.assign(rgba8.begin(), rgba8.end());
    return insert_spec(std::move(spec));
}

Expected<UiTextureHandle, UiTextureError> UiTextureBank::register_slot(StrView name, u32 texture_slot, u32 width,
                                                                       u32 height, UiUvRect uv,
                                                                       Opt<UiNineSliceBorders> nine_slice) {
    if (auto ok = validate_common(name, width, height, uv, nine_slice); !ok) return std::unexpected(ok.error());
    if (texture_slot >= next_texture_slot_) next_texture_slot_ = texture_slot + 1u;

    UiSpriteSpec spec{};
    spec.name = Str{name};
    spec.texture_slot = texture_slot;
    spec.width = width;
    spec.height = height;
    spec.uv = uv;
    spec.has_nine_slice = nine_slice.has_value();
    if (nine_slice.has_value()) spec.nine_slice = *nine_slice;
    return insert_spec(std::move(spec));
}

bool UiTextureBank::unregister(UiTextureHandle handle) {
    if (!is_alive(handle)) return false;
    Slot& slot = slots_[handle.index];
    name_index_.erase(slot.name_id);
    slot.alive = false;
    slot.spec = UiSpriteSpec{};
    slot.name_id = StrId{};
    ++slot.generation;
    if (slot.generation == 0u) slot.generation = 1u;
    free_list_.push_back(handle.index);
    --live_count_;
    return true;
}

bool UiTextureBank::unregister_by_name(StrView name) {
    const UiTextureHandle handle = find(name);
    return handle.is_valid() && unregister(handle);
}

void UiTextureBank::clear() noexcept {
    name_index_.clear();
    free_list_.clear();
    for (u32 i = 0u; i < static_cast<u32>(slots_.size()); ++i) {
        Slot& slot = slots_[i];
        slot.alive = false;
        slot.spec = UiSpriteSpec{};
        slot.name_id = StrId{};
        ++slot.generation;
        if (slot.generation == 0u) slot.generation = 1u;
        free_list_.push_back(i);
    }
    live_count_ = 0u;
}

bool UiTextureBank::is_alive(UiTextureHandle handle) const noexcept {
    if (!handle.is_valid() || handle.index >= slots_.size()) return false;
    const Slot& slot = slots_[handle.index];
    return slot.alive && slot.generation == handle.generation;
}

UiTextureHandle UiTextureBank::find(StrView name) const noexcept {
    if (name.empty()) return {};
    const auto it = name_index_.find(StrId{name});
    if (it == name_index_.end()) return {};
    const u32 idx = it->second;
    if (idx >= slots_.size() || !slots_[idx].alive) return {};
    return UiTextureHandle{.index = idx, .generation = slots_[idx].generation};
}

const UiSpriteSpec* UiTextureBank::get(UiTextureHandle handle) const noexcept {
    return is_alive(handle) ? &slots_[handle.index].spec : nullptr;
}

const UiSpriteSpec* UiTextureBank::get_by_name(StrView name) const noexcept {
    return get(find(name));
}

usize emit_nine_slice_grid(ArenaUiDrawList& draw_list, const UiSpriteSpec& sprite, const std::array<f32, 4>& xs,
                           const std::array<f32, 4>& ys, const std::array<f32, 4>& us, const std::array<f32, 4>& vs,
                           Vec4 tint, u32 layer) noexcept {
    usize emitted = 0u;
    for (usize r = 0u; r < 3u; ++r) {
        const f32 qh = ys[r + 1u] - ys[r];
        if (qh <= 0.0f) continue;
        for (usize c = 0u; c < 3u; ++c) {
            const f32 qw = xs[c + 1u] - xs[c];
            if (qw <= 0.0f) continue;
            const UiDrawQuad quad{
                .rect = UiRect{xs[c], ys[r], qw, qh},
                .rgba = tint,
                .layer = layer,
                .texture_slot = sprite.texture_slot,
                .uv_min = Vec2{us[c], vs[r]},
                .uv_max = Vec2{us[c + 1u], vs[r + 1u]},
            };
            if (!draw_list.push_quad(quad)) return emitted;
            ++emitted;
        }
    }
    return emitted;
}

usize emit_sprite_quads(ArenaUiDrawList& draw_list, const UiSpriteSpec& sprite, UiRect dest, Vec4 tint,
                        u32 layer) noexcept {
    if (dest.w <= 0.0f || dest.h <= 0.0f || sprite.width == 0u || sprite.height == 0u) return 0u;
    if (!sprite.has_nine_slice) {
        const UiDrawQuad quad{
            .rect = dest,
            .rgba = tint,
            .layer = layer,
            .texture_slot = sprite.texture_slot,
            .uv_min = Vec2{sprite.uv.u0, sprite.uv.v0},
            .uv_max = Vec2{sprite.uv.u1, sprite.uv.v1},
        };
        return draw_list.push_quad(quad) ? 1u : 0u;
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
        lerp(sprite.uv.u0, sprite.uv.u1, sprite.nine_slice.left / src_w),
        lerp(sprite.uv.u0, sprite.uv.u1, (src_w - sprite.nine_slice.right) / src_w),
        sprite.uv.u1,
    };
    const std::array<f32, 4> vs{
        sprite.uv.v0,
        lerp(sprite.uv.v0, sprite.uv.v1, sprite.nine_slice.top / src_h),
        lerp(sprite.uv.v0, sprite.uv.v1, (src_h - sprite.nine_slice.bottom) / src_h),
        sprite.uv.v1,
    };
    return emit_nine_slice_grid(draw_list, sprite, xs, ys, us, vs, tint, layer);
}

} // namespace engine::client
