#pragma once

// Game-agnostic UI sprite and 9-slice texture bank with generational handles,
// strict UV/pixel validation, and zero-heap ArenaUiDrawList quad emission.

#include <engine/client/ui.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <ankerl/unordered_dense.h>
#include <cmath>
#include <vector>

namespace engine::client {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrId;
using engine::core::StrView;

struct UiUvRect {
    f32 u0 = 0.0f;
    f32 v0 = 0.0f;
    f32 u1 = 1.0f;
    f32 v1 = 1.0f;

    [[nodiscard]] bool is_valid() const noexcept {
        return std::isfinite(u0) && std::isfinite(v0) && std::isfinite(u1) && std::isfinite(v1) && u0 >= 0.0f &&
               v0 >= 0.0f && u1 <= 1.0f && v1 <= 1.0f && u0 < u1 && v0 < v1;
    }
};

struct UiNineSliceBorders {
    f32 left = 0.0f;
    f32 right = 0.0f;
    f32 top = 0.0f;
    f32 bottom = 0.0f;

    [[nodiscard]] bool is_valid_for(u32 width, u32 height) const noexcept {
        if (!std::isfinite(left) || !std::isfinite(right) || !std::isfinite(top) || !std::isfinite(bottom)) {
            return false;
        }
        if (left < 0.0f || right < 0.0f || top < 0.0f || bottom < 0.0f) return false;
        return (left + right) <= static_cast<f32>(width) && (top + bottom) <= static_cast<f32>(height);
    }
};

enum class UiTextureError : u8 {
    EmptyName = 0,
    InvalidDimensions,
    InvalidPixelBuffer,
    InvalidUvRect,
    InvalidNineSlice,
    DuplicateName,
    NotFound,
};

struct UiTextureHandle {
    u32 index = 0u;
    u32 generation = 0u;

    [[nodiscard]] bool is_valid() const noexcept { return generation != 0u; }
    bool operator==(const UiTextureHandle&) const noexcept = default;
};

struct UiSpriteSpec {
    Str name;
    u32 texture_slot = 0u;
    u32 width = 0u;
    u32 height = 0u;
    UiUvRect uv{};
    UiNineSliceBorders nine_slice{};
    bool has_nine_slice = false;
    std::vector<byte> rgba8;
};

// Stores named RGBA8 or external-slot sprites with generational handles so stale
// handles safely return nullptr after unregister() or clear(), even across slot reuse.
class UiTextureBank {
public:
    UiTextureBank() = default;

    [[nodiscard]] Expected<UiTextureHandle, UiTextureError>
    register_rgba(StrView name, u32 width, u32 height, ByteSpan rgba8, UiUvRect uv = {},
                  Opt<UiNineSliceBorders> nine_slice = std::nullopt);

    [[nodiscard]] Expected<UiTextureHandle, UiTextureError>
    register_slot(StrView name, u32 texture_slot, u32 width, u32 height, UiUvRect uv = {},
                  Opt<UiNineSliceBorders> nine_slice = std::nullopt);

    bool unregister(UiTextureHandle handle);
    bool unregister_by_name(StrView name);
    void clear() noexcept;

    [[nodiscard]] bool is_alive(UiTextureHandle handle) const noexcept;
    [[nodiscard]] UiTextureHandle find(StrView name) const noexcept;
    [[nodiscard]] const UiSpriteSpec* get(UiTextureHandle handle) const noexcept;
    [[nodiscard]] const UiSpriteSpec* get_by_name(StrView name) const noexcept;
    [[nodiscard]] usize live_count() const noexcept { return live_count_; }

private:
    struct Slot {
        UiSpriteSpec spec{};
        StrId name_id{};
        u32 generation = 1u;
        bool alive = false;
    };

    [[nodiscard]] Expected<UiTextureHandle, UiTextureError> insert_spec(UiSpriteSpec spec);
    [[nodiscard]] u32 allocate_slot_index();

    std::vector<Slot> slots_;
    std::vector<u32> free_list_;
    ankerl::unordered_dense::map<StrId, u32> name_index_;
    usize live_count_ = 0u;
    u32 next_texture_slot_ = 1u;
};

// Emits 1 quad for plain sprites or up to 9 UV-subdivided quads for 9-slice sprites.
// Clamps corner extents proportionally when dest is smaller than borders so zero
// inverted quads are ever emitted. Returns the number of quads pushed.
usize emit_sprite_quads(ArenaUiDrawList& draw_list, const UiSpriteSpec& sprite, UiRect dest, Vec4 tint,
                        u32 layer) noexcept;

} // namespace engine::client
