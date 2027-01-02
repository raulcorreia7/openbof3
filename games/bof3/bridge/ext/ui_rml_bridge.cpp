#include <engine/core/format_adapters.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/mod_gui.hpp>

#include "compat/memcard/memcard.h"
#include "games/bof3/bridge/ext/text_i18n_bridge.hpp"
#include "games/bof3/bridge/ext/ui_bindings.hpp"
#include "games/bof3/bridge/host/port.h"
#include "games/bof3/bridge/scene/scene_classifier.hpp"
#include "games/bof3/bridge/scene/scene_hooks.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <limits>
#include <span>
#include <utility>
#include <vector>

extern "C" {
#include "area/map.h"
#include "audio/audio.h"
#include "common/fixed.h"
#include "engine/slus/slus.h"
#include "engine/state/mode/mode.h"
#include "game.h"
#include "game/game.h"
#include "game/state.h"
#include "game/text.h"
#include "match/bss_aliases.h"
#include "menu/gameui.h"
#include "menu/save_data.h"
#include "overlays/menu/shop/00/shop_00.h"
#include "overlays/menu/start/08/start_08.h"
#include "slus/data.h"
#include "slus/exports.h"
#include "sys/sched.h"

// Overlay-local tables retain their own storage even when they share the same retail address.
extern u8 g_SaveSlotFirstStart PSYQ_SYMBOL("g_SaveSlotFirst__emi_etc_start_08");
extern u8 g_SaveSlotCountStart PSYQ_SYMBOL("g_SaveSlotCount__emi_etc_start_08");
extern SaveSlotRow g_SaveSlotsStart[SAVE_SLOT_ROW_COUNT] PSYQ_SYMBOL("g_SaveSlots__emi_etc_start_08");
extern u8 g_SaveSlotFirstShop PSYQ_SYMBOL("g_SaveSlotFirst__emi_etc_shop_00");
extern u8 g_SaveSlotCountShop PSYQ_SYMBOL("g_SaveSlotCount__emi_etc_shop_00");
extern SaveSlotRow g_SaveSlotsShop[SAVE_SLOT_ROW_COUNT] PSYQ_SYMBOL("g_SaveSlots__emi_etc_shop_00");
}

