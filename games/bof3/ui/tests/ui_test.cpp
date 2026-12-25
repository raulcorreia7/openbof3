#include <bof3/ui/bitmap_font.hpp>
#include <bof3/ui/portrait_atlas.hpp>
#include <bof3/ui/view_model_snapshot.hpp>
#include <bof3/ui/window_chrome.hpp>
#include <engine/core/io/vfs.hpp>
#include <engine/core/platform/directory_mount.hpp>
#include <engine/core/platform/iso_mount.hpp>

#include <array>
#include <cstdlib>
#include <doctest/doctest.h>
#include <filesystem>
#include <utility>
#include <vector>

using namespace bof3;
using namespace bof3::ui;
using namespace core;

namespace {

sim::RenderImage MakeSolidImage(u32 w, u32 h, u8 r, u8 g, u8 b, u8 a = 255u) {
    sim::RenderImage img{};
    img.width = w;
    img.height = h;
    img.rgba.resize(usize{w} * h * 4u);
    for (usize i = 0u; i < usize{w} * h; ++i) {
        img.rgba[i * 4u + 0u] = byte{r};
        img.rgba[i * 4u + 1u] = byte{g};
        img.rgba[i * 4u + 2u] = byte{b};
        img.rgba[i * 4u + 3u] = byte{a};
    }
    return img;
}

std::vector<sim::RenderImage> MakeSyntheticUIArt() {
    std::vector<sim::RenderImage> art(std::to_underlying(UIArt::Count));
    for (u32 i = 0u; i < 4u; ++i) {
        art[std::to_underlying(UIArt::FrameCorners) + i] = MakeSolidImage(16u, 16u, 220u, 190u, 120u);
        art[std::to_underlying(UIArt::FrameEdges) + i] = MakeSolidImage(8u, 8u, 200u, 170u, 100u);
        art[std::to_underlying(UIArt::MenuBackdrop) + i] = MakeSolidImage(64u, 240u, 40u, 50u, 90u);
    }
    art[std::to_underlying(UIArt::Window)] = MakeSolidImage(80u, 16u, 32u, 48u, 96u);
    art[std::to_underlying(UIArt::Cursor)] = MakeSolidImage(24u, 12u, 255u, 255u, 255u);
    for (u32 i = 0u; i < kPortraitActorCount; ++i) {
        art[std::to_underlying(UIArt::Portraits) + i] =
            MakeSolidImage(kPortraitWidthPx, kPortraitHeightPx, static_cast<u8>(80u + i * 20u), 140u, 200u);
    }

    // Build synthetic 248x72 Latin atlas where 'i' has 2px opaque width and 'W' has 7px opaque width.
    sim::RenderImage latin{};
    latin.width = kFontAtlasColumns * kFontCellWidthPx;
    latin.height = kFontAtlasRows * kFontCellHeightPx * 2u;
    latin.rgba.resize(usize{latin.width} * latin.height * 4u, byte{0u});
    const auto fill_cell = [&](u32 cell, u32 left, u32 width) {
        const u32 ox = (cell % kFontAtlasColumns) * kFontCellWidthPx;
        const u32 oy = (cell / kFontAtlasColumns) * kFontCellHeightPx;
        for (u32 y = 1u; y < kFontCellHeightPx - 1u; ++y) {
            for (u32 x = left; x < left + width && x < kFontCellWidthPx; ++x) {
                const usize off = (usize{oy + y} * latin.width + (ox + x)) * 4u;
                latin.rgba[off + 0u] = byte{255u};
                latin.rgba[off + 1u] = byte{255u};
                latin.rgba[off + 2u] = byte{255u};
                latin.rgba[off + 3u] = byte{255u};
            }
        }
    };
    for (u32 cell = 0u; cell < kFontAtlasColumns * kFontAtlasRows; ++cell) {
        fill_cell(cell, 1u, 5u);
    }
    // 'i' is cell 49 + 8 = 57, 'W' is cell 17 + 22 = 39.
    fill_cell(57u, 3u, 0u);
    for (u32 y = 1u; y < kFontCellHeightPx - 1u; ++y) {
        const u32 ox = (57u % kFontAtlasColumns) * kFontCellWidthPx;
        const u32 oy = (57u / kFontAtlasColumns) * kFontCellHeightPx;
        for (u32 x = 0u; x < kFontCellWidthPx; ++x) {
            const usize off = (usize{oy + y} * latin.width + (ox + x)) * 4u;
            latin.rgba[off + 3u] = byte{static_cast<u8>(x >= 3u && x <= 4u ? 255u : 0u)};
        }
    }
    fill_cell(39u, 0u, 7u);
    art[std::to_underlying(UIArt::Latin)] = std::move(latin);
    return art;
}

class CountingSink final : public UIModelSink {
public:
    usize bool_binds = 0u;
    usize int_binds = 0u;
    usize text_binds = 0u;
    bool last_rml = false;

