#pragma once

#include <bof3/domain/actor/actor_layout.hpp>
#include <bof3/domain/actor/actor_pool.hpp>

namespace bof3::domain::actor {

using ScriptRequestFn = u32 (*)(u8 script_id);
using ScriptSelectFn = void (*)(u8 script_id);
using ScriptBeginFn = void (*)(i32 script_id, i32 context);

inline constexpr usize kGameLeaderCharIdOffset = 0x89u;
inline constexpr usize kSaveEventFlagsOffset = 0x650u;
inline constexpr usize kGameAreaIdOffset = 0x00u;
inline constexpr usize kGameAreaCellTypeOffset = 0x03u;
inline constexpr usize kSceneRecordOffset = 0x00u;
inline constexpr usize kSceneFlags01Offset = 0x01u;
inline constexpr usize kSceneScenarioStateOffset = 0x04u;
inline constexpr usize kSceneScriptVarsOffset = 0x10u;
inline constexpr i32 kHookScriptReadValue = 0x16;

enum class ScriptTestKind : u8 {
    SceneRecord = 0u,
    AreaID = 1u,
    SceneFlag = 2u,
    Var0 = 3u,
    Var1 = 4u,
    Var2 = 5u,
    Var3 = 6u,
    ScenarioState = 7u,
    CellType = 8u,
    ScenarioFlag = 9u,
    ScriptPC = 10u,
    Leader = 11u,
    EventFlag = 12u,
    VitalItem = 13u,
    SceneRecordAtMost = 14u,
};

struct ScriptReadEnv {
    const u8* scene_frame = nullptr;
    const u8* game_area = nullptr;
    const i32* const* scene_flags = nullptr;
    const u8* game = nullptr;
    const u8* save_data = nullptr;
    SelfPtrFn get_self = nullptr;
};

struct SelectorDispatchCallbacks {
    ScriptRequestFn request = nullptr;
    ScriptSelectFn select = nullptr;
    ScriptBeginFn begin = nullptr;
};

[[nodiscard]] inline i32 read_script_scene_value(ScriptTestKind kind, const ScriptReadEnv& env) noexcept {
    if (kind == ScriptTestKind::SceneRecord || kind == ScriptTestKind::SceneRecordAtMost) {
        return read_at<i8>(env.scene_frame, kSceneRecordOffset);
    }
    if (kind == ScriptTestKind::AreaID) {
        return static_cast<i32>(read_at<u16>(env.game_area, kGameAreaIdOffset));
    }
    if (kind == ScriptTestKind::SceneFlag) {
        return **env.scene_flags;
    }
    if (kind == ScriptTestKind::ScenarioState) {
        return read_at<i8>(env.scene_frame, kSceneScenarioStateOffset);
    }
    if (kind == ScriptTestKind::CellType) {
        return static_cast<i32>(env.game_area[kGameAreaCellTypeOffset]);
    }
    return static_cast<i32>(env.scene_frame[kSceneFlags01Offset] & 0x1u);
}

[[nodiscard]] inline i32 read_script_value(u32 type, const ScriptReadEnv& env) {
    const auto raw = static_cast<u8>(type & 0xFFu);
    const auto kind = static_cast<ScriptTestKind>(raw);
    if (kind >= ScriptTestKind::Var0 && kind <= ScriptTestKind::Var3) {
        return static_cast<i32>(env.scene_frame[kSceneScriptVarsOffset + static_cast<usize>(raw - 3u)]);
    }
    if (kind <= ScriptTestKind::ScenarioFlag || kind == ScriptTestKind::SceneRecordAtMost) {
        return read_script_scene_value(kind, env);
    }
    switch (kind) {
    case ScriptTestKind::ScriptPC:
        return static_cast<i32>(read_at<u16>(env.get_self(), kActorScriptPcOffset));
    case ScriptTestKind::Leader:
        return static_cast<i32>(env.game[kGameLeaderCharIdOffset]);
    case ScriptTestKind::EventFlag:
        return read_at<i32>(env.save_data, kSaveEventFlagsOffset);
    case ScriptTestKind::VitalItem:
        return 1;
    default:
        return static_cast<i32>(kGameNone);
    }
}

[[nodiscard]] inline u16 read_actor_state(const u8* self) noexcept {
    if (self[kActorAnimDelayOffset] != 1u) {
        return read_at<u16>(self, kActorScriptPcOffset);
    }
    const u16 pc = read_at<u16>(self, kActorScriptPcOffset);
    if ((pc >> 1) == self[kActorScriptStepCountOffset]) {
        return 2u;
    }
    const auto* script = read_at<const u8*>(self, kActorScriptOffset);
    const u8* entry = script + pc;
    return (*entry >= 0x80u) ? static_cast<u16>((entry[1] << 1) + 2u) : static_cast<u16>(pc + 2u);
}

inline void dispatch_selector(SelfPtrFn get_self, const u8* current_actor, const u8* selector_specs, u8 selector,
                              const SelectorDispatchCallbacks& cb) {
    u8* self = get_self();
    const u8 mode = self[kActorModeVar3Offset];
    if (mode >= 8u) {
        return;
    }
    if (mode == 6u) {
        (void)cb.request(selector);
        return;
    }
    const usize spec_offset = static_cast<usize>(selector) * 2u;
    self[kActorMirrorOffset] = selector_specs[spec_offset + 1u];
    const u8 context = current_actor[kActorSelectorContextOffset];
    if (context == kGameNone) {
        (void)cb.request(selector_specs[spec_offset]);
        return;
    }
    const u8 table_byte = selector_specs[spec_offset];
    if (get_self()[kActorScriptRecordOffset] == table_byte) {
        return;
    }
    if (table_byte == 5u || table_byte == 6u) {
        cb.begin(static_cast<i32>(table_byte), static_cast<i32>(context));
    } else {
        cb.select(table_byte);
    }
}

inline void start_facing_script(SelfPtrFn get_self, ScriptSelectFn select, ScriptSelectFn dispatch) {
    get_self()[kActorScriptRecordOffset] = kGameNone;
    u8* self = get_self();
    const u8 flags = self[kActorOptionFlagsOffset];
    if ((flags & kActorOptRouteLocked) != 0u) {
        self[kActorMirrorOffset] = static_cast<u8>((flags >> 4u) & 0x1u);
        select(get_self()[kActorDirectionOffset]);
        return;
    }
    dispatch(self[kActorDirectionOffset]);
}

} // namespace bof3::domain::actor
