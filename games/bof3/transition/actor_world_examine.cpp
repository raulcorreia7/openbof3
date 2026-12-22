#include <bof3/domain/actor/actor_render.hpp>
#include <bof3/domain/actor/actor_script_selector.hpp>

#include <cstring>

namespace {

namespace actor = bof3::domain::actor;

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kGameCurrentOffset = 0x3F0u;
constexpr bof3::usize kSaveChestFlagsOffset = 0x72Cu;
constexpr bof3::usize kSaveChestsOpenedOffset = 0x75Cu;
constexpr bof3::usize kAreaLoadSetupListsOffset = 0x08u;
constexpr bof3::usize kGameRequestOffset = 0x80u;

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void* Port_HookTableBase(const char* name, const volatile void* default_base);
void Script_Select(bof3::i32 dir);
void Script_Request(bof3::u8 dir);
bof3::i32 Area_SceneSelectRecord(bof3::i32 id);
bof3::i32 Script_AnimStepOnce(void);
void Script_AnimStepLoop(void);
void SND_SEPlay(bof3::i32 id);
void Area_AddActor(void);
void Area_AddGridActor(void);
void Actor_Clear(void);
bof3::u8* Actor_FindExamineRecord(void);
void Actor_RequestRoute(bof3::u8 dir);
void UI_MessageRequest(bof3::i32 id);
void UI_MessageStartArea(bof3::i32 id);
void Area_RunSetupRecords(bof3::u8* entry);
bof3::i32 SYS_TestFlag(const bof3::u8* flags, bof3::i32 bit);
void SYS_SetFlag(bof3::u8* flags, bof3::i32 bit);
void Game_RewardZenny(bof3::i32 amount);
bof3::u8* Item_GetRecord(bof3::i32 category, bof3::i32 item_id);
bof3::i32 Item_Add(bof3::i32 category, bof3::i32 item_id, bof3::i32 count, bof3::i32 mode);
void Game_ScenarioDispatchRecord(bof3::u8* rec);

extern bof3::u8 g_Game[];
extern bof3::u8 g_GameArea[];
extern bof3::u8 g_SysThreads[];
extern bof3::u8 g_SaveData[];
extern bof3::u8* g_CurrentActor;
extern bof3::u8* const g_AreaLoads[];
extern bof3::u8 g_TextVariables[];
extern const actor::VoidFn g_ActorLeaderExamineStepHandlers[];
extern const actor::VoidFn g_ActorScreenSpriteModeHandlers[];
extern const actor::VoidFn g_ActorScreenSpriteTypeHandlers[];
extern const actor::VoidFn g_ActorScreenSpriteDriftModeHandlers[];
extern const actor::VoidFn g_ActorScreenSpriteDriftTypeHandlers[];
extern const bof3::u8 s_ActorScreenSpriteScripts[];
} // extern "C"

bof3::u8* get_self() noexcept {
    auto* sp = static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
    return actor::read_at<bof3::u8*>(sp, actor::kScratchSelfOffset);
}

bof3::u8* current_member() noexcept {
    return actor::read_at<bof3::u8*>(g_Game, kGameCurrentOffset);
}

void finish_examine_step(bof3::u8* self, bof3::i32 message_id) {
    UI_MessageRequest(message_id);
    g_SysThreads[kGameRequestOffset] = actor::kGameRequestMessage;
    self[actor::kActorStepOffset] = 2u;
}

void increment_chests_opened() noexcept {
    const auto opened = actor::read_at<bof3::u16>(g_SaveData, kSaveChestsOpenedOffset);
    actor::write_at<bof3::u16>(g_SaveData, kSaveChestsOpenedOffset, static_cast<bof3::u16>(opened + 1u));
}

} // namespace