    void BindBool(StrView key, bool value) noexcept override {
        ++bool_binds;
        if (key == "ui.backend_rml") last_rml = value;
    }
    void BindInt(StrView, i64) noexcept override { ++int_binds; }
    void BindText(StrView, StrView) noexcept override { ++text_binds; }
};

} // namespace

TEST_CASE("bof3_ui binds UIArt NineSliceTextures and emits textured chrome windows") {
    const auto art = MakeSyntheticUIArt();
    sim::RenderFrameOutput frame{};
    const WindowSkin skin = SkinFromIndex(5u, 1u);
    const NineSliceTextures tex = BindUIArtNineSlice(frame, art, skin);
    CHECK(tex.HasAllSlices());
    CHECK(tex.HasCursor());
    CHECK(tex.window_swatch != 0u);
    CHECK(tex.backdrop != 0u);

    ChromeDrawBuffer chrome{};
    const ViewportCanvas canvas = MakeViewportCanvas(4.0f / 3.0f);
    DrawChromeBackdrop(chrome, skin, 4.0f / 3.0f, tex);
    DrawChromeWindow(chrome, skin, canvas, {24.0f, 20.0f, 200.0f, 96.0f}, tex);

    // 1 backdrop + 1 swatch + 4 corners + 4 edges = 10 textured sprites.
    CHECK(chrome.sprites.size() == 10u);

    sim::RenderFrameOutput retail_frame{};
    DrawRetailWindow(retail_frame, art, skin, canvas, {24.0f, 20.0f, 160.0f, 80.0f});
    CHECK(retail_frame.triangles.size() >= 16u);
}

TEST_CASE("bof3_ui animates hand and page cursors from UIArt without ASCII fallbacks") {
    const auto art = MakeSyntheticUIArt();
    sim::RenderFrameOutput frame{};
    const NineSliceTextures tex = BindUIArtNineSlice(frame, art, SkinFromIndex(0u, 0u));
    const ViewportCanvas canvas = MakeViewportCanvas(4.0f / 3.0f);

    ChromeDrawBuffer buf0{};
    ChromeDrawBuffer buf6{};
    DrawHandCursor(buf0, canvas, 40.0f, 80.0f, 12.0f, 0u, tex);
    DrawHandCursor(buf6, canvas, 40.0f, 80.0f, 12.0f, 6u, tex);
    REQUIRE(buf0.sprites.size() == 1u);
    REQUIRE(buf6.sprites.size() == 1u);
    CHECK(buf0.labels.empty());
    CHECK(buf6.labels.empty());
    CHECK(buf6.sprites[0].position.x != doctest::Approx(buf0.sprites[0].position.x));

    ChromeDrawBuffer page0{};
    ChromeDrawBuffer page4{};
    DrawPageCursor(page0, canvas, 280.0f, 210.0f, 10.0f, 0u, tex);
    DrawPageCursor(page4, canvas, 280.0f, 210.0f, 10.0f, 4u, tex);
    REQUIRE(page0.sprites.size() == 1u);
    REQUIRE(page4.sprites.size() == 1u);
    CHECK(page0.labels.empty());
    CHECK(page4.sprites[0].position.y != doctest::Approx(page0.sprites[0].position.y));
}

TEST_CASE("bof3_ui proportional bitmap font measures kerning and emits textured glyphs") {
    const auto art = MakeSyntheticUIArt();
    const BitmapFontMetrics metrics = BuildFontMetrics(art[std::to_underlying(UIArt::Latin)]);
    CHECK(metrics.calibrated_from_atlas);

    const f32 w_narrow = MeasureProportionalTextPx(metrics, "iii", 12.0f);
    const f32 w_wide = MeasureProportionalTextPx(metrics, "WWW", 12.0f);
    CHECK(w_narrow < w_wide);

    const f32 w_kerned = MeasureProportionalTextPx(metrics, "AV", 12.0f);
    const f32 w_unkerned =
        MeasureProportionalTextPx(metrics, "A", 12.0f) + MeasureProportionalTextPx(metrics, "V", 12.0f);
    CHECK(w_kerned < w_unkerned);

    sim::RenderFrameOutput frame{};
    const u32 emitted =
        DrawProportionalText(frame, art, metrics, 0.1f, 0.2f, 0.05f, "Ryu Lv1", Vec4{1.0f}, 20u, 640u, 480u);
    CHECK(emitted == 6u); // space is not emitted as a quad
    CHECK(frame.triangles.size() == 12u);
}

