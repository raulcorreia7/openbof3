#include <bof3/render/ui/window_chrome.hpp>

#include <array>

namespace bof3::ui {
namespace {

constexpr f32 kDefaultFillAlpha = 0.86f;

constexpr std::array<cstr, kWindowPaletteCount> kPaletteNames = {"Stone", "Blue", "Green", "Amber"};
constexpr std::array<cstr, kWindowBackdropCount> kBackdropNames = {"Tapestry 1", "Tapestry 2", "Tapestry 3",
                                                                   "Tapestry 4"};

constexpr std::array<SkinPalette, kWindowSkinCount> kSkinPalettes = {{
    // Classic 0..3: Stone, Blue, Green, Amber
    {{0.08f, 0.09f, 0.11f, kDefaultFillAlpha},
     {0.78f, 0.78f, 0.78f, 0.96f},
     {0.42f, 0.44f, 0.48f, 0.94f},
     {0.96f, 0.96f, 0.98f, 0.85f},
     {0.03f, 0.03f, 0.05f, 0.92f},
     {0.95f, 0.96f, 0.99f, 1.0f},
     {1.0f, 0.92f, 0.54f, 1.0f},
     {0.06f, 0.06f, 0.08f, 1.0f}},
    {{0.06f, 0.09f, 0.22f, kDefaultFillAlpha},
     {0.74f, 0.80f, 0.96f, 0.96f},
     {0.34f, 0.44f, 0.68f, 0.94f},
     {0.88f, 0.94f, 1.0f, 0.85f},
     {0.02f, 0.04f, 0.10f, 0.92f},
     {0.95f, 0.97f, 1.0f, 1.0f},
     {1.0f, 0.90f, 0.48f, 1.0f},
     {0.04f, 0.06f, 0.14f, 1.0f}},
    {{0.05f, 0.14f, 0.09f, kDefaultFillAlpha},
     {0.72f, 0.92f, 0.78f, 0.96f},
     {0.30f, 0.56f, 0.38f, 0.94f},
     {0.86f, 1.0f, 0.88f, 0.85f},
     {0.02f, 0.06f, 0.04f, 0.92f},
     {0.94f, 0.99f, 0.95f, 1.0f},
     {0.98f, 0.93f, 0.52f, 1.0f},
     {0.04f, 0.09f, 0.06f, 1.0f}},
    {{0.16f, 0.09f, 0.05f, kDefaultFillAlpha},
     {0.94f, 0.80f, 0.58f, 0.96f},
     {0.62f, 0.44f, 0.24f, 0.94f},
     {1.0f, 0.92f, 0.74f, 0.85f},
     {0.08f, 0.04f, 0.02f, 0.92f},
     {1.0f, 0.97f, 0.91f, 1.0f},
     {1.0f, 0.85f, 0.35f, 1.0f},
     {0.10f, 0.06f, 0.04f, 1.0f}},
    // Ornate 4..7: gilded parchment border variants over Stone, Blue, Green, Amber
    {{0.11f, 0.11f, 0.13f, 0.92f},
     {0.89f, 0.80f, 0.58f, 0.98f},
     {0.52f, 0.42f, 0.24f, 0.96f},
     {1.0f, 0.94f, 0.78f, 0.90f},
     {0.05f, 0.04f, 0.03f, 0.94f},
     {0.98f, 0.96f, 0.92f, 1.0f},
     {1.0f, 0.88f, 0.42f, 1.0f},
     {0.09f, 0.08f, 0.07f, 1.0f}},
    {{0.07f, 0.10f, 0.24f, 0.92f},
     {0.88f, 0.80f, 0.58f, 0.98f},
     {0.48f, 0.40f, 0.24f, 0.96f},
     {1.0f, 0.93f, 0.72f, 0.90f},
     {0.03f, 0.04f, 0.11f, 0.94f},
     {0.96f, 0.97f, 1.0f, 1.0f},
     {1.0f, 0.90f, 0.44f, 1.0f},
     {0.05f, 0.06f, 0.12f, 1.0f}},
    {{0.06f, 0.16f, 0.10f, 0.92f},
     {0.88f, 0.80f, 0.56f, 0.98f},
     {0.46f, 0.40f, 0.22f, 0.96f},
     {0.98f, 0.94f, 0.74f, 0.90f},
     {0.03f, 0.07f, 0.04f, 0.94f},
     {0.96f, 0.99f, 0.94f, 1.0f},
     {1.0f, 0.90f, 0.42f, 1.0f},
     {0.05f, 0.08f, 0.06f, 1.0f}},
    {{0.19f, 0.10f, 0.06f, 0.92f},
     {0.95f, 0.82f, 0.54f, 0.98f},
     {0.58f, 0.40f, 0.20f, 0.96f},
     {1.0f, 0.94f, 0.74f, 0.90f},
     {0.09f, 0.04f, 0.02f, 0.94f},
     {1.0f, 0.97f, 0.90f, 1.0f},
     {1.0f, 0.86f, 0.34f, 1.0f},
     {0.11f, 0.06f, 0.04f, 1.0f}},
}};

} // namespace

void ChromeDrawBuffer::Clear() noexcept {
    quads.clear();
    labels.clear();
    sprites.clear();
    label_storage.clear();
}

void ChromeDrawBuffer::PushQuad(ChromeRect rect, openbof::ColorRGBA color, u32 layer) {
    if (rect.w <= 0.0f || rect.h <= 0.0f) return;
    quads.push_back({rect.x, rect.y, rect.w, rect.h, color, layer});
}

void ChromeDrawBuffer::PushLabel(f32 x, f32 y, f32 height, StrView text, openbof::ColorRGBA color, u32 layer) {
    if (text.empty() || height <= 0.0f) return;
    label_storage.emplace_back(text);
    labels.push_back({x, y, height, label_storage.back().c_str(), color, layer});
}

void ChromeDrawBuffer::PushSprite(const openbof::SpriteDraw& sprite) {
    sprites.push_back(sprite);
}

WindowSkin SkinFromIndex(u8 skin_index, u8 backdrop) noexcept {
    const u8 wrapped = static_cast<u8>(skin_index % kWindowSkinCount);
    const u8 palette = static_cast<u8>(wrapped % kWindowPaletteCount);
    const WindowFrameMode mode = wrapped >= kWindowPaletteCount ? WindowFrameMode::Ornate : WindowFrameMode::Classic;
    return {palette, mode, static_cast<u8>(backdrop % kWindowBackdropCount)};
}

SkinPalette LookupSkinPalette(WindowSkin skin) noexcept {
    return kSkinPalettes[skin.Index()];
}

cstr WindowPaletteName(u8 palette) noexcept {
    return kPaletteNames[palette % kWindowPaletteCount];
}

cstr WindowFrameModeName(WindowFrameMode mode) noexcept {
    return mode == WindowFrameMode::Ornate ? "Ornate" : "Classic";
}

cstr WindowBackdropName(u8 backdrop) noexcept {
    return kBackdropNames[backdrop % kWindowBackdropCount];
}

} // namespace bof3::ui
