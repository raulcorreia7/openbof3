#include <bof3/extras/hud_overlays.hpp>
#include <bof3/render/ui/bitmap_font.hpp>
#include <bof3/render/ui/portrait_atlas.hpp>
#include <bof3/render/ui/retail_ui_presenter.hpp>
#include <bof3/render/ui/view_model_snapshot.hpp>
#include <bof3/render/ui/widgets_render.hpp>
#include <bof3/render/ui/window_chrome.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/iso/mount.hpp>

#include "../scene/qol_actions.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <doctest/doctest.h>
#include <filesystem>
#include <format>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#if defined(__linux__)
  #include <dlfcn.h>
#endif

using namespace bof3;
using namespace bof3::ui;
using namespace ::core;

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
    for (u32 i = 0u; i < RetailUiPresenter::kCommandIconCount; ++i) {
        art[std::to_underlying(UIArt::Commands) + i] =
            MakeSolidImage(24u, 24u, static_cast<u8>(120u + i * 8u), 180u, 220u);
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
    bool last_document = false;

    void BindBool(StrView key, bool value) noexcept override {
        ++bool_binds;
        if (key == "ui.backend_document") last_document = value;
    }
    void BindInt(StrView, i64) noexcept override { ++int_binds; }
    void BindText(StrView, StrView) noexcept override { ++text_binds; }
};

} // namespace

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