TEST_CASE("bof3_ui decodes 4bpp portrait cells and drives facial expressions") {
    const auto art = MakeSyntheticUIArt();
    const ViewportCanvas canvas = MakeViewportCanvas(4.0f / 3.0f);

    // Decode a synthetic 4bpp cell (slot 0) with non-zero CLUT entry 1.
    std::array<u16, 16> clut{};
    clut[1] = 0x7FFF; // white BGR555
    std::vector<byte> page(usize{kPortraitSheetColumns * kPortraitWidthPx / 2u} * kPortraitHeightPx, byte{0x11u});
    const sim::RenderImage decoded =
        DecodePortraitCell4bpp(page, kPortraitSheetColumns * kPortraitWidthPx / 2u, clut, 0u);
    CHECK(decoded.width == kPortraitWidthPx);
    CHECK(decoded.height == kPortraitHeightPx);
    CHECK(std::to_integer<u8>(decoded.rgba[3u]) == 255u);

    sim::RenderFrameOutput frame{};
    const PortraitExpressionState expr{
        .actor = PortraitActor::Ryu,
        .mood = FacialMood::Angry,
        .viseme = Viseme::OpenA,
        .blinking = true,
    };
    CHECK(DrawDialoguePortrait(frame, art, canvas, expr, 20.0f, 150.0f, 48.0f, 2u, 15u));
    CHECK(frame.triangles.size() == 2u);
    CHECK(frame.quads.size() == 2u); // eyelid + mouth overlays
}

TEST_CASE("bof3_ui ZeroAllocUIViewModel supports --ui-backend retail|rml with zero steady-state allocs") {
    CHECK(ParseUIBackendKind("retail") == UIBackendKind::Retail);
    CHECK(ParseUIBackendKind("rml") == UIBackendKind::Rml);
    CHECK_FALSE(ParseUIBackendKind("invalid").has_value());

    ZeroAllocUIViewModel vm{};
    vm.SetBackend(UIBackendKind::Retail);
    vm.SetField("area024", "00:12:34", 500);
    vm.SetPartyMember(0u, "Ryu", 0u, 5u, 72, 80, 14, 20, true);
    vm.SetDialogue("Rei", "Let's move!", 2u, FacialMood::Determined, Viseme::OpenA, true, true);

    CountingSink sink{};
    const usize first_sync = vm.SyncToSink(sink);
    CHECK(first_sync > 0u);
    CHECK_FALSE(vm.IsDirty());
    CHECK_FALSE(sink.last_rml);

    vm.SetBackend(UIBackendKind::Rml);
    CHECK(vm.SyncToSink(sink) == 2u);
    CHECK(sink.last_rml);
}

TEST_CASE("bof3_ui real-disc VFS opens FIRST.EMI from BOF3_DISC or BOF3_DISC_DIR") {
    const auto check_mount = [](const std::shared_ptr<const io::Mount>& mount) {
        io::Vfs vfs{};
        vfs.Add(mount);
        auto src = vfs.Open("BIN/ETC/FIRST.EMI");
        if (!src) src = vfs.Open("bin/etc/first.emi");
        REQUIRE(src.has_value());
        CHECK((*src)->size() > 0u);
    };

    if (const char* disc_dir = std::getenv("BOF3_DISC_DIR"); disc_dir != nullptr && disc_dir[0] != '\0') {
        if (std::filesystem::exists(disc_dir)) {
            auto m = platform::MakeDirectoryMount(disc_dir);
            REQUIRE(m.has_value());
            check_mount(*m);
        }
    }
    if (const char* disc_cue = std::getenv("BOF3_DISC"); disc_cue != nullptr && disc_cue[0] != '\0') {
        if (std::filesystem::exists(disc_cue)) {
            auto m = std::filesystem::is_directory(disc_cue) ? platform::MakeDirectoryMount(disc_cue)
                                                             : platform::MakeIsoMount(disc_cue);
            REQUIRE(m.has_value());
            check_mount(*m);
        }
    }
}
