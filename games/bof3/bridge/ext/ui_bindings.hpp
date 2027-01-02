#pragma once

#include "games/bof3/bridge/ext/hook_bridge.hpp"
#include "games/bof3/bridge/ext/ui_rml_bridge.hpp"
#include "games/bof3/bridge/scene/scene_hooks.hpp"

// Generated overlay symbols include the original overlay path. Use the platform
// C prefix so the public declarations can retain ordinary source identifiers.
#define BOF3_UI_STRINGIFY_IMPL(name) #name
#define BOF3_UI_STRINGIFY(name) BOF3_UI_STRINGIFY_IMPL(name)
#define BOF3_UI_SYMBOL(name) __asm__(BOF3_UI_STRINGIFY(__USER_LABEL_PREFIX__) name)

namespace bof3::bridge::bindings {

// Native scissor maxima are inclusive. Document image edges are exclusive.
[[nodiscard]] inline bool InsideUiClip(const RecordedPrim& prim, const RecordedVertex& a, const RecordedVertex& b) {
    return a.x >= prim.clip_x0 && a.y >= prim.clip_y0 && b.x <= prim.clip_x1 + 1 && b.y <= prim.clip_y1 + 1;
}

constexpr u32 kBitFieldHud = 1u << static_cast<u32>(UiScreenId::FieldHud);
constexpr u32 kBitBattleHud = 1u << static_cast<u32>(UiScreenId::BattleHud);
constexpr u32 kBitCampMenu = 1u << static_cast<u32>(UiScreenId::CampMenu);
constexpr u32 kBitDialogue = 1u << static_cast<u32>(UiScreenId::Dialogue);
constexpr u32 kBitShop = 1u << static_cast<u32>(UiScreenId::Shop);
constexpr u32 kBitTitle = 1u << static_cast<u32>(UiScreenId::Title);
constexpr u32 kBitSettings = 1u << static_cast<u32>(UiScreenId::Settings);
constexpr u32 kBitWorldMap = 1u << static_cast<u32>(UiScreenId::WorldMap);
constexpr u32 kBitFishing = 1u << static_cast<u32>(UiScreenId::Fishing);
constexpr u32 kBitFairyVillage = 1u << static_cast<u32>(UiScreenId::FairyVillage);
constexpr u32 kBitSaveBrowser = 1u << static_cast<u32>(UiScreenId::SaveBrowser);
constexpr u32 kBitModWidgets = 1u << static_cast<u32>(UiScreenId::ModWidgets);

using UiFiles = decltype(sdk::HostServices{}.VFS());

[[nodiscard]] inline bool HasAtlas(const UiFiles& files, const char* direct, const char* cooked) {
    for (const char* path : {direct, cooked}) {
        sdk::FileStat info{};
        if (files.StatFile(path, &info) && info.exists) return !info.is_directory && info.size != 0;
    }
    return false;
}

[[nodiscard]] Str DecodeBof3Name(const ::core::u8* bytes, ::core::usize max_len);
[[nodiscard]] bool HasUiImage(const UiFiles& vfs, const char* direct, const char* cooked, u32 width, u32 height);
[[nodiscard]] bool CampVisible(const WorldState& world) noexcept;
[[nodiscard]] bool ShopVisible() noexcept;

enum class PixelGrid : u8 { Unsupported, Native, CenteredWide };

constexpr u32 kUiStageHeight = 240u;
constexpr i32 kStageWidth = 320;
constexpr i32 kStageHeight = static_cast<i32>(kUiStageHeight);
constexpr i32 kQuadCorners = 4;
constexpr i32 kLastCorner = kQuadCorners - 1;
constexpr i32 kTextureExtent = 256;
constexpr i32 kNeutralTint = 128;
constexpr i32 kDimTint = kNeutralTint / 2;
constexpr i32 kPixelCell = 8;
constexpr i32 kLetterHeight = 12;
constexpr i32 kLetterTop = 72;
constexpr i32 kLetterBottom = 108;
constexpr i32 kLatinWidth = 248;
constexpr i32 kPackedLatinHeight = 96;
constexpr i32 kLatinStrip = 64;
constexpr StrView kLatinAtlas = "game://ui/latin.png";

[[nodiscard]] LatinSheet ReadLatinSheet(const UiFiles& files);
[[nodiscard]] constexpr i32 LatinRow(LatinSheet sheet, i32 v, bool muted = false) noexcept {
    if (sheet == LatinSheet::Page) return muted ? v - kLatinStrip : v;
    return v - kLetterTop + (muted ? kPackedLatinHeight / 2 : 0);
}
constexpr i32 kHandWidth = 24;
constexpr i32 kHandHeight = 12;
constexpr i32 kHandU = 204;
constexpr i32 kHandV = 156;
constexpr ::core::u16 kFontPage = 15;
constexpr ::core::u16 kTextPage = 47;
constexpr ::core::u16 kWindowPage = 30;
constexpr ::core::u16 kNormalClut = 0x7800;
constexpr ::core::u16 kAccentClut = 0x7802;
constexpr ::core::u16 kMutedClut = 0x7807;
constexpr ::core::u16 kFrameClut = 0x784b;
// BattleStatus packs each original text palette above its gauge strip.
constexpr i32 kStatusPalettes = kMutedClut - kNormalClut + 1;
constexpr i32 kStatusRows = 80;
constexpr i32 kStatusBand = kStatusRows + kPixelCell;
constexpr i32 kStatusHeight = kStatusPalettes * kStatusBand + kPixelCell;

// Classify the game viewport after fitting, independently of window size and screen readiness.
[[nodiscard]] constexpr PixelGrid ClassifyPixelGrid(u32 width, u32 height) noexcept {
    if (height < kUiStageHeight) return PixelGrid::Unsupported;
    // The host fits the stage before Rml layout. A 320x240 layer shares the
    // native viewport centre and height even when the pixel scale is fractional.
    const auto stage = (static_cast<::core::u64>(height) * 4u + 1u) / 3u;
    if (width == stage) return PixelGrid::Native;
    return width > stage ? PixelGrid::CenteredWide : PixelGrid::Unsupported;
}

[[nodiscard]] constexpr bool SupportsPixelGrid(u32 width, u32 height, bool allow_wide) noexcept {
    const auto grid = ClassifyPixelGrid(width, height);
    return grid == PixelGrid::Native || (allow_wide && grid == PixelGrid::CenteredWide);
}

// A rejected binding makes the whole replacement unsafe, even if later writes succeed.
using UiService = decltype(sdk::HostServices{}.UI());
struct ScreenBindings {
    UiService service;
    LatinSheet latin = LatinSheet::Missing;
    mutable bool accepted = true;
};

inline void BindValue(const UiService& ui, const char* key, const sdk::UIValue& value) noexcept {
    (void)ui.SetValue(key, value);
}

inline void BindValue(const ScreenBindings& bindings, const char* key, const sdk::UIValue& value) noexcept {
    if (!bindings.service.SetValue(key, value)) bindings.accepted = false;
}

template <class UiT> void BindText(const UiT& ui, const char* key, const char* value) noexcept {
    sdk::UIValue v{};
    v.kind = sdk::kUIText;
    v.text = value != nullptr ? value : "";
    BindValue(ui, key, v);
}

template <class UiT> void BindText(const UiT& ui, const char* key, const Str& value) noexcept {
    BindText(ui, key, value.c_str());
}

template <class UiT> void BindText(const UiT& ui, const Str& key, const Str& value) noexcept {
    BindText(ui, key.c_str(), value);
}

template <class UiT> void BindInt(const UiT& ui, const char* key, i64 value) noexcept {
    sdk::UIValue v{};
    v.kind = sdk::kUIInt;
    v.integer = value;
    BindValue(ui, key, v);
}

template <class UiT> void BindInt(const UiT& ui, const Str& key, i64 value) noexcept {
    BindInt(ui, key.c_str(), value);
}

template <class UiT> void BindBool(const UiT& ui, const char* key, bool value) noexcept {
    sdk::UIValue v{};
    v.kind = sdk::kUIBool;
    v.flag = value;
    BindValue(ui, key, v);
}

template <class UiT> void BindBool(const UiT& ui, const Str& key, bool value) noexcept {
    BindBool(ui, key.c_str(), value);
}

} // namespace bof3::bridge::bindings