TEST_CASE("bof3_ui ZeroAllocUIViewModel supports --ui-backend retail|document with zero steady-state allocs") {
    CHECK(ParseUIBackendKind("retail") == UIBackendKind::Retail);
    CHECK(ParseUIBackendKind("document") == UIBackendKind::Document);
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
    CHECK_FALSE(sink.last_document);

    vm.SetBackend(UIBackendKind::Document);
    CHECK(vm.SyncToSink(sink) == 2u);
    CHECK(sink.last_document);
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

namespace {

struct MockRenderHost {
    std::unordered_map<u64, UVec2> uploaded_textures{};
    std::vector<sdk::SpriteDraw> submitted_sprites{};
    std::vector<sdk::Quad2D> submitted_quads{};
    std::vector<Str> submitted_labels{};
    sdk::RenderServiceTable render_tbl{};
    sdk::HostServiceTable services{};

    static bool CbUploadTexture(void* host, const sdk::TextureUpload* tex) noexcept {
        if (host == nullptr || tex == nullptr || tex->id == 0u || tex->width == 0u || tex->height == 0u ||
            tex->rgba8 == nullptr) {
            return false;
        }
        auto* self = static_cast<MockRenderHost*>(host);
        self->uploaded_textures[tex->id] = {tex->width, tex->height};
        return true;
    }

    static bool CbDrawSprites(void* host, const sdk::SpriteDraw* sprites, usize count) noexcept {
        if (host == nullptr || (count > 0u && sprites == nullptr)) return false;
        auto* self = static_cast<MockRenderHost*>(host);
        for (usize i = 0u; i < count; ++i) {
            self->submitted_sprites.push_back(sprites[i]);
        }
        return true;
    }

    static bool CbDraw2D(void* host, const sdk::DrawList2D* list) noexcept {
        if (host == nullptr || list == nullptr) return false;
        auto* self = static_cast<MockRenderHost*>(host);
        for (usize i = 0u; i < list->quad_count; ++i) {
            self->submitted_quads.push_back(list->quads[i]);
        }
        return true;
    }

    static void* CbInstanceStorage(void*, usize, usize) noexcept { return nullptr; }
    static bool CbReadInput(void*, sdk::GameInput*) noexcept { return false; }

    MockRenderHost() {
        render_tbl.abi_version = sdk::kContractABIVersion;
        render_tbl.struct_size = static_cast<u32>(sizeof(sdk::RenderServiceTable));
        render_tbl.upload_texture = &CbUploadTexture;
        render_tbl.draw_sprites = &CbDrawSprites;

        services.abi_version = sdk::kContractABIVersion;
        services.struct_size = static_cast<u32>(sizeof(sdk::HostServiceTable));
        services.capability_flags =
            sdk::kServiceCapRender | sdk::kServiceCapDraw2D | sdk::kServiceCapInstanceStorage | sdk::kServiceCapInput;
        services.host = this;
        services.instance_storage = &CbInstanceStorage;
        services.read_input = &CbReadInput;
        services.draw_2d = &CbDraw2D;
        services.render = &render_tbl;
    }
};

} // namespace

TEST_CASE("bof3_ui RetailUiPresenter uploads UIArt textures and emits textured windows with zero untextured boxes") {
    const auto art = MakeSyntheticUIArt();
    MockRenderHost host{};
    RetailUiPresenter presenter{};

    REQUIRE(presenter.Upload(&host.services, art));
    CHECK(presenter.IsUploaded());
    CHECK(presenter.HasRetailChrome());
    CHECK(presenter.HasFontAtlas());
    CHECK(presenter.UploadedCount() >= 35u);
    CHECK(presenter.TextureId(UIArt::Window) != 0u);
    CHECK(presenter.TextureId(UIArt::Latin) != 0u);
    CHECK(presenter.TextureId(UIArt::Cursor) != 0u);
    CHECK(presenter.PortraitTextureId(PortraitActor::Ryu) != 0u);
    CHECK(presenter.CommandIconTextureId(0u) != 0u);

    UiDrawBatch batch{};
    const ViewportCanvas canvas = RetailUiPresenter::MakeCanvas(640u, 480u);
    const WindowSkin skin = SkinFromIndex(4u, 1u);

    presenter.DrawBackdrop(batch, skin, canvas);
    presenter.DrawWindow(batch, skin, canvas, {20.0f, 168.0f, 280.0f, 56.0f});
    const u32 glyphs = presenter.DrawText(batch, canvas, 70.0f, 174.0f, 11.0f, "Ryu 00:12:34");
    presenter.DrawHandCursor(batch, canvas, 24.0f, 174.0f, 10.0f, 6u);
    presenter.DrawPageCursor(batch, canvas, 284.0f, 210.0f, 10.0f, 4u);
    CHECK(presenter.DrawPortrait(batch, canvas, PortraitExpressionState{.actor = PortraitActor::Ryu}, 24.0f, 172.0f,
                                 48.0f, 0u));
    CHECK(presenter.DrawCommandIcon(batch, 0u, canvas, {148.0f, 100.0f, 24.0f, 24.0f}));

    CHECK(glyphs > 0u);
    CHECK(batch.quads.empty());  // Zero untextured gray rectangles for retail windows!
    CHECK(batch.labels.empty()); // All text emitted via uploaded Latin bitmap font!
    REQUIRE(!batch.sprites.empty());
    for (const auto& sp : batch.sprites) {
        CHECK(sp.texture_id != 0u);
        CHECK_FALSE(sp.world_space);
        CHECK(host.uploaded_textures.contains(sp.texture_id));
    }

    CHECK(batch.Submit(&host.services));
    CHECK(host.submitted_sprites.size() == batch.sprites.size());

    presenter.Unload(&host.services);
    CHECK_FALSE(presenter.IsUploaded());
    CHECK(presenter.TextureId(UIArt::Window) == 0u);
}

TEST_CASE("bof3_ui RetailUiPresenter uploads real retail PS1 disc UIArt when BOF3_DISC_DIR is present") {
#if defined(__linux__)
    const char* disc_src = std::getenv("BOF3_DISC_DIR");
    if (disc_src == nullptr || disc_src[0] == '\0' || !std::filesystem::exists(disc_src)) {
        disc_src = std::getenv("BOF3_DISC");
    }
    if (disc_src == nullptr || disc_src[0] == '\0' || !std::filesystem::exists(disc_src)) {
        return;
    }

    const std::array<std::filesystem::path, 4> candidates{
        std::filesystem::current_path() / "lib/bof3_importer.so",
        std::filesystem::current_path() / "../../../lib/bof3_importer.so",
        std::filesystem::current_path() / "games/bof3/importer/bof3_importer.so",
        std::filesystem::current_path() / "build/linux-dev/lib/bof3_importer.so",
    };
    void* lib = nullptr;
    for (const auto& p : candidates) {
        if (std::filesystem::exists(p)) {
            lib = dlopen(p.c_str(), RTLD_NOW | RTLD_LOCAL);
            if (lib != nullptr) break;
        }
    }
    if (lib == nullptr) return;

    using LoadArtFn = bool (*)(const char*, std::vector<sim::RenderImage>*, Str*);
    auto* load_art = reinterpret_cast<LoadArtFn>(dlsym(lib, "engine_load_art"));
    if (load_art != nullptr) {
        std::vector<sim::RenderImage> retail_art{};
        Str err{};
        REQUIRE(load_art(disc_src, &retail_art, &err));
        REQUIRE(retail_art.size() >= std::to_underlying(UIArt::Count));

        MockRenderHost host{};
        RetailUiPresenter presenter{};
        REQUIRE(presenter.Upload(&host.services, retail_art));
        CHECK(presenter.HasRetailChrome());
        CHECK(presenter.HasFontAtlas());
        CHECK(presenter.FontMetrics().calibrated_from_atlas);
        for (u32 i = 0u; i < kPortraitActorCount; ++i) {
            CHECK(presenter.PortraitTextureId(static_cast<PortraitActor>(i)) != 0u);
        }
        for (usize i = 0u; i < RetailUiPresenter::kCommandIconCount; ++i) {
            CHECK(presenter.CommandIconTextureId(i) != 0u);
        }

        UiDrawBatch batch{};
        const ViewportCanvas canvas = RetailUiPresenter::MakeCanvas(640u, 480u);
        presenter.DrawWindow(batch, SkinFromIndex(4u, 0u), canvas, {20.0f, 168.0f, 280.0f, 56.0f});
        CHECK(batch.quads.empty());
        CHECK(!batch.sprites.empty());
        for (const auto& sp : batch.sprites) {
            CHECK(sp.texture_id != 0u);
        }
    }
    dlclose(lib);
#endif
}

TEST_CASE("bof3_ui DrawWindow groups edge sprites by texture and PushLabel preserves pointers") {
    const auto art = MakeSyntheticUIArt();
    MockRenderHost host{};
    RetailUiPresenter presenter{};
    REQUIRE(presenter.Upload(&host.services, art));

    UiDrawBatch batch{};
    const ViewportCanvas canvas = RetailUiPresenter::MakeCanvas(640u, 480u);
    presenter.DrawWindow(batch, SkinFromIndex(0u, 0u), canvas, {20.0f, 58.0f, 153.0f, 154.0f});
    CHECK(batch.sprites.size() == 1u);
    CHECK(!batch.quads.empty());

    UiDrawBatch ornate_batch{};
    presenter.DrawWindow(ornate_batch, SkinFromIndex(4u, 0u), canvas, {20.0f, 58.0f, 153.0f, 154.0f});
    CHECK(ornate_batch.quads.empty());
    CHECK(ornate_batch.sprites.size() == 9u);
    auto sorted = ornate_batch.sprites;
    std::ranges::stable_sort(sorted, [](const auto& a, const auto& b) { return a.layer < b.layer; });
    usize batches = 0u;
    u64 prev_tex = 0u;
    u32 prev_layer = 0u;
    for (const auto& sp : sorted) {
        if (batches == 0u || sp.layer != prev_layer || sp.texture_id != prev_tex) {
            ++batches;
            prev_layer = sp.layer;
            prev_tex = sp.texture_id;
        }
    }
    CHECK(batches <= 10u);

    constexpr usize kLabelCount = 256u;
    UiDrawBatch ui_labels{};
    ChromeDrawBuffer chrome_labels{};
    std::vector<const char*> ui_ptrs{};
    std::vector<const char*> chrome_ptrs{};
    for (usize i = 0u; i < kLabelCount; ++i) {
        const Str txt = "Label_" + std::to_string(i);
        ui_labels.PushLabel(0.1f, 0.2f, 0.04f, txt, {1.0f, 1.0f, 1.0f, 1.0f}, 20u);
        chrome_labels.PushLabel(0.1f, 0.2f, 0.04f, txt, {1.0f, 1.0f, 1.0f, 1.0f}, 20u);
        ui_ptrs.push_back(ui_labels.labels.back().text);
        chrome_ptrs.push_back(chrome_labels.labels.back().text);
    }
    for (usize i = 0u; i < kLabelCount; ++i) {
        const Str expected = "Label_" + std::to_string(i);
        CHECK(ui_labels.labels[i].text == ui_ptrs[i]);
        CHECK(chrome_labels.labels[i].text == chrome_ptrs[i]);
        CHECK(StrView{ui_labels.labels[i].text} == expected);
        CHECK(StrView{chrome_labels.labels[i].text} == expected);
    }
}

TEST_CASE("M4U SortInventory sorts by (category, display_name, item_id) instead of FNV hash") {
    GameContent content{};
    Item sword{};
    sword.id = 10u;
    sword.category = 1u;
    sword.name = "Alpha Blade";
    Item herb{};
    herb.id = 2u;
    herb.category = 0u;
    herb.name = "Herb";
    Item antidote{};
    antidote.id = 1u;
    antidote.category = 0u;
    antidote.name = "Antidote";
    content.items = {sword, herb, antidote};

    const StrID id_sword(std::format("item.{}.{}", sword.category, sword.id));
    const StrID id_herb(std::format("item.{}.{}", herb.category, herb.id));
    const StrID id_antidote(std::format("item.{}.{}", antidote.category, antidote.id));

    party::Inventory inv{};
    party::AddStack(inv, id_sword, 1);
    party::AddStack(inv, id_herb, 3);
    party::AddStack(inv, id_antidote, 2);

    extras::SortInventory(inv, &content);
    REQUIRE(inv.stacks.size() == 3u);
    CHECK(inv.stacks[0].item_id == id_antidote);
    CHECK(inv.stacks[1].item_id == id_herb);
    CHECK(inv.stacks[2].item_id == id_sword);
}

TEST_CASE("M4U zero-overlap HUD layout rects, encounter badge, footer hints, and 320x240 pointer hit-testing") {
    const extras::OverlayFramePlan plan = extras::BuildOverlayFramePlan(extras::HudVisibilityContext{
        .phase = extras::ScenePhase::Gameplay,
        .battle_active = true,
    });
    extras::EnhancedSettings settings{};
    settings.show_dragon_tier_badge = true;
    settings.show_boss_hp_bar = true;
    extras::ScalingRuntimeState scaling{};
    scaling.dragon_tier = 2;
    extras::HudToastState toast{};
    toast.Show("Saved!");
    const extras::ExtraHudBossInfo boss{.active = true, .name = "Garr", .hp = 400, .max_hp = 1000};
    const extras::ExtraHudEncounterInfo enc{
        .enabled = true, .active = true, .encounter_rate_pct = 150u, .danger_ratio = 0.4f};

    const auto layout = extras::BuildExtraHudOverlayLayout(plan, settings, scaling, toast, boss, enc);
    CHECK(layout.show_boss_bar);
    CHECK(layout.show_encounter_badge);
    CHECK(layout.show_toast);
    CHECK(layout.show_dt_badge);
    // Boss bar must clear header bar (y=18, h=19 -> bottom=37).
    CHECK(layout.boss_rect.y >= 42.0f);
    // Top row badges must not overlap horizontally.
    CHECK(layout.encounter_rect.x + layout.encounter_rect.w <= layout.toast_rect.x);
    CHECK(layout.toast_rect.x + layout.toast_rect.w <= layout.dt_rect.x);

    // 4:3 and 16:9 widescreen pointer hit-testing.
    constexpr std::array<RetailUiPresenter::HitRect, 2> kHits{{
        {.id = 1u, .logical_rect = {20.0f, 64.0f, 100.0f, 40.0f}},
        {.id = 2u, .logical_rect = {160.0f, 120.0f, 80.0f, 30.0f}},
    }};
    CHECK(RetailUiPresenter::HitTestScreen(kHits, 140.0f, 160.0f, 640u, 480u) == 1u);
    CHECK(RetailUiPresenter::HitTestScreen(kHits, 400.0f, 270.0f, 640u, 480u) == 2u);
    Vec2 wide_center{};
    REQUIRE(RetailUiPresenter::ScreenToLogical320x240(640.0f, 360.0f, 1280u, 720u, wide_center));
    CHECK(wide_center.x == doctest::Approx(160.0f));
    CHECK(wide_center.y == doctest::Approx(120.0f));
    CHECK(RetailUiPresenter::HitTestScreen(kHits, 640.0f, 360.0f, 1280u, 720u) == 2u);

    // MeasureProportionalTextPx never early-breaks on ':', '[', ']', '%', or '#'.
    const auto art = MakeSyntheticUIArt();
    const BitmapFontMetrics fm = BuildFontMetrics(art[std::to_underlying(UIArt::Latin)]);
    CHECK(MeasureProportionalTextPx(fm, "00:12:34", 10.0f) > MeasureProportionalTextPx(fm, "00", 10.0f));
    CHECK(MeasureProportionalTextPx(fm, "[L1/R1]", 10.0f) > MeasureProportionalTextPx(fm, "L1", 10.0f));
    CHECK(MeasureProportionalTextPx(fm, "ENC 100%", 10.0f) > MeasureProportionalTextPx(fm, "ENC 100", 10.0f));

    // DrawFooterHints emits crisp button glyph badges across controller & keyboard families within [20, 300].
    MockRenderHost host{};
    RetailUiPresenter presenter{};
    REQUIRE(presenter.Upload(&host.services, art));
    constexpr std::array<RetailUiPresenter::FooterHint, 3> kHints{{
        {"[L1/R1]", "Tab"},
        {"[X]", "Confirm"},
        {"[O]", "Back"},
    }};
    for (const sim::InputGlyphFamily family : {sim::InputGlyphFamily::DualSymbols, sim::InputGlyphFamily::Xbox,
                                               sim::InputGlyphFamily::Nintendo, sim::InputGlyphFamily::Keyboard}) {
        presenter.SetGlyphFamily(family);
        UiDrawBatch batch{};
        const ViewportCanvas canvas = RetailUiPresenter::MakeCanvas(1280u, 720u);
        presenter.DrawFooterHints(batch, SkinFromIndex(4u, 0u), canvas, kHints, kDefaultWindowLayer + 2u, 1280u, 720u);
        CHECK(!batch.sprites.empty());
        CHECK(!batch.quads.empty()); // button glyph badge frames/fills
        const f32 min_x = canvas.X(17.0f);
        const f32 max_x = canvas.X(303.0f);
        for (const auto& q : batch.quads) {
            CHECK(q.x >= min_x - 1e-4f);
            CHECK(q.x + q.w <= max_x + 1e-4f);
        }
    }

    // Context-aware prompts: Camp Status tab omits inapplicable Confirm badge (fewer quads than Item tab).
    menu::CampMenu camp_item{};
    camp_item.Open(menu::CampMenuTab::Item);
    menu::CampMenu camp_status{};
    camp_status.Open(menu::CampMenuTab::Status);
    party::PartyRoster roster{};
    party::Inventory inv{};
    menu::CampMenuConfig cfg{};
    menu::CampMenuBindings bindings{.roster = &roster, .inventory = &inv, .config = &cfg};
    presenter.SetGlyphFamily(sim::InputGlyphFamily::DualSymbols);
    UiDrawBatch item_batch{};
    UiDrawBatch status_batch{};
    RenderCampMenu(camp_item, presenter, item_batch, bindings, 0u, 0u, 640u, 480u);
    RenderCampMenu(camp_status, presenter, status_batch, bindings, 0u, 0u, 640u, 480u);
    CHECK(status_batch.quads.size() < item_batch.quads.size());
}
