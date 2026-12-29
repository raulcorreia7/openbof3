#include <bof3/extras/hud_overlays.hpp>
#include <bof3/render/ui/bitmap_font.hpp>
#include <bof3/render/ui/portrait_atlas.hpp>
#include <bof3/render/ui/retail_ui_presenter.hpp>
#include <bof3/render/ui/widgets_render.hpp>
#include <bof3/render/ui/window_chrome.hpp>
#include <bof3/systems/battle/command_ring.hpp>
#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/platform/dynlib.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/iso/mount.hpp>

#include "../scene/qol_actions.hpp"

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>
#include <format>
#include <unordered_map>
#include <vector>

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
    for (u32 i = 0u; i < kPortraitActorCount; ++i)
        art[std::to_underlying(UIArt::Portraits) + i] =
            MakeSolidImage(kPortraitWidthPx, kPortraitHeightPx, static_cast<u8>(80u + i * 20u), 140u, 200u);
    for (u32 i = 0u; i < RetailUiPresenter::kCommandIconCount; ++i)
        art[std::to_underlying(UIArt::Commands) + i] =
            MakeSolidImage(24u, 24u, static_cast<u8>(120u + i * 8u), 180u, 220u);

    sim::RenderImage latin{};
    latin.width = kFontAtlasColumns * kFontCellWidthPx;
    latin.height = kFontAtlasRows * kFontCellHeightPx * 2u;
    latin.rgba.resize(usize{latin.width} * latin.height * 4u, byte{0u});
    auto fill = [&](u32 cell, u32 left, u32 width) {
        const u32 ox = (cell % kFontAtlasColumns) * kFontCellWidthPx;
        const u32 oy = (cell / kFontAtlasColumns) * kFontCellHeightPx;
        for (u32 y = 1u; y < kFontCellHeightPx - 1u; ++y)
            for (u32 x = left; x < left + width && x < kFontCellWidthPx; ++x)
                for (u32 c = 0u; c < 4u; ++c) latin.rgba[(usize{oy + y} * latin.width + ox + x) * 4u + c] = byte{255u};
    };
    for (u32 c = 0u; c < kFontAtlasColumns * kFontAtlasRows; ++c) fill(c, 1u, 5u);
    for (u32 y = 1u; y < kFontCellHeightPx - 1u; ++y) {
        const u32 ox = (57u % kFontAtlasColumns) * kFontCellWidthPx;
        const u32 oy = (57u / kFontAtlasColumns) * kFontCellHeightPx;
        for (u32 x = 0u; x < kFontCellWidthPx; ++x)
            latin.rgba[(usize{oy + y} * latin.width + ox + x) * 4u + 3u] =
                byte{static_cast<u8>(x >= 3u && x <= 4u ? 255u : 0u)};
    }
    fill(39u, 0u, 7u);
    art[std::to_underlying(UIArt::Latin)] = std::move(latin);
    return art;
}

struct MockRenderHost {
    std::unordered_map<u64, UVec2> uploaded{};
    std::vector<sdk::SpriteDraw> sprites{};
    std::vector<sdk::Quad2D> quads{};
    sdk::RenderServiceTable rtbl{};
    sdk::HostServiceTable services{};

    static bool CbUpload(void* h, const sdk::TextureUpload* t) noexcept {
        if (!h || !t || !t->id || !t->width || !t->height || !t->rgba8) return false;
        static_cast<MockRenderHost*>(h)->uploaded[t->id] = {t->width, t->height};
        return true;
    }
    static bool CbSprites(void* h, const sdk::SpriteDraw* sp, usize n) noexcept {
        if (!h || (n > 0u && !sp)) return false;
        auto& out = static_cast<MockRenderHost*>(h)->sprites;
        out.insert(out.end(), sp, sp + n);
        return true;
    }
    static bool CbDraw2D(void* h, const sdk::DrawList2D* l) noexcept {
        if (!h || !l) return false;
        auto& out = static_cast<MockRenderHost*>(h)->quads;
        out.insert(out.end(), l->quads, l->quads + l->quad_count);
        return true;
    }
    static void* CbStorage(void*, usize, usize) noexcept { return nullptr; }
    static bool CbInput(void*, sdk::GameInput*) noexcept { return false; }