extern "C" {

void Actor_LeaderExamineRun(void) {
    g_ActorLeaderExamineStepHandlers[get_self()[actor::kActorStepOffset]]();
    Script_AnimStepLoop();
}

void Actor_LeaderExamineStart(void) {
    bof3::u8* const self = get_self();
    bof3::u8* const sel = Actor_FindExamineRecord();
    const auto dir = self[actor::kActorDirectionOffset];
    if ((g_GameArea[0x02u] & actor::kAreaFlagWorldMap) != 0u) {
        Actor_RequestRoute(dir);
    } else {
        Script_Request(static_cast<bof3::u8>((dir >> 1) + 0x10u));
    }
    if (sel == nullptr) {
        UI_MessageRequest(0);
        g_SysThreads[kGameRequestOffset] = actor::kGameRequestMessage;
        self[actor::kActorStepOffset] = static_cast<bof3::u8>(self[actor::kActorStepOffset] - 1u);
        return;
    }
    const auto val = actor::read_at<bof3::i16>(sel, 4u);
    const auto type = sel[4u];
    if ((val & 0x8000) != 0 && type != actor::kGameNone) {
        if (type == 0u) {
            UI_MessageRequest(val & 0xFFF);
        } else if (type == 1u) {
            UI_MessageStartArea(val & 0xFFF);
        } else if (type == 2u) {
            alignas(8) bof3::u8 rec[actor::kActorStride]{};
            rec[actor::kActorCallbackIndexOffset] = actor::kGameNone;
            const auto* const* loads = static_cast<const bof3::u8* const*>(
                Port_HookTableBase("area_loads", static_cast<const volatile void*>(g_AreaLoads)));
            const auto area_id = actor::read_at<bof3::u16>(g_GameArea, 0u);
            auto* const* list = actor::read_at<bof3::u8* const*>(loads[area_id], kAreaLoadSetupListsOffset);
            g_CurrentActor = rec;
            Area_RunSetupRecords(list[val & 0xFFF]);
            const auto result = actor::read_at<bof3::u16>(rec, actor::kActorMessageIdOffset);
            if (result != 0xFFFFu) UI_MessageStartArea(result & 0xFFF);
            current_member()[actor::kPartyFieldTypeOffset] = g_CurrentActor[actor::kActorCallbackIndexOffset];
            actor::write_at<bof3::u16>(current_member(), actor::kPartyFieldValueOffset, static_cast<bof3::u16>(val));
            ++self[actor::kActorStepOffset];
        }
        ++self[actor::kActorStepOffset];
    } else {
        UI_MessageRequest(0);
    }
    g_SysThreads[kGameRequestOffset] = actor::kGameRequestMessage;
    ++self[actor::kActorStepOffset];
}

void Actor_LeaderExamineChest(void) {
    if (g_SysThreads[kGameRequestOffset] != actor::kGameRequestIdle) return;
    bof3::u8* const self = get_self();
    bof3::u8* const sel = Actor_FindExamineRecord();
    if (sel == nullptr) {
        finish_examine_step(self, 1);
        return;
    }
    bof3::u8* const marks = g_SaveData + kSaveChestFlagsOffset;
    const auto memory = static_cast<bof3::i32>(sel[6u]);
    const auto item_type = sel[4u];
    const auto raw = actor::read_at<bof3::u16>(sel, 4u);
    if (SYS_TestFlag(marks, memory) != 0) {
        finish_examine_step(self, 1);
        return;
    }
    if (item_type == actor::kGameNone) {
        increment_chests_opened();
        if (sel[6u] != actor::kGameNone) SYS_SetFlag(marks, memory);
        SND_SEPlay(0x106);
        Game_RewardZenny((raw >> 8) * 0x28);
        g_SysThreads[kGameRequestOffset] = actor::kGameRequestMessage;
        self[actor::kActorStepOffset] = 2u;
        return;
    }
    bof3::u8* item = Item_GetRecord(item_type, raw >> 8);
    std::memcpy(g_TextVariables, item, 12u);
    g_TextVariables[12u] = 0u;
    if ((Item_Add(item_type, raw >> 8, 1, 0) & 0xFF) != 0) {
        if (sel[6u] != actor::kGameNone) {
            SYS_SetFlag(marks, memory);
            increment_chests_opened();
        }
        SND_SEPlay(0x106);
        finish_examine_step(self, 2);
        return;
    }
    finish_examine_step(self, 3);
}

void Actor_LeaderExamineEnd(void) {
    if (g_SysThreads[kGameRequestOffset] != actor::kGameRequestIdle) return;
    bof3::u8* const self = get_self();
    const auto dir = self[actor::kActorDirectionOffset];
    if ((g_GameArea[0x02u] & actor::kAreaFlagWorldMap) != 0u) {
        Actor_RequestRoute(dir);
    } else {
        Script_Request(dir);
    }
    self[actor::kActorModeOffset] = 1u;
    self[actor::kActorStepOffset] = 0u;
}

void Actor_LeaderExamineRecord(void) {
    if (g_SysThreads[kGameRequestOffset] == actor::kGameRequestMessage) return;
    alignas(8) bof3::u8 rec[actor::kActorStride]{};
    const auto type = current_member()[actor::kPartyFieldTypeOffset];
    rec[actor::kActorCallbackIndexOffset] = type;
    actor::write_at<bof3::u16>(rec, actor::kActorMessageIdOffset,
                               actor::read_at<bof3::u16>(current_member(), actor::kPartyFieldValueOffset));
    if (type != actor::kGameNone) Game_ScenarioDispatchRecord(rec);
    get_self()[actor::kActorStepOffset] = 2u;
}

void Actor_ScreenSpriteUpdate(void) {
    g_ActorScreenSpriteModeHandlers[get_self()[actor::kActorModeOffset]]();
}

void Actor_ScreenSpriteStart(void) {
    actor::start_screen_sprite(get_self(), s_ActorScreenSpriteScripts, &Area_SceneSelectRecord, &Script_Select);
}

void Actor_ScreenSpriteTypeUpdate(void) {
    g_ActorScreenSpriteTypeHandlers[get_self()[actor::kActorVarsOffset + 3u]]();
}

void Actor_ScreenSpriteBlink(void) {
    bof3::u8* const self = get_self();
    --self[actor::kActorTimerOffset];
    if (self[actor::kActorTimerOffset] == 0u) {
        ++self[actor::kActorModeOffset];
        return;
    }
    Script_AnimStepLoop();
    if ((self[actor::kActorTimerOffset] & 4u) != 0u) {
        if (self[actor::kActorVarsOffset + 2u] == 6u) {
            Area_AddActor();
        } else {
            Area_AddGridActor();
        }
    }
}

void Actor_ScreenSpritePlayOnce(void) {
    bof3::u8* const self = get_self();
    if (Script_AnimStepOnce() != 0) ++self[actor::kActorModeOffset];
    if (self[actor::kActorVarsOffset + 2u] == 6u) {
        Area_AddActor();
    } else {
        Area_AddGridActor();
    }
}

void Actor_ScreenSpriteFade(void) {
    actor::fade_screen_sprite(get_self(), &Script_AnimStepLoop, &Area_AddActor, &Area_AddGridActor);
}

void Actor_ScreenSpriteEnd(void) {
    bof3::u8* const self = get_self();
    self[actor::kActorTintROffset] = 0u;
    self[actor::kActorTintGOffset] = 0u;
    self[actor::kActorTintBOffset] = 0u;
    Actor_Clear();
}

void Actor_ScreenSpriteDriftUpdate(void) {
    g_ActorScreenSpriteDriftModeHandlers[get_self()[actor::kActorModeOffset]]();
}

void Actor_ScreenSpriteDriftTypeUpdate(void) {
    bof3::u8* const self = get_self();
    g_ActorScreenSpriteDriftTypeHandlers[self[actor::kActorVarsOffset + 3u]]();
    const auto sx = static_cast<bof3::i16>(actor::read_at<bof3::i16>(self, actor::kActorScreenXOffset) +
                                           actor::read_at<bof3::i32>(self, actor::kActorVelXOffset));
    const auto sy = static_cast<bof3::i16>(actor::read_at<bof3::i16>(self, actor::kActorScreenYOffset) -
                                           actor::read_at<bof3::i32>(self, actor::kActorVelYOffset));
    actor::write_at<bof3::i16>(self, actor::kActorScreenXOffset, sx);
    actor::write_at<bof3::i16>(self, actor::kActorScreenYOffset, sy);
}

} // extern "C"
