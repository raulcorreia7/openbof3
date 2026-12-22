#include <bof3/domain/actor/actor_pool.hpp>
#include <bof3/domain/actor/actor_render.hpp>
#include <bof3/domain/actor/actor_script_selector.hpp>
#include <bof3/domain/actor/actor_spawn.hpp>

namespace {

namespace actor = bof3::domain::actor;

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::u32 kPaletteMirrorAddr = 0x80039600u;

extern "C" {
void* psx_host_ptr(bof3::u32 address);
bof3::u32 psx_guest_addr(const void* ptr);
int Port_HookFuncCall(int id, bof3::i32* out_ret, ...);
const bof3::u8* session_scene_frame(void);

bof3::i8 Script_FindSlot(bof3::i32 code);
bof3::i8 Area_FindOverlappingActor(void);
void Actor_ProjectVisible(void);
void RotTrans(void* svector, void* vector, bof3::i32* flag);
void* RotMatrix(void* svector, void* matrix);
bof3::u32 Script_Request(bof3::u8 script_id);
void Script_Select(bof3::u8 script_id);
void Script_Begin(bof3::i32 script_id, bof3::i32 context);

extern bof3::u8 g_Actors[];
extern bof3::u8 g_SpawnedActors[];
extern actor::VoidFn g_ActorTypes[];
extern bof3::u8 g_AreaDrawMode;
extern bof3::u8 g_GfxPalettePending;
extern bof3::u8 g_GfxTransferCount;
extern bof3::u16 g_GfxTransferDestParams[];
extern bof3::u32 g_GfxTransferSources[];
extern bof3::u8 g_GameArea[];
extern const bof3::i32* g_SceneFlags;
extern bof3::u8 g_Game[];
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_ScriptSelectorSpecs[];
extern bof3::u8* g_CurrentActor;
extern bof3::u8 g_RouteSpeedScale[];
} // extern "C"

bof3::u8* scratch_self_slot() noexcept {
    return static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr)) + actor::kScratchSelfOffset;
}

bof3::u8* get_self() noexcept {
    return actor::read_at<bof3::u8*>(scratch_self_slot(), 0u);
}

void set_self(bof3::u8* target) noexcept {
    actor::write_at<bof3::u8*>(scratch_self_slot(), 0u, target);
}

} // namespace

extern "C" {

void Actor_ReadValue(void) {
    actor::read_actor_value(&get_self, g_Actors, &Script_FindSlot, &Area_FindOverlappingActor);
}

void Actor_DispatchAll(void) {
    actor::dispatch_all_spawned(g_SpawnedActors, g_ActorTypes, &set_self);
}

void Actor_BuildTransformMatrix(void* matrix) {
    actor::build_transform_matrix(get_self(), static_cast<bof3::u8*>(matrix), &RotTrans, &RotMatrix);
}

void Actor_ProjectForDraw(void) {
    actor::project_for_draw(get_self(), g_AreaDrawMode, &Actor_ProjectVisible);
}

void Actor_SetSemiTransparent(void) {
    auto* palette = static_cast<bof3::u16*>(psx_host_ptr(kPaletteMirrorAddr));
    actor::set_semi_transparent(palette, &get_self, &g_GfxPalettePending);
}

void Actor_SelectSprite(bof3::u32 record_index) {
    const actor::TransferState transfer{
        .count = &g_GfxTransferCount,
        .dest_params = g_GfxTransferDestParams,
        .sources = g_GfxTransferSources,
        .guest_addr = &psx_guest_addr,
    };
    actor::select_sprite(&get_self, record_index, transfer);
}

bof3::i32 Script_ReadValue(bof3::u32 type) {
    bof3::i32 hooked = 0;
    if (Port_HookFuncCall(actor::kHookScriptReadValue, &hooked, type) != 0) {
        return hooked;
    }
    const actor::ScriptReadEnv env{
        .scene_frame = session_scene_frame(),
        .game_area = g_GameArea,
        .scene_flags = &g_SceneFlags,
        .game = g_Game,
        .save_data = g_SaveData,
        .get_self = &get_self,
    };
    return actor::read_script_value(type, env);
}

void Script_DispatchSelector(bof3::u8 selector) {
    const actor::SelectorDispatchCallbacks cb{
        .request = &Script_Request,
        .select = &Script_Select,
        .begin = &Script_Begin,
    };
    actor::dispatch_selector(&get_self, g_CurrentActor, g_ScriptSelectorSpecs, selector, cb);
}

void Actor_StartFacingScript(void) {
    actor::start_facing_script(&get_self, &Script_Select, &Script_DispatchSelector);
}

void Actor_SetOptionFlags(const bof3::u8* script) {
    actor::set_option_flags(&get_self, g_CurrentActor, g_RouteSpeedScale, script);
}

} // extern "C"