    MockRenderHost() {
        rtbl.abi_version = sdk::kContractABIVersion;
        rtbl.struct_size = sizeof(rtbl);
        rtbl.upload_texture = &CbUpload;
        rtbl.draw_sprites = &CbSprites;
        services.abi_version = sdk::kContractABIVersion;
        services.struct_size = sizeof(services);
        services.capability_flags =
            sdk::kServiceCapRender | sdk::kServiceCapDraw2D | sdk::kServiceCapInstanceStorage | sdk::kServiceCapInput;
        services.host = this;
        services.instance_storage = &CbStorage;
        services.read_input = &CbInput;
        services.draw_2d = &CbDraw2D;
        services.render = &rtbl;
    }
};

} // namespace

TEST_CASE("bof3_ui: proportional bitmap font, 4bpp portraits, RetailUiPresenter, window batching, and label pointers") {
    const auto art = MakeSyntheticUIArt();
    const BitmapFontMetrics fm = BuildFontMetrics(art[std::to_underlying(UIArt::Latin)]);
    CHECK((fm.calibrated_from_atlas &&
           MeasureProportionalTextPx(fm, "iii", 12.0f) < MeasureProportionalTextPx(fm, "WWW", 12.0f) &&
           MeasureProportionalTextPx(fm, "AV", 12.0f) <
               MeasureProportionalTextPx(fm, "A", 12.0f) + MeasureProportionalTextPx(fm, "V", 12.0f) &&
           MeasureProportionalTextPx(fm, "00:12:34", 10.0f) > MeasureProportionalTextPx(fm, "00", 10.0f) &&
           MeasureProportionalTextPx(fm, "[L1/R1]", 10.0f) > MeasureProportionalTextPx(fm, "L1", 10.0f) &&
           MeasureProportionalTextPx(fm, "ENC 100%", 10.0f) > MeasureProportionalTextPx(fm, "ENC 100", 10.0f)));

    sim::RenderFrameOutput frame{};
    CHECK((DrawProportionalText(frame, art, fm, 0.1f, 0.2f, 0.05f, "Ryu Lv1", Vec4{1.0f}, 20u, 640u, 480u) == 6u &&
           frame.triangles.size() == 12u));

    std::array<u16, 16> clut{};
    clut[1] = 0x7FFF;
    std::vector<byte> page(usize{kPortraitSheetColumns * kPortraitWidthPx / 2u} * kPortraitHeightPx, byte{0x11u});
    const auto dec = DecodePortraitCell4bpp(page, kPortraitSheetColumns * kPortraitWidthPx / 2u, clut, 0u);
    CHECK((dec.width == kPortraitWidthPx && dec.height == kPortraitHeightPx &&
           std::to_integer<u8>(dec.rgba[3u]) == 255u));
    sim::RenderFrameOutput pframe{};
    CHECK((DrawDialoguePortrait(
               pframe, art, MakeViewportCanvas(4.0f / 3.0f),
               {.actor = PortraitActor::Ryu, .mood = FacialMood::Angry, .viseme = Viseme::OpenA, .blinking = true},
               20.0f, 150.0f, 48.0f, 2u, 15u) &&
           pframe.triangles.size() == 2u && pframe.quads.size() == 2u));

    MockRenderHost host{};
    RetailUiPresenter presenter{};
    REQUIRE(presenter.Upload(&host.services, art));
    CHECK((presenter.IsUploaded() && presenter.HasRetailChrome() && presenter.HasFontAtlas() &&
           presenter.UploadedCount() >= 35u && presenter.TextureId(UIArt::Window) != 0u &&
           presenter.TextureId(UIArt::Latin) != 0u && presenter.PortraitTextureId(PortraitActor::Ryu) != 0u &&
           presenter.CommandIconTextureId(0u) != 0u));

    UiDrawBatch batch{};
    const ViewportCanvas canvas = RetailUiPresenter::MakeCanvas(640u, 480u);
    const WindowSkin ornate = SkinFromIndex(4u, 1u);
    presenter.DrawBackdrop(batch, ornate, canvas);
    presenter.DrawWindow(batch, ornate, canvas, {20.0f, 168.0f, 280.0f, 56.0f});
    CHECK(presenter.DrawText(batch, canvas, 70.0f, 174.0f, 11.0f, "Ryu 00:12:34") > 0u);
    presenter.DrawHandCursor(batch, canvas, 24.0f, 174.0f, 10.0f, 6u);
    presenter.DrawPageCursor(batch, canvas, 284.0f, 210.0f, 10.0f, 4u);
    CHECK((presenter.DrawPortrait(batch, canvas, {.actor = PortraitActor::Ryu}, 24.0f, 172.0f, 48.0f, 0u) &&
           presenter.DrawCommandIcon(batch, 0u, canvas, {148.0f, 100.0f, 24.0f, 24.0f})));
    CHECK((batch.quads.empty() && batch.labels.empty() && !batch.sprites.empty()));
    for (const auto& sp : batch.sprites)
        CHECK((sp.texture_id != 0u && !sp.world_space && host.uploaded.contains(sp.texture_id)));
    CHECK((batch.Submit(&host.services) && host.sprites.size() == batch.sprites.size()));

    // Flat vs ornate window batching + stable PushLabel pointers across 256 labels.
    UiDrawBatch flat_b{};
    UiDrawBatch orn_b{};
    presenter.DrawWindow(flat_b, SkinFromIndex(0u, 0u), canvas, {20.0f, 58.0f, 153.0f, 154.0f});
    presenter.DrawWindow(orn_b, SkinFromIndex(4u, 0u), canvas, {20.0f, 58.0f, 153.0f, 154.0f});
    CHECK((flat_b.sprites.size() == 1u && !flat_b.quads.empty() && orn_b.quads.empty() && orn_b.sprites.size() == 9u));

    UiDrawBatch ul{};
    ChromeDrawBuffer cl{};
    std::vector<const char*> up;
    std::vector<const char*> cp;
    for (usize i = 0u; i < 256u; ++i) {
        const Str txt = "Label_" + std::to_string(i);
        ul.PushLabel(0.1f, 0.2f, 0.04f, txt, {1, 1, 1, 1}, 20u);
        cl.PushLabel(0.1f, 0.2f, 0.04f, txt, {1, 1, 1, 1}, 20u);
        up.push_back(ul.labels.back().text);
        cp.push_back(cl.labels.back().text);
    }
    for (usize i = 0u; i < 256u; ++i)
        CHECK((ul.labels[i].text == up[i] && cl.labels[i].text == cp[i] &&
               StrView{ul.labels[i].text} == "Label_" + std::to_string(i)));

    presenter.Unload(&host.services);
    CHECK((!presenter.IsUploaded() && presenter.TextureId(UIArt::Window) == 0u));
}