namespace bof3::bridge {
namespace bindings {
[[nodiscard]] static char NamePunctuation(u8 c) {
    switch (c) {
    case ' ':
    case STRING_SPACE:
        return ' ';
    case STRING_LPAREN:
        return '(';
    case STRING_RPAREN:
        return ')';
    case STRING_COMMA:
    case STRING_FULLWIDTH_COMMA:
        return ',';
    case STRING_HYPHEN:
        return '-';
    case STRING_PERIOD:
        return '.';
    case STRING_QUESTION:
        return '?';
    case STRING_EXCLAMATION:
        return '!';
    case STRING_PLUS:
        return '+';
    case STRING_APOSTROPHE:
        return '\'';
    case STRING_FULLWIDTH_COLON:
        return ':';
    default:
        return 0;
    }
}

static bool IsNameLetterOrDigit(u8 c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

Str DecodeBof3Name(const u8* bytes, usize max_len) {
    if (bytes == nullptr || max_len == 0u) return {};
    Str out;
    out.reserve(max_len);
    for (usize i = 0u; i < max_len; ++i) {
        const u8 c = bytes[i];
        if (c == 0x00u) break;
        const char ch = IsNameLetterOrDigit(c) ? static_cast<char>(c) : NamePunctuation(c);
        if (ch) out.push_back(ch);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    const usize first = out.find_first_not_of(' ');
    if (first == Str::npos) return {};
    if (first > 0u) out.erase(0u, first);
    return out;
}

struct UiImageSize {
    u32 width{}, height{};
    bool operator==(const UiImageSize&) const = default;
};

struct UiImage {
    Str path;
    u32 scale;
    usize size;
    [[nodiscard]] UiImageSize LogicalSize(const UiFiles& files, u32 width, u32 height) const;
};

static UiImage FindImage(const UiFiles& files, StrView direct, const char* cooked) {
    const auto slash = direct.rfind('/');
    const auto name = slash == StrView::npos ? direct : direct.substr(slash + 1);
    const auto stem = "ui/resolved/" + Str{name.substr(0, name.rfind('.'))};
    u8 scale{};
    usize read{};
    sdk::FileStat info{};
    if (files.StatFile((stem + ".scale").c_str(), &info) && info.exists && info.size == 1 &&
        files.ReadFile((stem + ".scale").c_str(), &scale, 1, &read) && read == 1 && scale &&
        files.StatFile((stem + ".image").c_str(), &info) && info.exists && !info.is_directory && info.size)
        return {stem + ".image", scale, static_cast<usize>(info.size)};
    for (const Str& path : {Str{direct}, Str{cooked}}) {
        if (!files.StatFile(path.c_str(), &info) || !info.exists) continue;
        if (info.is_directory || !info.size) return {};
        return {path, 1, static_cast<usize>(info.size)};
    }
    return {};
}

bool HasAtlas(const UiFiles& files, const char* direct, const char* cooked) {
    return FindImage(files, direct, cooked).size != 0;
}

UiImageSize UiImage::LogicalSize(const UiFiles& files, u32 width, u32 height) const {
    if (!size) return {};
    std::vector<u8> bytes(size);
    usize read{};
    if (!files.ReadFile(path.c_str(), bytes.data(), size, &read) || read != size) return {};
    const auto image =
        ::core::DecodeImage(std::as_bytes(std::span{bytes}), {.max_dimension = std::max(width, height) * scale,
                                                              .max_pixels = width * height * scale * scale});
    if (!image || image->width % scale || image->height % scale) return {};
    return {image->width / scale, image->height / scale};
}

bool HasUiImage(const UiFiles& vfs, const char* direct, const char* cooked, u32 width, u32 height) {
    return FindImage(vfs, direct, cooked).LogicalSize(vfs, width, height) == UiImageSize{width, height};
}

LatinSheet ReadLatinSheet(const UiFiles& files) {
    constexpr UiImageSize kPage{kTextureExtent, 2u * kLatinStrip};
    const auto size = FindImage(files, "ui/chrome/latin.png", "legacy-cooked/ui/chrome/latin.png")
                          .LogicalSize(files, kPage.width, kPage.height);
    if (size == kPage) return LatinSheet::Page;
    if (size == UiImageSize{kLatinWidth, kPackedLatinHeight}) return LatinSheet::Packed;
    return LatinSheet::Missing;
}

} // namespace bindings
using namespace bindings;
namespace {
struct ScreenEntry {
    const char* id = "";
    UiScreenId screen = UiScreenId::FieldHud;
    bool bridge_managed = true;
};

constexpr std::array<ScreenEntry, 12> kOverlayScreens{{
    {"field_hud", UiScreenId::FieldHud, true},
    {"battle_hud", UiScreenId::BattleHud, true},
    {"camp_menu", UiScreenId::CampMenu, true},
    {"dialogue_overlay", UiScreenId::Dialogue, true},
    {"shop_menu", UiScreenId::Shop, true},
    {"title_screen", UiScreenId::Title, false},
    {"settings_and_mods", UiScreenId::Settings, false},
    {"world_map", UiScreenId::WorldMap, true},
    {"fishing_hud", UiScreenId::Fishing, true},
    {"fairy_village", UiScreenId::FairyVillage, true},
    {"save_browser", UiScreenId::SaveBrowser, false},
    {"mod_widgets", UiScreenId::ModWidgets, true},
}};

constexpr u32 kBridgeManagedMask = kBitFieldHud | kBitBattleHud | kBitCampMenu | kBitDialogue | kBitShop |
                                   kBitWorldMap | kBitFishing | kBitFairyVillage | kBitModWidgets;

[[nodiscard]] u32 ScreenBitForId(StrView screen_id) noexcept {
    for (const ScreenEntry& entry : kOverlayScreens) {
        if (entry.id == screen_id) return 1u << static_cast<u32>(entry.screen);
    }
    return 0u;
}

[[nodiscard]] StrView ResolveMapRegion(u32 area) noexcept {
    struct Region {
        u32 id;
        StrView name;
    };
    static constexpr Region kRegions[] = {
        {AREA_ID_YRAAL_WORLD_MAP, "Yraal"},
        {AREA_ID_YRAAL_WORLD_MAP_BEFORE_NUE, "Yraal"},
        {AREA_ID_WYNDIA_WORLD_MAP, "Wyndia"},
        {AREA_ID_MOMO_TOWER_WORLD_MAP, "Momo's Tower"},
        {AREA_ID_RHAPALA_WORLD_MAP, "Rhapala"},
        {AREA_ID_URKAN_TAPA_WORLD_MAP, "Urkan Tapa"},
        {AREA_ID_TIDAL_CAVES_ENTRANCE, "Tidal Caves"},
        {AREA_ID_DAUNA_WORLD_MAP, "Dauna"},
        {AREA_ID_STEEL_BEACH_MAP, "Steel Beach"},
        {AREA_ID_KOMBINAT_WORLD_MAP, "Kombinat"},
        {AREA_ID_DRAGNIER_WORLD_MAP, "Dragnier"},
        {AREA_ID_DESERT_OF_DEATH_MAP, "Desert of Death"},
    };
    for (const auto& region : kRegions)
        if (region.id == area) return region.name;
    return {};
}

[[nodiscard]] StrView ResolveFishingSpot(u32 area) noexcept {
    switch (area) {
    case AREA_ID_FISHING_YRAAL:
        return "Yraal";
    case AREA_ID_FISHING_RHAPALA:
        return "Rhapala";
    case AREA_ID_FISHING_DAUNA:
        return "Dauna";
    default:
        return {};
    }
}

[[nodiscard]] StrView ReadFishingPhase() noexcept {
    // The pond overlay dispatches FishingSceneMode from the leader's step. Entry, reset,
    // survey and exit have no live equipment HUD.
    constexpr StrView kPhases[]{"", "Ready", "Casting", "Waiting", "Hooked", "Snagged", "Line broke", "Escaped"};
    const usize step = g_Game.members[0].header.step;
    return step < std::size(kPhases) ? kPhases[step] : StrView{};
}

constexpr u8 kFishingMenuStep = 9u; // FishingSceneMode::FISHING_SCENE_MENU

[[nodiscard]] StrView SelectFishingHUD(const WorldState& world) noexcept {
    if ((g_GameArea.request_flags & AREA_LOAD_FLAG_FISHING) == 0u || world.area_id != g_GameArea.area_id ||
        ResolveFishingSpot(world.area_id).empty())
        return {};
    if (g_Game.members[0].header.step == kFishingMenuStep) return "fishing_hud";
    if (ReadFishingPhase().empty()) return {};
    const auto& gear = g_SaveData.fishing_equipment;
    if (gear.rod_id < ACCESSORY_WOODEN_ROD || gear.rod_id > ACCESSORY_MASTERS_ROD || gear.lure_id < ACCESSORY_WORM ||
        gear.lure_id > ACCESSORY_DING_FROG ||
        gear.rod_id >= HookSystem::TableCounts::Get("accessories", ACCESSORY_COUNT))
        return {};
    return "fishing_hud";
}

[[nodiscard]] StrView SelectFieldHUD(const WorldState& world) noexcept {
    if ((g_GameArea.request_flags & AREA_LOAD_FLAG_FAIRY_VILLAGE) != 0u) {
        if (world.area_id != g_GameArea.area_id || world.area_id < AREA_ID_FAIRY_VILLAGE_DOLPHIN ||
            world.area_id > AREA_ID_FAIRY_VILLAGE_185 || g_SaveData.fairy_count < 0)
            return {};
        const bool populated =
            std::ranges::any_of(g_SaveData.fairy_jobs, [](const FairyJob& job) { return job.active != 0u; });
        return populated ? "fairy_village" : "";
    }
    if ((g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP) != 0u || world.area_id == AREA_ID_DESERT_OF_DEATH_MAP) {
        if (!world.has_position || world.area_id != g_GameArea.area_id || ResolveMapRegion(world.area_id).empty())
            return {};
        return "world_map";
    }
    return "field_hud";
}

[[nodiscard]] StrView SelectWorldHUD(const WorldState& world) noexcept {
    if (world.has_battle) return "battle_hud";
    return world.has_position ? SelectFieldHUD(world) : StrView{};
}

[[nodiscard]] StrView SelectActiveOverlayScreen(const WorldState& world) noexcept {
    if (g_SysThreads[0].entry != Game_UpdateMain) return {};
    switch (g_GameMode) {
    case GAME_MODE_NEW_GAME:
    case GAME_MODE_AREA_LOAD:
        return {};
    case GAME_MODE_BATTLE:
        return "battle_hud";
    case GAME_MODE_MENU:
    case GAME_MODE_ABILITY_MENU:
    case GAME_MODE_SHISU:
        return CampVisible(world) ? "camp_menu" : "";
    case GAME_MODE_MESSAGE:
        return "dialogue_overlay";
    case GAME_MODE_SHOP:
        return ShopVisible() ? "shop_menu" : "";
    case GAME_MODE_FISHING:
        return SelectFishingHUD(world);
    case GAME_MODE_FIELD:
        return SelectFieldHUD(world);
    default:
        break;
    }
    return SelectWorldHUD(world);
}

template <class UiT> void BindVillageHUD(const UiT& ui) {
    // Village upkeep consumes fairy_count as food. Each active job row is one resident, including idle fairies.
    i64 population = 0;
    i64 assigned = 0;
    i64 expeditions = 0;
    constexpr u8 kTripUnderway = 1u;
    constexpr usize kRowsPerRoom = 2u; // Room settings followed by the battle timer.
    for (const FairyJob& job : g_SaveData.fairy_jobs) {
        if (job.active == 0u) continue;
        ++population;
        if (job.type == FAIRY_JOB_IDLE) continue;
        ++assigned;
        const usize row = (job.type - 1u) * kRowsPerRoom;
        if (row < std::size(g_SaveData.fairy_rooms) && g_SaveData.fairy_rooms[row][0] == FAIRY_ROOM_EXPLORER &&
            job.record_state == kTripUnderway)
            ++expeditions;
    }
    BindInt(ui, "fairy.population", population);
    BindInt(ui, "fairy.culture", g_SaveData.fairy_culture);
    BindInt(ui, "fairy.food", g_SaveData.fairy_count);
    BindInt(ui, "fairy.active_jobs", assigned);
    BindInt(ui, "fairy.expeditions", expeditions);
}

// Only these events display the village roster and population report. Other conversations
// share the field and the font, but belong to the native message system.
[[nodiscard]] StrView AuxiliaryModel(StrView screen) noexcept {
    if (screen == "fishing_hud" && g_Game.members[0].header.step == kFishingMenuStep) return "fishing";
    if (screen == "world_map" && (g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP) != 0u &&
        g_SaveData.scene_event.mode == SCENE_EVENT_NONE)
        return "world";
    constexpr u8 kManage = 14;
    constexpr u8 kPopulationChange = 26;
    const auto event = g_SaveData.scene_event.mode;
    if (screen == "fairy_village" && (std::cmp_equal(event, kManage) || std::cmp_equal(event, kPopulationChange)))
        return "fairy";
    return {};
}

[[nodiscard]] bool LatinCell(const RecordedVertex& a) noexcept {
    return a.u >= 0 && a.u <= kLatinWidth - kPixelCell && a.v >= kLetterTop && a.v <= kLetterBottom &&
           std::fmod(a.u, kPixelCell) == 0 && std::fmod(a.v, kLetterHeight) == 0;
}

[[nodiscard]] bool MatchesAuxiliaryCell(std::span<const RecordedVertex> vertices, f32 width) noexcept {
    const auto& a = vertices.front();
    if (std::trunc(a.x) != a.x || std::trunc(a.y) != a.y) return false;
    for (usize i = 0; i < vertices.size(); ++i) {
        const auto& p = vertices[i];
        const f32 dx = i & 1u ? width : 0.f;
        const f32 dy = i & 2u ? kLetterHeight : 0.f;
        if (p.r != kNeutralTint || p.g != kNeutralTint || p.b != kNeutralTint || p.x != a.x + dx || p.y != a.y + dy ||
            p.u != a.u + dx || p.v != a.v + dy)
            return false;
    }
    return true;
}

[[nodiscard]] bool AuxiliaryQuadMatches(const DisplayPageBuffer& page, const RecordedPrim& prim, bool hand) noexcept {
    if (prim.vertex_count != kQuadCorners || !prim.textured || prim.raw_tex || prim.semi == hand ||
        prim.twin != psx::GPURegisters::kDefaultWindow || prim.first_vertex > page.vertices.size() ||
        page.vertices.size() - prim.first_vertex < kQuadCorners)
        return false;
    const auto vertices = std::span{page.vertices}.subspan(prim.first_vertex, kQuadCorners);
    const auto& a = vertices.front();
    const f32 width = hand ? kHandWidth : kPixelCell;
    if (a.x < std::max<i32>(0, prim.clip_x0) || a.y < std::max<i32>(0, prim.clip_y0) ||
        a.x + width > std::min<i32>(kStageWidth, prim.clip_x1 + 1) ||
        a.y + kLetterHeight > std::min<i32>(kStageHeight, prim.clip_y1 + 1))
        return false;
    return MatchesAuxiliaryCell(vertices, width);
}

// RML draws above the whole page. A resident's details, for example, cover part of
// the food and culture row. Keep any intersecting ink in its original draw order.
[[nodiscard]] bool CoveredGlyph(const DisplayPageBuffer& page, usize index) noexcept {
    const auto& a = page.vertices[page.prims[index].first_vertex];
    for (const auto& later : std::span{page.prims}.subspan(index + 1)) {
        // A terminal fishing cursor is validated separately and drawn above these glyphs.
        if (later.bucket == psx::DrawBucket::TopFade) continue;
        if (later.vertex_count < kQuadCorners - 1 || later.vertex_count > kQuadCorners ||
            later.first_vertex > page.vertices.size() || page.vertices.size() - later.first_vertex < later.vertex_count)
            continue;
        const auto vertices = std::span{page.vertices}.subspan(later.first_vertex, later.vertex_count);
        const auto x = std::ranges::minmax_element(vertices, {}, &RecordedVertex::x);
        if (x.max->x <= a.x || x.min->x >= a.x + kPixelCell) continue;
        const auto y = std::ranges::minmax_element(vertices, {}, &RecordedVertex::y);
        if (y.max->y > a.y && y.min->y < a.y + kLetterHeight) return true;
    }
    return false;
}

[[nodiscard]] bool IsAuxiliaryGlyph(const DisplayPageBuffer& page, const RecordedPrim& prim) noexcept {
    return prim.bucket == psx::DrawBucket::GameUI && prim.tpage == kTextPage &&
           (prim.clut == kNormalClut || prim.clut == kMutedClut) && AuxiliaryQuadMatches(page, prim, false) &&
           LatinCell(page.vertices[prim.first_vertex]);
}

[[nodiscard]] bool SelectAuxiliaryInk(DisplayPageBuffer& page, bool fishing) {
    constexpr usize kMaxGlyphs = 256;
    for (usize index = 0; index < page.prims.size(); ++index) {
        const auto& prim = page.prims[index];
        if (prim.bucket == psx::DrawBucket::TopFade) {
            if (!fishing || prim.tpage != kFontPage || prim.clut != kAccentClut) return false;
            if (&prim != &page.prims.back() || !AuxiliaryQuadMatches(page, prim, true)) return false;
            const auto& a = page.vertices[prim.first_vertex];
            if (a.u != kHandU || a.v != kHandV || page.projected_ui.empty()) return false;
        } else {
            if (!IsAuxiliaryGlyph(page, prim) || CoveredGlyph(page, index)) continue;
            if (page.projected_ui.size() == kMaxGlyphs) return false;
        }
        page.projected_ui.push_back(index);
    }
    return !page.projected_ui.empty();
}

[[nodiscard]] bool AuxiliaryGrid(u32 width, u32 height) {
    return SupportsPixelGrid(width, height, HookSystem::Policy().widescreen);
}

[[nodiscard]] bool HasAuxiliaryArt(const UiFiles& files, bool fishing, LatinSheet& latin) {
    latin = ReadLatinSheet(files);
    return latin != LatinSheet::Missing &&
           (!fishing || HasUiImage(files, "ui/chrome/cursor_hand.png", "legacy-cooked/ui/chrome/cursor_hand.png",
                                   kHandWidth, kLetterHeight));
}

// The displayed page owns pen positions and cursor cadence. Input, sounds and animation stay native.
void BindAuxiliaryInk(const ScreenBindings& hud, DisplayPageBuffer& page, StrView model, u32 bit) {
    constexpr double kPixelsPerVh = 2.4;
    const auto offset = [](f32 coordinate) { return std::format("{}vh", coordinate / kPixelsPerVh); };
    const bool hand = page.prims[page.projected_ui.back()].bucket == psx::DrawBucket::TopFade;
    const usize count = page.projected_ui.size() - hand;
    for (usize i = 0; i < count; ++i) {
        const auto& prim = page.prims[page.projected_ui[i]];
        const auto& g = page.vertices[prim.first_vertex];
        const auto row = std::format("{}.glyphs[{}].", model, i);
        const i32 v = LatinRow(hud.latin, static_cast<i32>(g.v), prim.clut == kMutedClut);
        BindText(hud, row + "left", offset(g.x));
        BindText(hud, row + "top", offset(g.y));
        BindText(hud, row + "rect", std::format("{} {} {} {}", static_cast<i32>(g.u), v, kPixelCell, kLetterHeight));
    }
    BindInt(hud, std::format("{}.glyphs.size", model), static_cast<i64>(count));
    if (hand) {
        const auto& cursor = page.vertices[page.prims.back().first_vertex];
        BindText(hud, "fishing.hand[0].left", offset(cursor.x));
        BindText(hud, "fishing.hand[0].top", offset(cursor.y));
    }
    if (model == "fishing") BindInt(hud, "fishing.hand.size", hand ? 1 : 0);
    BindBool(hud, std::format("{}.menu", model), hud.accepted);
    if (hud.accepted)
        page.projected_ui_mask = bit;
    else
        page.ClearUIProjection();
}

// These HUDs coexist with native gameplay. A visible document never owns the input or replaces the native layer.
template <class UiT>
void BindAuxiliaryHUD(const UiT& ui, const UiRmlBridge& bridge, StrView active_screen, const WorldState& world) {
    if (active_screen == "world_map") {
        HookSystem::SetScreenReplacementReady(UiScreenId::WorldMap, false);
        BindBool(ui, "world.native_layout", true);
        BindBool(ui, "world.menu", false);
        const StrView region = ResolveMapRegion(world.area_id);
        BindText(ui, "world.region_name",
                 bridge.ResolveUiText(std::format("game.area.{}", world.area_id), region, region));
        BindText(ui, "world.coords", std::format("{}, {}", FIX_INT(world.pos_x), FIX_INT(world.pos_y)));
        const bool desert = world.area_id == AREA_ID_DESERT_OF_DEATH_MAP;
        BindBool(ui, "world.desert_active", desert);
        BindInt(ui, "world.desert_water", desert ? g_SaveData.desert.reserve : 0);
    } else if (active_screen == "fishing_hud") {
        HookSystem::SetScreenReplacementReady(UiScreenId::Fishing, false);
        BindBool(ui, "fishing.native_layout", true);
        BindBool(ui, "fishing.menu", false);
        if (g_Game.members[0].header.step == kFishingMenuStep) return;
        const auto& gear = g_SaveData.fishing_equipment;
        const auto* accessories = g_Accessories;
        const Str rod = DecodeBof3Name(accessories[gear.rod_id].header.name, ITEM_NAME_LENGTH);
        const Str lure = DecodeBof3Name(accessories[gear.lure_id].header.name, ITEM_NAME_LENGTH);
        const StrView spot = ResolveFishingSpot(world.area_id);
        BindText(ui, "fishing.spot_name", bridge.ResolveUiText(std::format("game.area.{}", world.area_id), spot, spot));
        BindText(ui, "fishing.state", Str{ReadFishingPhase()});
        BindText(ui, "fishing.rod_name", rod);
        BindText(ui, "fishing.lure_name", lure);
        BindInt(ui, "fishing.lure_count", gear.lure_count);
        BindBool(ui, "fishing.ready", !rod.empty() && !lure.empty());
    } else if (active_screen == "fairy_village") {
        HookSystem::SetScreenReplacementReady(UiScreenId::FairyVillage, false);
        BindBool(ui, "fairy.native_layout", true);
        BindBool(ui, "fairy.menu", false);
        BindVillageHUD(ui);
    }
}

[[nodiscard]] bool IsFrontendStep(MenuCampStep step) noexcept {
    constexpr u16 kFrontendMenu = 1u;
    return g_SysThreads[0].entry == Game_UpdateCampMenu && g_GameMode == kFrontendMenu && g_GameEntrySubstate == step;
}

[[nodiscard]] bool TitleChoiceReady() noexcept {
    return IsFrontendStep(MENU_CAMP_STEP_UPDATE_CHOICE) && g_MenuCampStep < std::size(g_MenuCampChoiceStepHandlers) &&
           g_MenuCampChoiceStepHandlers[g_MenuCampStep] == Menu_CampChoicePick &&
           (g_UIMessageState.flags & FRONTEND_FLAG_CONFIRM) != 0u;
}

// Configuration here belongs to the new-game flow. The host settings modal has its own input and model.
[[nodiscard]] bool InFrontendConfig() noexcept {
    constexpr u16 kConfig = 2u;
    if (g_SysThreads[0].entry != Game_UpdateCampMenu || g_GameMode != kConfig ||
        g_MenuStep.state >= std::size(g_MenuConfigStepHandlers))
        return false;
    const auto step = g_MenuConfigStepHandlers[g_MenuStep.state];
    return step == Menu_ConfigChooseHeader || step == Menu_ConfigChooseOption || step == Menu_ConfigChooseButtons;
}

[[nodiscard]] bool CanProjectSystemMenu(const sdk::HostServices& host, u32 width, u32 height) noexcept {
    if (!InFrontendConfig() && !TitleChoiceReady()) return false;
    if (!SupportsPixelGrid(width, height, true)) return false;
    return HasAtlas(host.VFS(), "ui/chrome/system_menu.png", "legacy-cooked/ui/chrome/system_menu.png");
}

[[nodiscard]] bool IsMenuCursor(const RecordedPrim& prim, const RecordedVertex& a, const RecordedVertex& b) noexcept {
    return prim.tpage == kFontPage && !prim.semi && prim.clut == kAccentClut && a.u == kHandU && a.v == kHandV &&
           b.u == (kHandU + kHandWidth) && b.v == (kHandV + kHandHeight);
}

[[nodiscard]] bool IsConfigSprite(const RecordedPrim& prim, const RecordedVertex& a, const RecordedVertex& b) noexcept {
    constexpr int kConfigBottom = 144;
    if (prim.bucket == psx::DrawBucket::TopFade) return IsMenuCursor(prim, a, b);
    if (prim.clut != kNormalClut && prim.clut != kAccentClut) return false;
    const auto width = b.u - a.u;
    const auto height = b.v - a.v;
    return prim.tpage == kTextPage && prim.bucket == psx::DrawBucket::GameUI && width == kPixelCell &&
           (height == kPixelCell || height == kLetterHeight) && a.u >= 0 && b.u <= kTextureExtent &&
           a.v >= kLetterTop && b.v <= kConfigBottom;
}

[[nodiscard]] bool IsTitleChoice(const RecordedPrim& prim, const RecordedVertex& a, const RecordedVertex& b) noexcept {
    constexpr u16 kTitlePage = 0x2eu;
    constexpr u16 kChoiceClut = 0x78c2u;
    constexpr int kNewWidth = 128;
    constexpr int kContinueWidth = 144;
    constexpr int kChoiceHeight = 16;
    // Fades and the halo blend against the backdrop. Only the settled choice is opaque.
    return prim.bucket == psx::DrawBucket::GameUI && prim.tpage == kTitlePage && prim.clut == kChoiceClut &&
           !prim.semi && a.u == 0 &&
           ((a.v == 0 && b.u == kNewWidth && b.v == kChoiceHeight) ||
            (g_TitleHasSaveFile && a.v == kChoiceHeight && b.u == kContinueWidth && b.v == (kChoiceHeight * 2)));
}

[[nodiscard]] bool IsSystemSprite(const DisplayPageBuffer& page, const RecordedPrim& prim, bool config) noexcept {
    const auto& a = page.vertices[prim.first_vertex];
    const auto& b = page.vertices[prim.first_vertex + kLastCorner];
    if (a.r != kNeutralTint || a.g != kNeutralTint || a.b != kNeutralTint || b.x - a.x != b.u - a.u ||
        b.y - a.y != b.v - a.v)
        return false;
    if (!InsideUiClip(prim, a, b)) return false;
    if (config) return IsConfigSprite(prim, a, b);
    return IsTitleChoice(prim, a, b);
}

void SelectSystemSprites(DisplayPageBuffer& page, bool config) {
    constexpr u16 kButtonPage = 0x1du;
    auto& indices = page.projected_ui;
    for (usize index = 0u; index < page.prims.size(); ++index) {
        const auto& prim = page.prims[index];
        if (!prim.textured || prim.vertex_count != kQuadCorners || prim.first_vertex > page.vertices.size() ||
            page.vertices.size() - prim.first_vertex < kQuadCorners)
            continue;
        if (IsSystemSprite(page, prim, config)) {
            indices.push_back(index);
        } else if (config && prim.tpage == kButtonPage && prim.clut == kFrameClut) {
            // Button assignment opens a second frame over the options. Covered text must stay behind it.
            const auto& top = page.vertices[prim.first_vertex];
            const auto& bottom = page.vertices[prim.first_vertex + kLastCorner];
            std::erase_if(indices, [&](usize i) {
                const auto first = page.prims[i].first_vertex;
                const auto& a = page.vertices[first];
                const auto& b = page.vertices[first + kLastCorner];
                return a.x < bottom.x && a.y < bottom.y && b.x > top.x && b.y > top.y;
            });
        }
    }
}

void BindSystemSprites(const auto& ui, DisplayPageBuffer& page) {
    constexpr int kPercent = 100;
    // The displayed page already includes cursor blink, text layout and the native input-to-display delay.
    ScreenBindings bindings{ui};
    const bool config = InFrontendConfig();
    SelectSystemSprites(page, config);
    usize count = 0u;
    for (const usize index : page.projected_ui) {
        const auto& prim = page.prims[index];
        const auto& a = page.vertices[prim.first_vertex];
        const auto& b = page.vertices[prim.first_vertex + kLastCorner];
        constexpr int kChoices = 32;
        constexpr int kFontTop = 72;
        constexpr int kBand = 96;
        const int offset = config ? kChoices - kFontTop + (prim.clut == kAccentClut ? kBand : 0) : 0;
        const auto w = b.u - a.u;
        const auto h = b.v - a.v;
        const auto prefix = std::format("system_sprites[{}].", count++);
        BindText(bindings, prefix + "rect",
                 std::format("{} {} {} {}", static_cast<int>(a.u), static_cast<int>(a.v) + offset, w, h));
        // Percentages refer to the drawable before viewport scaling and pillarboxing.
        BindText(bindings, prefix + "style",
                 std::format("left:{}%;top:{}%;width:{}%;height:{}%;", a.x * kPercent / kStageWidth,
                             a.y * kPercent / kStageHeight, w * kPercent / kStageWidth, h * kPercent / kStageHeight));
    }
    BindInt(bindings, "system_sprites.size", static_cast<i64>(count));
    if (!bindings.accepted) {
        page.ClearUIProjection();
        BindInt(ui, "system_sprites.size", 0);
    } else if (count != 0u) {
        page.projected_ui_mask = kBitTitle;
    }
}

void BindTitle(const auto& ui, const UiRmlBridge& bridge) {
    const bool ready = TitleChoiceReady();
    const bool has_save = ready && g_TitleHasSaveFile != 0u;
    BindBool(ui, "title.retail", g_SysThreads[0].entry == Game_UpdateCampMenu);
    BindBool(ui, "title.ready", ready);
    BindBool(ui, "title.has_save", has_save);
    BindBool(ui, "title.continue_selected", has_save && g_TitleChoiceCursor == 0u);
    if (!ready) return;
    BindText(ui, "title.heading",
             bridge.ResolveUiText("ui.title.heading", "Breath of Fire III", "ブレス オブ ファイアIII"));
    BindText(ui, "title.new_game", bridge.ResolveUiText("ui.title.new_game", "New Game", "はじめから"));
    BindText(ui, "title.continue", bridge.ResolveUiText("ui.title.continue", "Continue", "つづきから"));
    BindText(ui, "title.settings", bridge.ResolveUiText("ui.field.settings", "Settings", "設定"));
}

enum class CardMode : u8 { None, Load, Save };

struct CardMenu {
    CardMode mode = CardMode::None;
    ::core::Span<SaveSlotRow> slots{};
    u8 selected = 0u;
};

[[nodiscard]] CardMenu ReadSlotMenu(CardMode mode, ::core::Span<SaveSlotRow> slots, u8 count, u8 selected) noexcept {
    if (count != slots.size() || selected >= count) return {};
    return {mode, slots, selected};
}

[[nodiscard]] CardMenu ReadCardMenu() noexcept {
    if (g_SaveCardPort < 0 || g_SaveCardPort >= psx::kMemCardPortCount) return {};
    if (IsFrontendStep(MENU_CAMP_STEP_UPDATE_LOAD_GAME) && g_MenuCampStep < std::size(g_MenuLoadGameStepHandlers)) {
        const auto step = g_MenuLoadGameStepHandlers[g_MenuCampStep];
        if (step == Menu_LoadGameChooseCard) return {.mode = CardMode::Load};
        if (step != Menu_LoadGameChooseSlot) return {};
        return ReadSlotMenu(CardMode::Load, g_SaveSlotsStart, g_SaveSlotCountStart, g_SaveSlotFirstStart);
    }

    constexpr u8 kInn = 3u;
    constexpr u8 kInnSave = 3u;
    constexpr u8 kChoosePort = 4u;
    constexpr u8 kChooseSlot = 8u;
    if (g_SysThreads[0].entry != Game_UpdateMain || g_GameMode != GAME_MODE_SHOP || g_MenuStep.step != kInn ||
        g_MenuStep.sub_step != kInnSave) {
        return {};
    }
    if (g_MenuStep.state == kChoosePort) return {.mode = CardMode::Save};
    if (g_MenuStep.state != kChooseSlot) return {};
    return ReadSlotMenu(CardMode::Save, g_SaveSlotsShop, g_SaveSlotCountShop, g_SaveSlotFirstShop);
}

[[nodiscard]] StrView SelectOverlayForViewport(const sdk::HostServices& host, const WorldState& world, u32 width,
                                               u32 height) noexcept {
    if (ReadCardMenu().mode != CardMode::None && SupportsPixelGrid(width, height, true)) return "save_browser";
    if (CanProjectSystemMenu(host, width, height)) return "title_screen";
    return SelectActiveOverlayScreen(world);
}

void BindSaveBrowser(const auto& ui, const UiRmlBridge& bridge) {
    const CardMenu menu = ReadCardMenu();
    BindBool(ui, "save.ready", menu.mode != CardMode::None);
    BindInt(ui, "save_slots.size", static_cast<i64>(menu.slots.size()));
    BindInt(ui, "save.selected_slot", menu.slots.empty() ? 0 : menu.selected + 1);
    if (menu.mode == CardMode::None) return;

    BindText(ui, "save.heading",
             menu.mode == CardMode::Load ? bridge.ResolveUiText("ui.save.load", "Load Game", "ロード")
                                         : bridge.ResolveUiText("ui.save.save", "Save Game", "セーブ"));
    BindText(ui, "save.port_label",
             std::format("{} {}", bridge.ResolveUiText("ui.save.port", "Port", "ポート"), g_SaveCardPort + 1));
    BindText(ui, "save.status",
             menu.slots.empty() ? bridge.ResolveUiText("ui.save.card", "Select a memory card", "メモリーカードを選択")
                                : bridge.ResolveUiText("ui.save.slot", "Select a slot", "スロットを選択"));
    for (usize i = 0; i < menu.slots.size(); ++i) {
        const auto& row = menu.slots[i].bytes;
        const Str prefix = std::format("save_slots[{}].", i);
        const bool occupied = row.card_index != GAME_NONE;
        BindInt(ui, prefix + "index", static_cast<i64>(i + 1));
        BindText(ui, prefix + "label",
                 occupied ? DecodeBof3Name(row.name, sizeof(row.name))
                          : bridge.ResolveUiText("ui.save.empty", "Empty", "空き"));
        BindInt(ui, prefix + "level", occupied ? row.level : 0);
        BindText(ui, prefix + "play_time",
                 occupied ? std::format("{:02}:{:02}:{:02}", row.play_hours, row.play_minutes, row.play_seconds)
                          : Str{});
    }
}

} // namespace

void UiRmlBridge::Attach(::core::i18n::LocalizationCatalog* i18n, bool vanilla) noexcept {
    m_i18n = i18n;
    m_vanilla = vanilla;
    m_dialogue_pens = {};
    m_dialogue_art = DialogueArt::None;
    m_latin = LatinSheet::Missing;
    m_auxiliary_art_ready = false;
    m_seeded = false;
    m_mod_widgets_visible = false;
    m_visibility_synced = false;
    m_last_active_screen = {};
    m_last_mask = 0u;
}

void UiRmlBridge::SetViewportSize(u32 width, u32 height) noexcept {
    // Keep TextI18nBridge in PS1 virtual coordinates (320x240) instead of host framebuffer pixels.
    m_viewport_w = width;
    m_viewport_h = height;
}

u32 UiRmlBridge::SyncReplacedScreensMask(const sdk::HostServiceTable* services) noexcept {
    ActiveTextI18nBridge().BindServices(services);
    u32 mask = 0u;
    if (!m_vanilla && engine_supports_replaced_ui_screens(services)) {
        mask = services->ui->get_replaced_ui_screens_mask(services->host);
    }
    m_last_mask = mask;
    HookSystem::SetReplacedUiScreensMask(mask);
    return mask;
}

Str UiRmlBridge::ResolveAreaDisplayName(u32 area_id) const {
    return Str{LookupAreaName(area_id).text};
}

UiRmlBridge::AreaName UiRmlBridge::LookupAreaName(u32 area_id) const {
    if (m_i18n != nullptr && !m_vanilla) {
        constexpr StrView kPrefix = "game.area.";
        std::array<char, kPrefix.size() + std::numeric_limits<u32>::digits10 + 1u> key{};
        const char* const end = std::format_to(key.data(), "{}{}", kPrefix, area_id);
        auto locale = m_i18n->Snapshot();
        StrView id{key.data(), end};
        auto hit = locale->Text(id);
        if (hit.empty()) hit = locale->Text(id.substr(StrView{"game."}.size()));
        if (!hit.empty()) return {hit, std::move(locale)};
    }
    switch (area_id) {
    case AREA_ID_MCNEIL:
        return {"McNeil"};
    case AREA_ID_DAUNA_MINE_ADULT:
    case AREA_ID_DAUNA_MINE_WORKER:
    case AREA_ID_DAUNA_MINE_WHELP:
        return {"Dauna Mine"};
    case AREA_ID_CEDAR_WOODS_BEFORE_NUE:
    case AREA_ID_CEDAR_WOODS_HOUSE_AFTER_BALIO_SUNDER:
        return {"Cedar Woods"};
    case AREA_ID_MCNEIL_MANOR:
        return {"McNeil Manor"};
    case AREA_ID_YRAAL_WORLD_MAP:
        return {"Yraal"};
    case AREA_ID_MOUNT_GLAUS:
        return {"Mount Glaus"};
    case AREA_ID_WYNDIA_LOWER:
    case AREA_ID_WYNDIA_UPPER:
        return {"Wyndia"};
    case AREA_ID_CAMP_BEFORE_ANGEL_TOWER:
        return {"Camp"};
    default:
        return {"Breath of Fire III"};
    }
}

Str UiRmlBridge::ResolveUiText(StrView key, StrView en_fallback, StrView ja_fallback) const {
    if (m_i18n != nullptr && !m_vanilla) {
        Str hit = m_i18n->Resolve(key);
        if (hit.empty() && key.starts_with("game.area.")) hit = m_i18n->Resolve(key.substr(StrView{"game."}.size()));
        if (!hit.empty()) return hit;
        const Str tag = m_i18n->ActiveLocaleTag();
        if (tag == "ja" || tag.starts_with("ja-") || tag.starts_with("ja_")) {
            return Str{ja_fallback};
        }
    }
    return Str{en_fallback};
}

namespace {

void SyncOverlayScreenVisibility(const auto& ui, StrView active_screen, StrView previous, bool mod_widgets_visible) {
    for (const ScreenEntry& entry : kOverlayScreens) {
        const bool frontend = (entry.screen == UiScreenId::Title || entry.screen == UiScreenId::SaveBrowser) &&
                              (entry.id == active_screen || entry.id == previous);
        if (!entry.bridge_managed && !frontend) continue;
        const bool show = (entry.screen == UiScreenId::ModWidgets)
                              ? mod_widgets_visible
                              : (!active_screen.empty() && entry.id == active_screen);
        if (show) {
            (void)ui.ShowScreen(entry.id);
        } else {
            (void)ui.HideScreen(entry.id);
        }
    }
}

void SeedInitialUiBindings(const auto& ui, const auto& resolve_ui) {
    BindBool(ui, "menu.text_layout", false);
    BindBool(ui, "battle.boss.active", false);
    BindInt(ui, "battle.boss.index", -1);
    BindInt(ui, "battle.boss.hp_percent", 0);
    BindText(ui, "battle.label.phase", resolve_ui("ui.battle.phase", "Phase", "フェーズ"));
    BindText(ui, "battle.label.attack", resolve_ui("ui.battle.cmd.attack", "Attack", "こうげき"));
    BindText(ui, "battle.label.ability", resolve_ui("ui.battle.cmd.ability", "Ability", "とくぎ"));
    BindText(ui, "battle.label.item", resolve_ui("ui.battle.cmd.item", "Item", "アイテム"));
    BindText(ui, "battle.label.gene", resolve_ui("ui.battle.cmd.gene", "Splice Gene", "ジーン"));
    BindText(ui, "battle.label.defend", resolve_ui("ui.battle.cmd.defend", "Defend", "ぼうぎょ"));
    BindText(ui, "battle.label.dragon_genes",
             resolve_ui("ui.battle.dragon_genes", "Dragon Gene Splicing", "ドラゴン変身"));
    BindText(ui, "field.label.play_time", resolve_ui("ui.field.play_time", "Play Time", "プレイ時間"));
    BindText(ui, "field.label.zenny", resolve_ui("ui.field.zenny", "Zenny", "ゼニー"));
    BindText(ui, "field.label.camp", resolve_ui("ui.field.camp", "Camp Menu", "キャンプ"));
    BindText(ui, "field.label.settings", resolve_ui("ui.field.settings", "Settings", "設定"));
    BindBool(ui, "battle.ready", false);
    BindBool(ui, "field.ready", false);
    BindInt(ui, "battle.dragon_genes.size", 0);
    BindInt(ui, "battle.quick_items.size", 0);
    BindInt(ui, "mod_widgets.size", 0);
}

void BindAuxiliaryScreens(const auto& ui, u32 effective_mask, const UiRmlBridge& bridge, u32 viewport_w, u32 viewport_h,
                          DisplayPageBuffer* frontend) {
    if ((effective_mask & kBitTitle) != 0u) {
        HookSystem::SetScreenReplacementReady(UiScreenId::Title, false);
        BindTitle(ui, bridge);
        if (frontend)
            BindSystemSprites(ui, *frontend);
        else
            BindInt(ui, "system_sprites.size", 0);
    }

    if ((effective_mask & kBitSaveBrowser) != 0u) {
        HookSystem::SetScreenReplacementReady(UiScreenId::SaveBrowser, false);
        BindSaveBrowser(ui, bridge);
    }

    // settings_and_mods is owned by the host's UiSettingsController; only keep viewport resolution synced.
    if ((effective_mask & kBitSettings) != 0u) {
        HookSystem::SetScreenReplacementReady(UiScreenId::Settings, false);
        BindText(ui, "settings.resolution", std::format("{}x{}", viewport_w, viewport_h));
    }
}

::core::usize BindWidgets(const auto& ui, const ::sim::ModGuiTree& tree) {
    std::vector<::core::u64> pending;
    pending.reserve(tree.NodeCount());
    for (const auto anchor : {::sim::ModGuiAnchor::Top, ::sim::ModGuiAnchor::Left, ::sim::ModGuiAnchor::Center,
                              ::sim::ModGuiAnchor::Right, ::sim::ModGuiAnchor::Screen}) {
        if (const auto* root = tree.Find(::sim::ModGuiTree::RootId(anchor))) {
            pending.insert(pending.end(), root->children.begin(), root->children.end());
        }
    }

    ::core::usize count = 0u;
    for (::core::usize i = 0u; i < pending.size(); ++i) {
        const auto* node = tree.Find(pending[i]);
        if (node == nullptr || !node->visible) continue;
        pending.insert(pending.end(), node->children.begin(), node->children.end());
        const bool is_interactive_or_bar = node->type == ::sim::ModGuiNodeType::Button ||
                                           node->type == ::sim::ModGuiNodeType::ProgressBar ||
                                           node->type == ::sim::ModGuiNodeType::Slider;
        if (!is_interactive_or_bar && node->caption.empty()) continue;
        const Str prefix = std::format("mod_widgets[{}].", count++);
        BindText(ui, prefix + "id", std::format("{}", node->id));
        BindText(ui, prefix + "owner_mod", node->owner_mod);
        BindInt(ui, prefix + "generation", static_cast<i64>(node->reload_generation));
        BindText(ui, prefix + "caption", node->caption);
        BindText(ui, prefix + "tooltip", node->tooltip);
        BindBool(ui, prefix + "enabled", node->enabled);
        BindBool(ui, prefix + "is_button", node->type == ::sim::ModGuiNodeType::Button);
        BindBool(ui, prefix + "is_progress",
                 node->type == ::sim::ModGuiNodeType::ProgressBar || node->type == ::sim::ModGuiNodeType::Slider);
        BindBool(ui, prefix + "is_label", !is_interactive_or_bar);
        const f64 span = node->max_value - node->min_value;
        const i64 pct =
            span > 0.0 ? std::clamp<i64>(static_cast<i64>(((node->value - node->min_value) * 100.0) / span), 0, 100)
                       : 0;
        BindInt(ui, prefix + "percent", pct);
    }

    return count;
}

} // namespace

u32 UiRmlBridge::SyncFrameVisibility(const sdk::HostServiceTable* services, OverlayFrame frame) {
    const auto& [world, page] = frame;
    const u32 prev_mask = m_last_mask;
    const u32 mask = SyncReplacedScreensMask(services);
    HookSystem::SetScreenReplacementReady(UiScreenId::CampMenu, false);
    HookSystem::SetScreenReplacementReady(UiScreenId::BattleHud, false);
    if (m_vanilla || !sdk::SupportsUI(services)) {
        // The host can keep drawing documents when only the game overlay is disabled.
        if (!m_last_active_screen.empty() &&
            sdk::HostServices{services}.UI().HideScreen(Str{m_last_active_screen}.c_str()))
            m_last_active_screen = {};
        m_dialogue_art = DialogueArt::None;
        m_dialogue_pens = {};
        HookSystem::SetScreenReplacementReady(UiScreenId::Dialogue, false);
        m_visibility_synced = false;
        return 0u;
    }

    const sdk::HostServices host_svc{services};
    const auto ui = host_svc.UI();

    StrView active_screen = SelectOverlayForViewport(host_svc, world, m_viewport_w, m_viewport_h);
    BindAuxiliaryHUD(ui, *this, active_screen, world);
    const bool in_dialogue = active_screen == "dialogue_overlay";
    const bool dialogue_ready = BindDialogue(host_svc, in_dialogue, page);
    if (in_dialogue && !dialogue_ready) active_screen = {};
    HookSystem::SetScreenReplacementReady(UiScreenId::Dialogue, dialogue_ready);
    const bool screen_changed = !m_visibility_synced || active_screen != m_last_active_screen;
    if (screen_changed) {
        m_auxiliary_art_ready = false;
        if ((ScreenBitForId(active_screen) & (kBitCampMenu | kBitShop | kBitSaveBrowser)) != 0u)
            m_latin = ReadLatinSheet(host_svc.VFS());
    }
    if (screen_changed || (mask & kBridgeManagedMask) != (prev_mask & kBridgeManagedMask)) {
        SyncOverlayScreenVisibility(ui, active_screen, m_last_active_screen, m_mod_widgets_visible);
        m_last_active_screen = active_screen;
        m_visibility_synced = true;
    }

    return mask | (screen_changed ? ScreenBitForId(active_screen) : 0u);
}

void UiRmlBridge::ProjectAuxiliaryInk(const sdk::HostServiceTable* services, DisplayPageBuffer* page,
                                      u32 effective_mask) {
    const u32 bit = effective_mask & ScreenBitForId(m_last_active_screen);
    const auto model = AuxiliaryModel(m_last_active_screen);
    if (!bit || model.empty()) {
        m_auxiliary_art_ready = false;
        return;
    }
    if (!page || !AuxiliaryGrid(m_viewport_w, m_viewport_h) || !engine_supports_replaced_ui_screens(services)) return;
    const sdk::HostServices host{services};
    const bool fishing = model == "fishing";
    if (!SelectAuxiliaryInk(*page, fishing)) {
        page->ClearUIProjection();
        return;
    }
    m_auxiliary_art_ready =
        host.VFS().Available() && (m_auxiliary_art_ready || HasAuxiliaryArt(host.VFS(), fishing, m_latin));
    if (m_auxiliary_art_ready)
        BindAuxiliaryInk({host.UI(), m_latin}, *page, model, bit);
    else
        page->ClearUIProjection();
}

void UiRmlBridge::PushFrameBindings(const sdk::HostServiceTable* services, const WorldState& world, f64 play_seconds,
                                    const Str& status_banner, const UiActionRouterState* /*router_state*/,
                                    DisplayPageBuffer* page) {
    if (page) page->ClearUIProjection();
    const u32 effective_mask = SyncFrameVisibility(services, {world, page});
    ProjectAuxiliaryInk(services, page, effective_mask);
    if (effective_mask == 0u) return;

    const sdk::HostServices host_svc{services};
    const auto ui = host_svc.UI();
    const auto resolve_ui = [&](StrView key, StrView en, StrView ja) -> Str { return ResolveUiText(key, en, ja); };
    if (!m_seeded) {
        SeedInitialUiBindings(ui, resolve_ui);
        m_seeded = true;
    }

    const StrView active_screen = m_last_active_screen;
    const bool title_visible = active_screen == "title_screen" && (m_last_mask & kBitTitle) != 0u;
    BindAuxiliaryScreens(ui, effective_mask, *this, m_viewport_w, m_viewport_h, title_visible ? page : nullptr);
    BindGameplay(host_svc, world, effective_mask, play_seconds, status_banner, page);
}

void UiRmlBridge::PushModWidgets(const sdk::HostServiceTable* services, const ::sim::ModGuiTree& tree) {
    if (!sdk::SupportsUI(services)) return;
    const sdk::HostServices host_svc{services};
    const auto ui = host_svc.UI();

    if (m_vanilla) {
        if (m_mod_widgets_visible) {
            BindInt(ui, "mod_widgets.size", 0);
            (void)ui.HideScreen("mod_widgets");
            m_mod_widgets_visible = false;
        }
        return;
    }

    const auto count = BindWidgets(ui, tree);
    BindInt(ui, "mod_widgets.size", static_cast<i64>(count));
    if (count > 0u) {
        if (!m_mod_widgets_visible || (m_last_mask & kBitModWidgets) == 0u) {
            (void)ui.ShowScreen("mod_widgets");
            m_mod_widgets_visible = true;
        }
    } else if (m_mod_widgets_visible || (m_last_mask & kBitModWidgets) != 0u) {
        (void)ui.HideScreen("mod_widgets");
        m_mod_widgets_visible = false;
    }
}

} // namespace bof3::bridge
