#pragma once

// General data-driven sprite composition and override registry.
// Supports schema v1 (extensions.json) and schema v2 (JSON/TOML) plus optional
// Luau attachment/animation callbacks with zero per-boss C++ special cases.
// Extended parts inherit live VRAM CLUT shimmers, hit flashes, status tints,
// fades, local lighting, and grounded contact shadows as one unified entity.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include "games/bof3/bridge/ext/enhancement_policy.hpp"
#include "gpu/video.h"

#include <optional>
#include <span>
#include <vector>

namespace sim {
class LuauHost;
} // namespace sim

namespace bof3::bridge {

using ::core::f32;
using ::core::i16;
using ::core::i32;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

enum class SpriteComposeOp : u8 {
    Replace = 0u,
    Attach = 1u,
    Suppress = 2u,
};

enum class SpriteSideMask : u8 {
    None = 0u,
    Front = 1u << 0u,
    Back = 1u << 1u,
    Both = Front | Back,
};

enum SpriteInheritFlags : u16 {
    kSpriteInheritNone = 0u,
    kSpriteInheritClutPalette = 1u << 0u,
    kSpriteInheritHitFlash = 1u << 1u,
    kSpriteInheritStatusTint = 1u << 2u,
    kSpriteInheritFade = 1u << 3u,
    kSpriteInheritLighting = 1u << 4u,
    kSpriteInheritShadow = 1u << 5u,
    kSpriteInheritDefaultAll = kSpriteInheritClutPalette | kSpriteInheritHitFlash | kSpriteInheritStatusTint |
        kSpriteInheritFade | kSpriteInheritLighting | kSpriteInheritShadow,
};

// Live parent entity rendering attributes inherited by every composed part.
struct SpriteEntityAttributes {
    u64 owner_name = 0u;
    u16 tpage = 0u;
    u16 clut = 0u;
    f32 tint_r = 1.0f;
    f32 tint_g = 1.0f;
    f32 tint_b = 1.0f;
    f32 hit_flash = 0.0f;
    f32 fade_alpha = 1.0f;
    f32 view_z = 0.0f;
    f32 support_y = 0.0f;
    u8 battle_role = 0u;
    bool flipped_x = false;
    bool flipped_y = false;
    psx::HiddenSlots painted_shadow{};
};

struct SpriteComposeContext {
    psx::SpriteState state{};
    u64 owner_name = 0u;
    u16 tpage = 0u;
    u16 clut = 0u;
    i16 parent_w = 0;
    i16 parent_h = 0;
    bool flipped_x = false;
    bool flipped_y = false;
    bool vanilla = false;
    SpriteEntityAttributes entity{};
};

struct SpriteAnimationFrame {
    i16 rel_x = 0;
    i16 rel_y = 0;
    f32 sub_x = 0.0f;
    f32 sub_y = 0.0f;
    u16 u = 0u;
    u16 v = 0u;
    u16 w = 0u;
    u16 h = 0u;
    u32 duration_ticks = 0u; // 0 falls back to part.ticks_per_frame
    u32 texture_id = 0u;
    Str texture_path{};
};

struct SpritePartSpec {
    u32 id = 0u;
    SpriteComposeOp op = SpriteComposeOp::Attach;
    psx::SpriteLayer layer = psx::SpriteLayer::Front;
    i16 z_bias = 0;
    u8 side = 0u; // 0 = unspecified, 1 = front, 2 = back
    i16 anchor_x = 0;
    i16 anchor_y = 0;
    i16 rel_x = 0;
    i16 rel_y = 0;
    f32 pivot_x = 0.0f;
    f32 pivot_y = 0.0f;
    f32 sub_x = 0.0f;
    f32 sub_y = 0.0f;
    u16 u = 0u;
    u16 v = 0u;
    u16 w = 0u;
    u16 h = 0u;
    u16 tpage = 0u;
    u16 clut = 0u;
    u32 texture_id = 0u;
    Str texture_path{};
    bool indexed = true;
    bool flip_aware = true;
    bool flip_x = false;
    bool flip_y = false;
    bool inherit_tpage = true;
    bool inherit_clut = true;
    u16 inherit_flags = kSpriteInheritDefaultAll;
    f32 alpha = 1.0f;
    static constexpr u32 kDefaultTicksPerFrame = 4u;
    u32 ticks_per_frame = kDefaultTicksPerFrame;
    u32 phase_offset = 0u;
    bool loop = true;
    std::vector<SpriteAnimationFrame> frames{};
    Str luau_callback{};
};

struct SpriteRulePredicate {
    std::optional<u64> owner_name{};
    std::optional<u16> tpage{};
    std::optional<u16> clut{};
    std::vector<u16> areas{};
    std::vector<u16> encounters{};
    std::vector<u16> poses{};
    std::vector<u8> actions{};
    std::vector<u8> actor_states{};
};

struct SpriteCompositionRule {
    Str id{};
    u32 schema_version = 2u;
    i32 priority = 0;
    bool enabled = true;
    SpriteComposeOp op = SpriteComposeOp::Attach;
    bool suppress_parent = false;
    u8 suppress_sides = static_cast<u8>(SpriteSideMask::None);
    SpriteRulePredicate match{};
    std::vector<SpritePartSpec> parts{};
    Str luau_callback{};
};

// Dynamic per-frame adjustment returned by optional Luau composition callbacks.
struct SpritePartAdjustment {
    bool visible = true;
    f32 offset_x = 0.0f;
    f32 offset_y = 0.0f;
    f32 alpha = 1.0f;
    std::optional<usize> frame_index{};
    std::optional<psx::SpriteLayer> layer{};
    std::optional<i16> z_bias{};
};

using SpriteCallbackFn = bool (*)(void* user_data, StrView callback_name, const SpriteComposeContext& ctx,
                                  const SpritePartSpec& part, SpritePartAdjustment& out_adjustment);

// Resolved composed part ready for unified-entity rendering in VideoBridge.
struct ComposedSpritePart {
    u32 id = 0u;
    SpriteComposeOp op = SpriteComposeOp::Attach;
    psx::SpriteLayer layer = psx::SpriteLayer::Front;
    i16 z_bias = 0;
    u8 side = 0u;
    f32 draw_x = 0.0f; // Relative to parent origin in flip-aware subpixel sprite space
    f32 draw_y = 0.0f;
    u16 u = 0u;
    u16 v = 0u;
    u16 w = 0u;
    u16 h = 0u;
    u16 tpage = 0u;
    u16 clut = 0u;
    u32 texture_id = 0u;
    StrView texture_path{};
    bool indexed = true;
    bool flipped_x = false;
    bool flipped_y = false;
    u16 inherit_flags = kSpriteInheritDefaultAll;
    f32 tint_r = 1.0f;
    f32 tint_g = 1.0f;
    f32 tint_b = 1.0f;
    f32 hit_flash = 0.0f;
    f32 alpha = 1.0f;
    f32 view_z = 0.0f;
    f32 support_y = 0.0f;
    u64 owner_name = 0u;
    u8 battle_role = 0u;
    psx::HiddenSlots painted_shadow{};
    usize frame_index = 0u;
};

struct ResolvedSpriteComposition {
    std::vector<ComposedSpritePart> parts{};
    bool suppress_parent = false;
    u8 suppressed_sides = static_cast<u8>(SpriteSideMask::None);
    bool has_replacement = false;