TEST_CASE("bof3_ui: SortInventory, HUD zero-overlap rects, pointer hit-testing, footer hints, and real-disc VFS") {
    GameContent content{};
    content.items = {Item{.name = "Alpha Blade", .id = 10u, .category = 1u, .price = 0, .pwr = 0, .def = 0, .agl = 0},
                     Item{.name = "Herb", .id = 2u, .category = 0u, .price = 0, .pwr = 0, .def = 0, .agl = 0},
                     Item{.name = "Antidote", .id = 1u, .category = 0u, .price = 0, .pwr = 0, .def = 0, .agl = 0}};
    const StrID id_sw("item.1.10");
    const StrID id_hb("item.0.2");
    const StrID id_an("item.0.1");
    party::Inventory inv{};
    party::AddStack(inv, id_sw, 1);
    party::AddStack(inv, id_hb, 3);
    party::AddStack(inv, id_an, 2);
    extras::SortInventory(inv, &content);
    CHECK((inv.stacks[0].item_id == id_an && inv.stacks[1].item_id == id_hb && inv.stacks[2].item_id == id_sw));

    const auto plan = extras::BuildOverlayFramePlan({.phase = extras::ScenePhase::Gameplay, .battle_active = true});
    extras::EnhancedSettings set{.show_dragon_tier_badge = true, .show_boss_hp_bar = true};
    extras::ScalingRuntimeState sc{.dragon_tier = 2};
    extras::HudToastState toast{};
    toast.Show("Saved!");
    const auto lay =
        extras::BuildExtraHudOverlayLayout(plan, set, sc, toast, {true, "Garr", 400, 1000}, {true, true, 150u, 0.4f});
    CHECK((lay.show_boss_bar && lay.show_encounter_badge && lay.show_toast && lay.show_dt_badge &&
           lay.boss_rect.y >= 42.0f && lay.encounter_rect.x + lay.encounter_rect.w <= lay.toast_rect.x &&
           lay.toast_rect.x + lay.toast_rect.w <= lay.dt_rect.x));

    constexpr std::array<RetailUiPresenter::HitRect, 2> kHits{{{1u, {20, 64, 100, 40}}, {2u, {160, 120, 80, 30}}}};
    Vec2 wc{};
    CHECK((RetailUiPresenter::HitTestScreen(kHits, 140, 160, 640, 480) == 1u &&
           RetailUiPresenter::HitTestScreen(kHits, 400, 270, 640, 480) == 2u &&
           RetailUiPresenter::ScreenToLogical320x240(640, 360, 1280, 720, wc) && wc.x == doctest::Approx(160.0f) &&
           RetailUiPresenter::HitTestScreen(kHits, 640, 360, 1280, 720) == 2u));

    MockRenderHost host{};
    RetailUiPresenter presenter{};
    REQUIRE(presenter.Upload(&host.services, MakeSyntheticUIArt()));
    constexpr std::array<RetailUiPresenter::FooterHint, 3> kHints{
        {{"[L1/R1]", "Tab"}, {"[X]", "Confirm"}, {"[O]", "Back"}}};
    for (auto fam : {sim::InputGlyphFamily::DualSymbols, sim::InputGlyphFamily::Xbox, sim::InputGlyphFamily::Nintendo,
                     sim::InputGlyphFamily::Keyboard}) {
        presenter.SetGlyphFamily(fam);
        UiDrawBatch b{};
        const auto c = RetailUiPresenter::MakeCanvas(1280u, 720u);
        presenter.DrawFooterHints(b, SkinFromIndex(4u, 0u), c, kHints, kDefaultWindowLayer + 2u, 1280u, 720u);
        CHECK((!b.sprites.empty() && !b.quads.empty()));
        for (const auto& q : b.quads) CHECK((q.x >= c.X(17.0f) - 1e-4f && q.x + q.w <= c.X(303.0f) + 1e-4f));
    }

    menu::CampMenu ci{};
    menu::CampMenu cs{};
    ci.Open(menu::CampMenuTab::Item);
    cs.Open(menu::CampMenuTab::Status);
    party::PartyRoster pr{};
    menu::CampMenuConfig cfg{};
    menu::CampMenuBindings bind{.roster = &pr, .inventory = &inv, .config = &cfg};
    presenter.SetGlyphFamily(sim::InputGlyphFamily::DualSymbols);
    UiDrawBatch ib{};
    UiDrawBatch sb{};
    RenderCampMenu(ci, presenter, ib, bind, 0u, 0u, 640u, 480u);
    RenderCampMenu(cs, presenter, sb, bind, 0u, 0u, 640u, 480u);
    CHECK(sb.quads.size() < ib.quads.size());

    // Optional real-disc VFS & presenter upload check.
    for (const char* env : {"BOF3_DISC_DIR", "BOF3_DISC"}) {
        if (const auto p = fixtures::GetEnvOpt(env); p && std::filesystem::exists(*p)) {
            auto m = std::filesystem::is_directory(*p) ? platform::MakeDirectoryMount(*p) : platform::MakeIsoMount(*p);
            REQUIRE(m.has_value());
            io::Vfs vfs{};
            vfs.Add(*m);
            auto src = vfs.Open("BIN/ETC/FIRST.EMI");
            if (!src) src = vfs.Open("bin/etc/first.emi");
            CHECK((src.has_value() && (*src)->size() > 0u));
        }
    }
}

