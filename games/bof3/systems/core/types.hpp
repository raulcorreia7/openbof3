#pragma once

// Strongly-typed generational handles and plain value types for BOF3 systems.

#include <bof3/assets/schema/types.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <functional>

namespace bof3 {

using ::core::f32;
using ::core::i32;
using ::core::StrID;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;
using ::core::Vec2;
using ::core::Vec3;
using ::core::Vec4;

struct CharacterTag {};
struct BattlerTag {};
struct FieldActorTag {};
struct UniqueItemTag {};

using CharacterId = ::core::memory::SlotHandle<CharacterTag>;
using BattlerId = ::core::memory::SlotHandle<BattlerTag>;
using FieldActorId = ::core::memory::SlotHandle<FieldActorTag>;
using UniqueItemId = ::core::memory::SlotHandle<UniqueItemTag>;

inline constexpr CharacterId kInvalidCharacterId{};
inline constexpr BattlerId kInvalidBattlerId{};
inline constexpr FieldActorId kInvalidFieldActorId{};
inline constexpr UniqueItemId kInvalidUniqueItemId{};

struct SlotHandleHash {
    template <class Tag> [[nodiscard]] usize operator()(::core::memory::SlotHandle<Tag> handle) const noexcept {
        return std::hash<u64>{}(handle.Raw());
    }
};

inline constexpr f32 kDefaultBillboardHeight = 1.5f;
inline constexpr f32 kDefaultColliderRadius = 0.35f;
inline constexpr f32 kDefaultColliderHeight = 1.2f;
inline constexpr f32 kDefaultFieldWalkSpeed = 3.6f;
inline constexpr f32 kDefaultFieldRunSpeed = 6.2f;
inline constexpr f32 kDefaultTrailSampleSpacing = 0.2f;
inline constexpr usize kInlineDragonGenesCapacity = 4u;

struct Transform3D {
    Vec3 position{0.0f};
    Vec3 scale{1.0f};
    f32 yaw_rad = 0.0f;
};

struct Facing {
    u8 direction = 0u;
    bool left = true;
};

struct BillboardSprite {
    u64 texture_id = 0u;
    Vec2 size{1.0f, kDefaultBillboardHeight};
    Vec2 pivot{0.5f, 1.0f};
    Vec2 uv_min{0.0f};
    Vec2 uv_max{1.0f};
    Vec4 tint{1.0f};
    u32 layer = 2u;
    u8 blend = 0u;
    bool mirror = false;
    bool depth_test = true;
    bool depth_write = false;
    bool flash = false;
    bool visible = true;
};

struct SpriteAnimator {
    u32 clip_index = 0u;
    u32 frame_index = 0u;
    f32 elapsed = 0.0f;
    f32 rate = 1.0f;
    bool loop = true;
    bool playing = true;
};

struct Collider {
    f32 radius = kDefaultColliderRadius;
    f32 height = kDefaultColliderHeight;
    bool solid = true;
};

struct FieldMotion {
    Vec3 velocity{0.0f};
    f32 walk_speed = kDefaultFieldWalkSpeed;
    f32 run_speed = kDefaultFieldRunSpeed;
    bool running = false;
    bool grounded = true;
    bool climbing = false;
};

struct PartyTrail {
    static constexpr usize kCapacity = 64u;
    std::array<Vec3, kCapacity> samples{};
    u32 head = 0u;
    u32 count = 0u;
    f32 sample_spacing = kDefaultTrailSampleSpacing;

    void Reset(Vec3 origin) noexcept {
        samples.fill(origin);
        head = 0u;
        count = 1u;
    }

    void Push(Vec3 pos) noexcept {
        const Vec3 delta = pos - samples[head];
        const f32 dist_sq = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
        if (count > 0u && dist_sq < sample_spacing * sample_spacing) return;
        head = (head + 1u) % static_cast<u32>(kCapacity);
        samples[head] = pos;
        if (count < static_cast<u32>(kCapacity)) ++count;
    }

    [[nodiscard]] Vec3 SampleBehind(u32 steps) const noexcept {
        if (count == 0u) return Vec3{0.0f};
        const u32 clamped = steps < count ? steps : (count - 1u);
        const u32 index = (head + static_cast<u32>(kCapacity) - clamped) % static_cast<u32>(kCapacity);
        return samples[index];
    }
};

struct CharacterIdentity {
    static constexpr usize kNameCapacity = 16u;
    u32 character_id = 0u;
    StrID slug{};
    std::array<char, kNameCapacity> name{};
    u8 age_stage = 0u;
    bool joined = false;
};

struct ChestState {
    u32 chest_id = 0u;
    u32 flag_id = 0u;
    u64 item_proto_id = 0u;
    u32 quantity = 1u;
    u32 money = 0u;
    bool opened = false;
};

struct PortalTrigger {
    u32 portal_id = 0u;
    u32 target_area = 0u;
    Vec2 half_extent{0.5f, 0.5f};
    Vec2 destination{0.0f};
    bool return_to_previous = false;
};

struct Combatant {
    u32 slot = 0u;
    u32 enemy_id = 0u;
    u32 formation_row = 0u;
    bool is_ally = true;
    bool is_boss = false;
    bool guarding = false;
    bool observing = false;
    bool escaped = false;
};

enum class ActionKind : u8 {
    None = 0,
    Attack,
    Ability,
    Item,
    Defend,
    Observe,
    Charge,
    Examine,
    Escape,
    Dragon,
};

struct CommandChoice {
    ActionKind kind = ActionKind::None;
    u32 action_id = 0u;
    BattlerId target = kInvalidBattlerId;
    bool target_all = false;
};

struct TurnSlot {
    i32 speed_roll = 0;
    i32 priority = 0;
    bool extra_turn = false;
    bool acted = false;
};

struct StatusAilments {
    static constexpr usize kSlotCount = 16u;
    u32 mask = 0u;
    std::array<u8, kSlotCount> turns{};
};

struct DragonForm {
    u32 form_id = 0u;
    ::core::SmallVector<u32, kInlineDragonGenesCapacity> genes{};
    u16 ap_per_turn = 0u;
    bool active = false;
    bool weretiger = false;
};

struct ElementalAffinity {
    static constexpr usize kElementCount = 9u;
    std::array<u8, kElementCount> resistance{};
};

} // namespace bof3

namespace std {

template <> struct hash<bof3::CharacterId> {
    [[nodiscard]] bof3::usize operator()(bof3::CharacterId handle) const noexcept {
        return hash<bof3::u64>{}(handle.Raw());
    }
};

template <> struct hash<bof3::BattlerId> {
    [[nodiscard]] bof3::usize operator()(bof3::BattlerId handle) const noexcept {
        return hash<bof3::u64>{}(handle.Raw());
    }
};

template <> struct hash<bof3::FieldActorId> {
    [[nodiscard]] bof3::usize operator()(bof3::FieldActorId handle) const noexcept {
        return hash<bof3::u64>{}(handle.Raw());
    }
};

template <> struct hash<bof3::UniqueItemId> {
    [[nodiscard]] bof3::usize operator()(bof3::UniqueItemId handle) const noexcept {
        return hash<bof3::u64>{}(handle.Raw());
    }
};

} // namespace std
