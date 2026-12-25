#pragma once

// Game-agnostic UI sprite and 9-slice texture bank with generational handles,
// strict UV/pixel validation, and zero-heap ArenaUIDrawList quad emission.

#include <engine/client/ui.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>

#include <ankerl/unordered_dense.h>
#include <cmath>
#include <vector>

namespace client {

using core::byte;
using core::ByteSpan;
using core::Expected;
using core::f32;
using core::Opt;
using core::Str;
using core::StrID;
using core::StrView;
using core::u32;
using core::u8;
using core::usize;
using core::Vec4;

struct UIUVRect {
    f32 u0 = 0.0f;
    f32 v0 = 0.0f;
    f32 u1 = 1.0f;
    f32 v1 = 1.0f;

    [[nodiscard]] bool IsValid() const noexcept {
        return std::isfinite(u0) && std::isfinite(v0) && std::isfinite(u1) && std::isfinite(v1) && u0 >= 0.0f &&
               v0 >= 0.0f && u1 <= 1.0f && v1 <= 1.0f && u0 < u1 && v0 < v1;
    }
};

struct UINineSliceBorders {
    f32 left = 0.0f;
    f32 right = 0.0f;
    f32 top = 0.0f;
    f32 bottom = 0.0f;

    [[nodiscard]] bool IsValidFor(u32 width, u32 height) const noexcept {
        if (!std::isfinite(left) || !std::isfinite(right) || !std::isfinite(top) || !std::isfinite(bottom)) {
            return false;
        }
        if (left < 0.0f || right < 0.0f || top < 0.0f || bottom < 0.0f) return false;
        return (left + right) <= static_cast<f32>(width) && (top + bottom) <= static_cast<f32>(height);
    }
};

enum class UITextureError : u8 {
    EmptyName = 0,
    InvalidDimensions,
    InvalidPixelBuffer,
    InvalidUvRect,
    InvalidNineSlice,
    DuplicateName,
    NotFound,
};

struct UITextureHandle {
    u32 index = 0u;
    u32 generation = 0u;

    [[nodiscard]] bool IsValid() const noexcept { return generation != 0u; }
    bool operator==(const UITextureHandle&) const noexcept = default;
};

struct UISpriteSpec {
    Str name;
    u32 texture_slot = 0u;
    u32 width = 0u;
    u32 height = 0u;
    UIUVRect uv{};
    UINineSliceBorders nine_slice{};
    bool has_nine_slice = false;
    std::vector<byte> rgba8;
};

// Stores named RGBA8 or external-slot sprites with generational handles so stale
// handles safely return nullptr after unregister() or clear(), even across slot reuse.
class UITextureBank {
public:
    UITextureBank() = default;

    [[nodiscard]] Expected<UITextureHandle, UITextureError>
    RegisterRgba(StrView name, u32 width, u32 height, ByteSpan rgba8, UIUVRect uv = {},
                 Opt<UINineSliceBorders> nine_slice = std::nullopt);

    [[nodiscard]] Expected<UITextureHandle, UITextureError>
    RegisterSlot(StrView name, u32 texture_slot, u32 width, u32 height, UIUVRect uv = {},
                 Opt<UINineSliceBorders> nine_slice = std::nullopt);

    bool Unregister(UITextureHandle handle);
    bool UnregisterByName(StrView name);
    void clear() noexcept;

    [[nodiscard]] bool IsAlive(UITextureHandle handle) const noexcept;
    [[nodiscard]] UITextureHandle find(StrView name) const noexcept;
    [[nodiscard]] const UISpriteSpec* get(UITextureHandle handle) const noexcept;
    [[nodiscard]] const UISpriteSpec* GetByName(StrView name) const noexcept;
    [[nodiscard]] usize LiveCount() const noexcept { return m_live_count; }

private:
    struct Slot {
        UISpriteSpec spec{};
        StrID name_id{};
        u32 generation = 1u;
        bool alive = false;
    };

    [[nodiscard]] Expected<UITextureHandle, UITextureError> InsertSpec(UISpriteSpec spec);
    [[nodiscard]] u32 AllocateSlotIndex();

    std::vector<Slot> m_slots;
    std::vector<u32> m_free_list;
    ankerl::unordered_dense::map<StrID, u32> m_name_index;
    usize m_live_count = 0u;
    u32 m_next_texture_slot = 1u;
};

// Emits 1 quad for plain sprites or up to 9 UV-subdivided quads for 9-slice sprites.
// Clamps corner extents proportionally when dest is smaller than borders so zero
// inverted quads are ever emitted. Returns the number of quads pushed.
usize EmitSpriteQuads(ArenaUIDrawList& draw_list, const UISpriteSpec& sprite, UIRect dest, Vec4 tint,
                      u32 layer) noexcept;

} // namespace client