TEST_CASE("bof3_ui: BattleHud Guardian 2+1 non-overlap, SMPTE title-safe bounds, and Okabe-Ito colors") {
    MockRenderHost host{};
    RetailUiPresenter presenter{};
    REQUIRE(presenter.Upload(&host.services, MakeSyntheticUIArt()));

    const std::array<battle::BattlePartyCardView, 3u> party{{
        {.name = "Ryu", .hp = 180, .max_hp = 200, .ap = 45, .max_ap = 60, .active_turn = true},
        {.name = "Nina", .hp = 120, .max_hp = 140, .ap = 70, .max_ap = 80},
        {.name = "Garr", .hp = 240, .max_hp = 260, .ap = 20, .max_ap = 30},
    }};
    const std::array<battle::BattleDamagePopup, 2u> popups{{
        {.logical_x = 120.0f, .logical_y = 90.0f, .amount = 75, .heal = true},
        {.logical_x = 180.0f, .logical_y = 90.0f, .amount = 320, .critical = true},
    }};
    const battle::BattleHudView hud{
        .party = party,
        .popups = popups,
        .layout = battle::BattleHudLayout::Guardian2Plus1,
    };

    UiDrawBatch batch{};
    constexpr u32 kViewportW = 640u;
    constexpr u32 kViewportH = 480u;
    RenderBattleHud(presenter, batch, hud, SkinFromIndex(0u, 0u), 0u, kViewportW, kViewportH);

    const ViewportCanvas c = RetailUiPresenter::MakeCanvas(kViewportW, kViewportH);
    const u64 win_tex = presenter.TextureId(UIArt::Window);
    std::vector<ChromeRect> card_rects{};
    for (const auto& sp : batch.sprites) {
        if (sp.texture_id == win_tex && sp.layer == kDefaultWindowLayer) {
            card_rects.push_back({sp.position.x, sp.position.y, sp.size.x, sp.size.y});
        }
    }
    REQUIRE(card_rects.size() == 3u);

    const f32 safe_min_x = c.X(16.0f) - 1e-4f;
    const f32 safe_max_x = c.X(304.0f) + 1e-4f;
    const f32 safe_min_y = c.Y(12.0f) - 1e-4f;
    const f32 safe_max_y = c.Y(228.0f) + 1e-4f;
    const f32 center_min_x = c.X(115.0f);
    const f32 center_max_x = c.X(205.0f);
    for (usize i = 0u; i < card_rects.size(); ++i) {
        const auto& r = card_rects[i];
        CHECK((r.x >= safe_min_x && r.x + r.w <= safe_max_x && r.y >= safe_min_y && r.y + r.h <= safe_max_y));
        const bool overlaps_center = (r.x < center_max_x && r.x + r.w > center_min_x);
        CHECK_FALSE(overlaps_center);
        for (usize j = i + 1u; j < card_rects.size(); ++j) {
            const auto& o = card_rects[j];
            const bool overlap = (r.x < o.x + o.w && r.x + r.w > o.x && r.y < o.y + o.h && r.y + r.h > o.y);
            CHECK_FALSE(overlap);
        }
    }

    auto approx_color = [](const sdk::ColorRGBA& a, f32 r, f32 g, f32 b) {
        return std::abs(a.r - r) < 1e-3f && std::abs(a.g - g) < 1e-3f && std::abs(a.b - b) < 1e-3f;
    };
    bool saw_ap_sky = false;
    for (const auto& q : batch.quads) {
        if (q.layer == kDefaultGaugeLayer + 1u &&
            approx_color(q.color, 86.0f / 255.0f, 180.0f / 255.0f, 233.0f / 255.0f)) {
            saw_ap_sky = true;
        }
    }
    bool saw_heal_green = false;
    bool saw_crit_yellow = false;
    for (const auto& sp : batch.sprites) {
        if (sp.layer != kDefaultCursorLayer + 3u) continue;
        if (sp.color.g > sp.color.r + 0.3f && sp.color.g > sp.color.b) saw_heal_green = true;
        if (sp.color.r > 0.85f && sp.color.g > 0.80f && sp.color.b < 0.35f) saw_crit_yellow = true;
    }
    CHECK((saw_ap_sky && saw_heal_green && saw_crit_yellow));
}