    void Clear() noexcept {
        parts.clear();
        suppress_parent = false;
        suppressed_sides = static_cast<u8>(SpriteSideMask::None);
        has_replacement = false;
    }

    // Conversion helper to legacy psx::SpriteComposition tile list.
    [[nodiscard]] psx::SpriteComposition ToLegacy() const;
};

// Flip-aware subpixel anchor offset matching psx::SpriteAnchor semantics.
[[nodiscard]] constexpr f32 ResolveAnchoredOffset(f32 parent_extent, f32 anchor, f32 part_extent, f32 rel_offset,
                                                  f32 sub_offset, f32 pivot, bool flipped, bool flip_aware) noexcept {
    const f32 local = anchor + rel_offset - pivot;
    const f32 base = (flip_aware && flipped) ? (parent_extent - local - part_extent) : local;
    const f32 sub = (flip_aware && flipped) ? -sub_offset : sub_offset;
    return base + sub;
}

// Rejects absolute paths, backslashes, drive prefixes, and parent-directory traversal.
[[nodiscard]] bool IsSafeRelativeSpritePath(StrView path) noexcept;

class SpriteCompositionRegistry {
public:
    void Clear() noexcept;
    void SetEnhancementPolicy(const EnhancementPolicy& policy) noexcept { m_enabled = policy.sprite_composition; }
    void SetEnabled(bool enabled) noexcept { m_enabled = enabled; }
    [[nodiscard]] bool IsEnabled() const noexcept { return m_enabled; }
    void AddRule(SpriteCompositionRule rule);

    // Parses schema v1 (extensions.json) or schema v2 declarative JSON.
    [[nodiscard]] bool LoadJson(StrView json_text, Str* out_error = nullptr);

    // Parses schema v2 declarative TOML (also accepts v1 tables).
    [[nodiscard]] bool LoadToml(StrView toml_text, Str* out_error = nullptr);

    // Optional C callback adapter (used by LuauHost wiring or unit tests).
    void SetCallback(SpriteCallbackFn fn, void* user_data) noexcept {
        m_callback = fn;
        m_callback_user_data = user_data;
    }

    // Optional LuauHost hook adapter invoking registered mod callbacks named in rules/parts.
    void BindLuauHost(sim::LuauHost* luau) noexcept { m_luau = luau; }

    // Evaluates all matching rules deterministically; returns empty under ctx.vanilla.
    void Resolve(const SpriteComposeContext& ctx, ResolvedSpriteComposition& out) const;
    [[nodiscard]] ResolvedSpriteComposition Resolve(const SpriteComposeContext& ctx) const;

    [[nodiscard]] usize RuleCount() const noexcept { return m_rules.size(); }
    [[nodiscard]] std::span<const SpriteCompositionRule> Rules() const noexcept { return m_rules; }

private:
    std::vector<SpriteCompositionRule> m_rules{};
    SpriteCallbackFn m_callback = nullptr;
    void* m_callback_user_data = nullptr;
    sim::LuauHost* m_luau = nullptr;
    bool m_enabled = true;
};

[[nodiscard]] SpriteCompositionRegistry& ActiveSpriteCompositionRegistry() noexcept;

} // namespace bof3::bridge
