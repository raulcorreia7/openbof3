#include <engine/client/render/display_layout.hpp>
#include <engine/client/settings/registry.hpp>
#include <engine/client/ui/layout_craft.hpp>
#include <engine/client/ui/menu_registry.hpp>
#include <engine/client/ui/mod_gui_renderer.hpp>
#include <engine/client/ui/overlay_host.hpp>
#include <engine/client/ui/overlay_stack.hpp>
#include <engine/client/ui/ui.hpp>
#include <engine/client/ui/ui_component_registry.hpp>
#include <engine/client/ui/ui_router.hpp>
#include <engine/client/ui/ui_screen_registry.hpp>
#include <engine/client/ui/ui_settings_controller.hpp>
#include <engine/client/ui/ui_viewmodel.hpp>
#include <engine/client/updater/mod_store_service.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/vfs/overlay.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/core/vfs/text.hpp>
#include <engine/core/zip/mount.hpp>
#include <engine/core/zip/writer.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/input_glyphs.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>
#include <format>
#include <fstream>
#include <memory>
#include <ranges>
#include <span>
#include <vector>

namespace {

using namespace client;
using namespace core::literals;

void VerifyNoOverlapOrClipping(const UINode& p, f32 vw, f32 vh) {
    const UIRect& r = p.computed;
    REQUIRE((r.x >= -0.01f && r.y >= -0.01f && r.x + r.w <= vw + 0.01f && r.y + r.h <= vh + 0.01f));
    for (usize i = 0; i < p.children.size(); ++i) {
        VerifyNoOverlapOrClipping(p.children[i], vw, vh);
        for (usize j = i + 1; j < p.children.size(); ++j) {
            const UIRect& a = p.children[i].computed;
            const UIRect& b = p.children[j].computed;
            REQUIRE((a.x + a.w <= b.x + 0.01f || b.x + b.w <= a.x + 0.01f || a.y + a.h <= b.y + 0.01f ||
                     b.y + b.h <= a.y + 0.01f));
        }
    }
}

Str FindSystemFont() {
    std::error_code ec;
    for (const char* p : {"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                          "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf", "/usr/share/fonts/TTF/FiraSans-Book.ttf",
                          "/usr/share/fonts/TTF/OpenSans-CondensedLight.ttf", "/usr/share/fonts/TTF/Hack-Bold.ttf"})
        if (std::filesystem::exists(p, ec)) return p;
    for (const auto& e : std::filesystem::recursive_directory_iterator("/usr/share/fonts", ec))
        if (e.is_regular_file(ec) && e.path().extension() == ".ttf") return e.path().string();
    return {};
}

constexpr const char* kFlexboxDoc = R"rml(<rml><head><style>
body{display:flex;flex-direction:column;width:100%;height:100%;background-color:#101828;}
.panel{display:flex;flex-direction:row;width:320px;height:96px;background-color:#204080;border-width:2px;border-color:#ffffff;}
.label{font-family:sans-serif;font-size:16px;color:#ffffff;}
</style></head><body><div class="panel"><p class="label">Engine HUD Status</p></div></body></rml>)rml";

TEST_CASE("ui_test: flexbox responsive layouts, tight SpaceBetween, DebugHUD, and input glyphs") {
    auto make_node = [](StrID id, UIStyle style, std::vector<UINode> ch = {}) {
        UINode n{};
        n.id = id;
        n.style = style;
        n.children = std::move(ch);
        return n;
    };
    for (const auto& [vw, vh] :
         std::array<std::pair<f32, f32>, 4>{{{1024, 768}, {1920, 1080}, {2560, 1080}, {3840, 1080}}}) {
        UINode top =
            make_node("top_bar"_id,
                      {.direction = FlexDirection::Row, .justify = FlexJustify::SpaceBetween, .height = 64, .gap = 16},
                      {make_node("party_hud"_id, {.width = 320}), make_node("minimap"_id, {.width = 200})});
        UINode main_row =
            make_node("main_row"_id, {.direction = FlexDirection::Row, .flex_grow = 1, .gap = 16},
                      {make_node("menu_col"_id, {.flex_grow = 1}), make_node("detail_col"_id, {.flex_grow = 2})});
        UINode root =
            make_node("hud_root"_id, {.direction = FlexDirection::Column, .padding = 16, .gap = 12}, {top, main_row});
        ComputeFlexboxLayout(root, vw, vh);
        VerifyNoOverlapOrClipping(root, vw, vh);
        REQUIRE((root.computed.w == vw && root.computed.h == vh &&
                 root.children[1].children[1].computed.w > root.children[1].children[0].computed.w));
    }

    UINode row = make_node({}, {.direction = FlexDirection::Row, .justify = FlexJustify::SpaceBetween, .gap = 8},
                           {make_node({}, {.width = 120}), make_node({}, {.width = 120}), make_node({}, {.width = 0})});
    ComputeFlexboxLayout(row, 200.0f, 40.0f);
    CHECK((row.children[0].computed.x + row.children[0].computed.w <= row.children[1].computed.x + 0.01f &&
           row.children[1].computed.x + row.children[1].computed.w <= row.children[2].computed.x + 0.01f));

    DebugHUDRegistry hud;
    hud.RegisterPanel("fps"_id, "Perf", [](DebugHUDContext& c) { c.Text("FPS: 120"); });
    DebugHUDContext ctx;
    hud.RenderAll(ctx);
    REQUIRE((hud.PanelCount() == 1u && ctx.lines.size() == 1u && ctx.lines[0] == "FPS: 120" &&
             hud.UnregisterPanel("fps"_id) && hud.PanelCount() == 0u));

    using namespace sim;
    CHECK((ResolveButtonGlyph(InputGlyphFamily::DualSymbols, InputActionGlyph::Confirm).text == "X" &&
           ResolveButtonGlyph(InputGlyphFamily::DualSymbols, InputActionGlyph::Cancel).text == "O" &&
           ResolveButtonGlyph(InputGlyphFamily::Xbox, InputActionGlyph::Confirm).text == "A" &&
           ResolveButtonGlyph(InputGlyphFamily::Xbox, InputActionGlyph::ShoulderPair).text == "LB/RB" &&
           ResolveButtonGlyph(InputGlyphFamily::Nintendo, InputActionGlyph::Confirm).text == "B" &&
           ResolveButtonGlyph(InputGlyphFamily::Keyboard, InputActionGlyph::Start).text == "T" &&
           ResolveButtonGlyph(InputGlyphFamily::Keyboard, InputActionGlyph::Confirm).shape == GlyphBadgeShape::Keycap));
    CHECK((ParseGlyphFamily("xbox") == InputGlyphFamily::Xbox &&
           ParseGlyphFamily("nintendo") == InputGlyphFamily::Nintendo &&
           ParseGlyphFamily("dualsense") == InputGlyphFamily::DualSymbols &&
           ParsePromptGlyphToken("[L1/R1]") == InputActionGlyph::ShoulderPair &&
           ParsePromptGlyphToken("[X]") == InputActionGlyph::Confirm &&
           ParsePromptGlyphToken("[O]") == InputActionGlyph::Cancel &&
           ParsePromptGlyphToken("[Menu]") == InputActionGlyph::Menu));
}

TEST_CASE("ui_test: layered ZIP page, loose sheet and individual icon preserve logical cells across disable") {
    constexpr StrView kRecipe = R"(
[font_page]
width=6
height=3
[icons]
page="font_page"
width=4
height=2
x=1
y=1
icons="2x2"
cell_width=2
cell_height=2
)";
    const auto solid = [](u32 w, u32 h, core::byte v) {
        return core::EncodePNG(w, h, std::vector<core::byte>(w * h * 4, v)).value();
    };
    auto page = solid(6, 3, core::byte{1});
    auto sheet = solid(8, 4, core::byte{2});
    auto cell = solid(8, 8, core::byte{3});
    io::Vfs files;
    const auto add = [&](StrView path, core::ByteSpan data) {
        const std::array<io::ZipWriteEntry, 1> entries{{{path, data}}};
        auto zip = io::WriteZipBytes(entries).value();
        return files.Add(io::MakeZipMount(std::make_shared<io::MemorySource>(std::move(zip))).value());
    };
    add("ui/atlas.toml", std::as_bytes(std::span{kRecipe}));
    add("ui/font_page.png", page);
    const auto middle = files.Add(io::MakeMemoryMount({{"assets/sprites/ui/icons.png", sheet}}).value());
    const auto top = add("ui/icons/2x2/1.png", cell);
    const auto check = [&](u32 scale, u8 first, u8 last) {
        const auto assets = ResolveUiAssets(files);
        REQUIRE(assets.images);
        const auto bytes = io::ReadBoundedFromMount(*assets.images, "ui/resolved/icons.image", 4096);
        REQUIRE(bytes);
        auto image = core::DecodeImage(*bytes);
        REQUIRE(image);
        CHECK(image->width == 4 * scale);
        CHECK(image->height == 2 * scale);
        CHECK(image->rgba8.front() == core::byte{first});
        CHECK(image->rgba8.back() == core::byte{last});
    };
    check(4, 2, 3);
    const auto higher = add("ui/font_page.png", page);
    check(1, 1, 1);
    REQUIRE(files.Remove(higher));
    REQUIRE(files.Remove(top));
    check(2, 2, 2);
    REQUIRE(files.Remove(middle));
    check(1, 1, 1);
    CHECK_FALSE(ResolveUiAssets(files, {}, true).images);
}

TEST_CASE("overlay_host: a 4x cursor retains its logical size") {
    if (!OverlayHost::IsAvailable()) return;
    const auto png = core::EncodePNG(28, 12, std::vector<core::byte>(28 * 12 * 4, core::byte{255})).value();
    constexpr StrView kRecipe = "[cursor_hand]\nwidth=7\nheight=3\n";
    const auto data = std::as_bytes(std::span{kRecipe});
    io::Vfs files;
    files.Add(
        io::MakeMemoryMount({{"ui/atlas.toml", {data.begin(), data.end()}}, {"ui/cursor_hand.png", png}}).value());
    const auto assets = ResolveUiAssets(files);
    REQUIRE(assets.images);
    files.Add(assets.images);
    OverlayHost host;
    host.SetFileLoader({.ctx = &files,
                        .read =
                            [](void* ctx, StrView path, Str& out) {
                                auto raw = io::ReadText(*static_cast<io::Vfs*>(ctx), path, 4096);
                                if (!raw) return false;
                                out = std::move(*raw);
                                return true;
                            },
                        .fonts = &assets.fonts});
    REQUIRE(host.Initialize(640, 480, "density"));
    REQUIRE(host.LoadDefaultSystemFonts());
    REQUIRE(host.LoadDocumentFromMemory(R"(<rml><head/><body><img src="game://ui/cursor_hand.png"/></body></rml>)"));
    OverlayFrameOutput frame{};
    host.UpdateAndRender(frame);
    REQUIRE(frame.textures.size() == 1);
    CHECK(frame.textures[0].width == 28);
    CHECK(frame.textures[0].height == 12);
    REQUIRE(frame.vertices.size() == 4);
    const auto [left, right] = std::ranges::minmax_element(frame.vertices, {}, &OverlayVertex::x);
    const auto [top, bottom] = std::ranges::minmax_element(frame.vertices, {}, &OverlayVertex::y);
    CHECK(right->x - left->x == 7);
    CHECK(bottom->y - top->y == 3);
}

TEST_CASE("ui_test: 13-language HarfBuzz/FreeType shaping, memory font, and RTL") {
    const Str font_path = FindSystemFont();
    REQUIRE_FALSE(font_path.empty());
    const auto raw = fixtures::ReadHostFile(font_path);
    REQUIRE_FALSE(raw.empty());
    const std::array<io::ZipWriteEntry, 2> faces{{{"assets/fonts/test.otf", raw}, {"fonts/ui_bold.ttf", raw}}};
    io::Vfs files;
    auto zip = io::WriteZipBytes(faces).value();
    files.Add(io::MakeZipMount(std::make_shared<io::MemorySource>(std::move(zip))).value());
    const auto fonts = ResolveUiAssets(files).fonts;
    REQUIRE((fonts.overridden && fonts.bold && *fonts.bold == raw && *fonts.regular == raw));
    TextShaper shaper;
    REQUIRE(shaper.SetFonts(fonts, 24));

    const auto letter = shaper.ShapeUtf8("A");
    REQUIRE(letter.glyphs.size() == 1u);
    const FontMetrics fm = shaper.Metrics();
    CHECK((fm.ascent > 0.0f && fm.descent > 0.0f && fm.line_height >= fm.ascent && fm.x_height > 0.0f));

    TextShaper mem;
    REQUIRE(mem.LoadFontMemory(raw, 24u));
    const auto mrun = mem.ShapeUtf8("Engine Font");
    CHECK((!mrun.glyphs.empty() && mrun.total_advance_x > 0.0f && mem.Metrics().ascent > 0.0f));

    const auto ras = shaper.RasterizeGlyph(letter.glyphs.front().glyph_id, letter.glyphs.front().font_index);
    REQUIRE(ras.has_value());
    CHECK((ras->coverage.size() == static_cast<usize>(ras->width) * ras->height &&
           std::ranges::any_of(ras->coverage, [](u8 v) { return v > 0; })));

    const auto ar = shaper.ShapeUtf8("\xD9\x84\xD8\xB9\xD8\xA8\xD8\xA9", false);
    CHECK((ar.rtl && !ar.glyphs.empty()));

    struct Sample {
        const char* utf8;
        bool rtl;
    };
    for (const Sample s : std::array<Sample, 13>{
             {{"Breath of Adventure 123", false},
              {"\xE5\x86\x92\xE9\x99\xBA\xE3\x81\xAE\xE6\x97\x85", false},
              {"\xEB\xAA\xA8\xED\x97\x98\xEC\x9D\x98 \xEC\x8B\x9C\xEC\x9E\x91", false},
              {"\xE5\x86\x92\xE9\x99\xA9\xE4\xB9\x8B\xE6\x97\x85", false},
              {"\xE5\x86\x92\xE9\x9A\xAA\xE4\xB9\x8B\xE6\x97\x85", false},
              {"\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 \xD8\xA8\xD8\xA7\xD9\x84\xD8\xB9\xD8\xA7\xD9\x84\xD9\x85",
               true},
              {"\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D", true},
              {"\xE0\xA4\xA8\xE0\xA4\xAE\xE0\xA4\xB8\xE0\xA5\x8D\xE0\xA4\xA4\xE0\xA5\x87", false},
              {"\xE0\xB8\xAA\xE0\xB8\xA7\xE0\xB8\xB1\xE0\xB8\xAA\xE0\xB8\x94\xE0\xB8\xB5", false},
              {"\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 \xD0\xBC\xD0\xB8\xD1\x80", false},
              {"\xCE\x93\xCE\xB5\xCE\xB9\xCE\xB1 \xCF\x83\xCE\xBF\xCF\x85", false},
              {"Xin ch\xC3\xA0o th\xE1\xBA\xBF gi\xE1\xBB\x9Bi", false},
              {"Caf\xC3\xA9 na\xC3\xAFve \xC3\xBC"
               "ber \xC5\x81\xC3\xB3"
               "d\xC5\xBA",
               false}}}) {
        const auto run = shaper.ShapeUtf8(s.utf8, s.rtl);
        REQUIRE((!run.glyphs.empty() && run.total_advance_x > 0.0f && run.rtl == s.rtl));
        if (s.rtl && run.glyphs.size() >= 2) REQUIRE(run.glyphs.front().cluster >= run.glyphs.back().cluster);
    }
}

TEST_CASE("ui_test: overlay_stack 7-band ordering and owning notification queue") {
    using namespace client::ui;
    OverlayStack st;
    CHECK((st.Empty() && !st.PushOverlay({.id = "", .band = OverlayBand::BaseHud})));
    REQUIRE((st.PushOverlay({.id = "dev", .band = OverlayBand::DevTools, .blocks_lower_input = false}) &&
             st.PushOverlay({.id = "toast", .band = OverlayBand::Toasts}) &&
             st.PushOverlay({.id = "mod_w", .band = OverlayBand::ModWidgets, .owner_pack_id = 7u, .generation = 1u}) &&
             st.PushOverlay({.id = "menu", .band = OverlayBand::Menus, .blocks_lower_input = true}) &&
             st.PushOverlay({.id = "dlg", .band = OverlayBand::Dialogue, .blocks_lower_input = true}) &&
             st.PushOverlay({.id = "prompt", .band = OverlayBand::WorldPrompts}) &&
             st.PushOverlay({.id = "hud", .band = OverlayBand::BaseHud})));

    const auto entries = st.Entries();
    REQUIRE(entries.size() == kOverlayBandCount);
    for (usize i = 0; i < kOverlayBandCount; ++i) CHECK(static_cast<usize>(entries[i].band) == i);

    CHECK((st.TopBlockingBand() == OverlayBand::Menus && st.BlocksLowerInput(OverlayBand::Menus) &&
           !st.CanReceiveInput(OverlayBand::BaseHud) && !st.CanReceiveInput(OverlayBand::WorldPrompts) &&
           !st.CanReceiveInput(OverlayBand::Dialogue) && st.CanReceiveInput(OverlayBand::Menus) &&
           st.CanReceiveInput(OverlayBand::ModWidgets) && st.CanReceiveInput(OverlayBand::Toasts) &&
           st.CanReceiveInput(OverlayBand::DevTools) && !st.CanOverlayReceiveInput("dlg") &&
           st.CanOverlayReceiveInput("menu") && st.FocusedOverlay()->id == "menu"));

    REQUIRE(st.SetBlocksLowerInput("dev", true));
    CHECK((st.TopBlockingBand() == OverlayBand::DevTools && !st.CanReceiveInput(OverlayBand::Menus)));
    REQUIRE((st.SetVisible("dev", false) && st.SetVisible("menu", false)));
    CHECK((st.TopBlockingBand() == OverlayBand::Dialogue && st.CanReceiveInput(OverlayBand::Dialogue) &&
           !st.CanReceiveInput(OverlayBand::BaseHud)));

    REQUIRE(
        (st.PushOverlay({.id = "mod_w_old", .band = OverlayBand::ModWidgets, .owner_pack_id = 7u, .generation = 1u}) &&
         st.PushOverlay({.id = "mod_w", .band = OverlayBand::ModWidgets, .owner_pack_id = 7u, .generation = 2u}) &&
         st.PushOverlay({.id = "mod_w_new", .band = OverlayBand::ModWidgets, .owner_pack_id = 7u, .generation = 2u})));
    CHECK((st.RemoveByOwner(7u, 1u) == 1u && !st.Find("mod_w_old") && st.Find("mod_w")->generation == 2u &&
           st.Find("mod_w_new")));

    // Owning notification queue: ownership, dedup, bounded eviction, generation teardown, TTL.
    NotificationQueue q{2u};
    u64 seq_a = 0u;
    {
        Str k = "save.autosave";
        Str loc = "ui.toast.autosave";
        Str ak = "slot";
        Str av = "1";
        seq_a = q.PushNotification({.dedup_key_text = k,
                                    .category = NotificationCategory::Gameplay,
                                    .severity = NotificationSeverity::Info,
                                    .locale_key = loc,
                                    .args = {{ak, av}},
                                    .ttl_seconds = 3.0f,
                                    .action = {"open_save"_id, 5u, 1u},
                                    .owner_pack_id = 5u,
                                    .generation = 1u});
    }
    const auto* n1 = q.FindBySequence(seq_a);
    REQUIRE((q.Size() == 1u && n1 && n1->locale_key == "ui.toast.autosave" && n1->args[0].value == "1"));
    CHECK((q.ResolveAction(seq_a, 5u, 1u) == "open_save"_id && !q.ResolveAction(seq_a, 5u, 2u).has_value()));

    const u64 seq_u = q.PushNotification({.dedup_key_text = "save.autosave",
                                          .category = NotificationCategory::Gameplay,
                                          .severity = NotificationSeverity::Success,
                                          .locale_key = "ui.toast.autosave",
                                          .args = {{"slot", "2"}},
                                          .ttl_seconds = 5.0f,
                                          .action = {"open_save"_id, 5u, 2u},
                                          .owner_pack_id = 5u,
                                          .generation = 2u});
    CHECK((q.Size() == 1u && q.FindBySequence(seq_u)->update_count == 2u &&
           q.FindBySequence(seq_u)->args[0].value == "2" && q.ResolveAction(seq_u, 5u, 2u) == "open_save"_id));

    const u64 seq_err = q.PushNotification({.dedup_key_text = "net.error",
                                            .category = NotificationCategory::Network,
                                            .severity = NotificationSeverity::Error,
                                            .locale_key = "ui.toast.net_error",
                                            .ttl_seconds = 10.0f,
                                            .owner_pack_id = 5u,
                                            .generation = 1u});
    (void)q.PushNotification({.dedup_key_text = "mod.loaded",
                              .category = NotificationCategory::Mod,
                              .severity = NotificationSeverity::Warning,
                              .locale_key = "ui.toast.mod_loaded",
                              .ttl_seconds = 2.0f,
                              .owner_pack_id = 5u,
                              .generation = 2u});
    CHECK((q.Size() == 2u && q.FindBySequence(seq_err) != nullptr && q.FindBySequence(seq_u) == nullptr &&
           q.RemoveByOwner(5u, 1u) == 1u && q.Size() == 1u && q.Tick(2.5f) == 1u && q.Empty()));
}

TEST_CASE("ui_test: mod_gui_renderer layout, input blocking, hit-testing, slider drag, and stale gen") {
    using namespace client::ui;
    const std::array<ModWidgetNode, 8> widgets{{
        {.id = "root_frame",
         .owner_pack = "pack_alpha",
         .generation = 1u,
         .kind = ModWidgetKind::Frame,
         .caption = "Panel"},
        {.id = "row_flow",
         .parent_id = "root_frame",
         .owner_pack = "pack_alpha",
         .generation = 1u,
         .kind = ModWidgetKind::Flow,
         .height = 40},
        {.id = "title_lbl",
         .parent_id = "row_flow",
         .owner_pack = "pack_alpha",
         .generation = 1u,
         .kind = ModWidgetKind::Label,
         .caption = "Gain"},
        {.id = "apply_btn",
         .parent_id = "row_flow",
         .owner_pack = "pack_alpha",
         .generation = 1u,
         .kind = ModWidgetKind::Button,
         .caption = "Apply",
         .width = 120,
         .height = 32},
        {.id = "gain_slider",
         .parent_id = "root_frame",
         .owner_pack = "pack_alpha",
         .generation = 1u,
         .kind = ModWidgetKind::Slider,
         .caption = "Volume",
         .value = 25,
         .min_value = 0,
         .max_value = 100,
         .height = 24},
        {.id = "load_bar",
         .parent_id = "root_frame",
         .owner_pack = "pack_alpha",
         .generation = 1u,
         .kind = ModWidgetKind::ProgressBar,
         .caption = "Progress",
         .value = 0.5,
         .min_value = 0,
         .max_value = 1,
         .height = 20},
        {.id = "stats_table",
         .parent_id = "root_frame",
         .owner_pack = "pack_alpha",
         .generation = 1u,
         .kind = ModWidgetKind::Table,
         .caption = "Stats",
         .height = 60},
        {.id = "list_scroll",
         .parent_id = "root_frame",
         .owner_pack = "pack_alpha",
         .generation = 1u,
         .kind = ModWidgetKind::ScrollPane,
         .height = 60},
    }};
    core::VirtualArena arena{core::kBytesPerMiB};
    ArenaUIDrawList dl{arena};
    OverlayStack ov;
    ModGuiRenderer ren;
    ren.LayoutAndRender(widgets, 800, 600, ov, dl);
    CHECK((ren.WidgetCount() == 8u && ren.InputAllowed() && dl.Count() > 0u && dl.LabelCount() > 0u));
    const u32 base_l = OverlayBandBaseLayer(OverlayBand::ModWidgets);
    for (const auto& q : dl.Quads()) CHECK((q.layer >= base_l && q.layer < base_l + kOverlayBandLayerStride));
    for (const auto& l : dl.Labels()) CHECK((l.layer >= base_l && !l.text.empty()));
    const auto me = ov.EntriesInBand(OverlayBand::ModWidgets);
    REQUIRE((me.size() == 1u && me[0]->owner_pack_id == OwnerPackIdFromName("pack_alpha") && me[0]->generation == 1u));

    REQUIRE(ov.PushOverlay(
        {.id = "devtools_block", .band = OverlayBand::DevTools, .visible = true, .blocks_lower_input = true}));
    dl.Reset();
    arena.Reset();
    ren.LayoutAndRender(widgets, 800, 600, ov, dl);
    const auto br = ren.FindWidgetRect("apply_btn");
    REQUIRE((!ren.InputAllowed() && br && !ren.HandlePointerDown(br->x + br->w * 0.5f, br->y + br->h * 0.5f)));

    // Hit-testing, disabled button, slider drag/clamp, focus confirm, stale generation invalidation.
    const std::array<ModWidgetNode, 5> g1{{
        {.id = "panel_a", .owner_pack = "pack_a", .generation = 1u, .kind = ModWidgetKind::Frame, .height = 160},
        {.id = "btn_ok",
         .parent_id = "panel_a",
         .owner_pack = "pack_a",
         .generation = 1u,
         .kind = ModWidgetKind::Button,
         .caption = "OK",
         .height = 36},
        {.id = "btn_dis",
         .parent_id = "panel_a",
         .owner_pack = "pack_a",
         .generation = 1u,
         .kind = ModWidgetKind::Button,
         .caption = "Disabled",
         .height = 36,
         .enabled = false},
        {.id = "slider_vol",
         .parent_id = "panel_a",
         .owner_pack = "pack_a",
         .generation = 1u,
         .kind = ModWidgetKind::Slider,
         .caption = "Vol",
         .value = 0,
         .min_value = 0,
         .max_value = 100,
         .height = 32},
        {.id = "panel_b",
         .owner_pack = "pack_b",
         .generation = 5u,
         .kind = ModWidgetKind::Button,
         .caption = "Other",
         .height = 36},
    }};
    OverlayStack ov2;
    ModGuiRenderer r2;
    dl.Reset();
    arena.Reset();
    r2.LayoutAndRender(g1, 640, 480, ov2, dl);
    const auto ok_r = r2.FindWidgetRect("btn_ok");
    const auto dis_r = r2.FindWidgetRect("btn_dis");
    const auto sl_r = r2.FindWidgetRect("slider_vol");
    REQUIRE((ok_r && dis_r && sl_r));
    const auto pointer =
        MapOverlayPointer({160 + (ok_r->x + 10) * 1.5f, (ok_r->y + 10) * 1.5f}, {160, 0, 960, 720}, {640, 480});
    REQUIRE(pointer.inside);
    const auto clk = r2.HandlePointerDown(pointer.logical.x, pointer.logical.y);
    REQUIRE((clk && clk->kind == ModWidgetEventKind::Click && clk->widget_id == "btn_ok" &&
             clk->owner_pack == "pack_a" && clk->generation == 1u && r2.IsEventCurrent(*clk)));
    CHECK_FALSE(r2.HandlePointerDown(dis_r->x + 10, dis_r->y + 10).has_value());

    const auto sd = r2.HandlePointerDown(sl_r->x + sl_r->w * 0.25f, sl_r->y + 8);
    const auto sm = r2.HandlePointerMove(sl_r->x + sl_r->w * 0.75f, sl_r->y + 200);
    const auto sc = r2.HandlePointerMove(sl_r->x + sl_r->w * 2.0f, sl_r->y + 8);
    REQUIRE((sd && sm && sc && sd->kind == ModWidgetEventKind::ValueChanged &&
             sd->numeric_value == doctest::Approx(25.0).epsilon(0.5) &&
             sm->numeric_value == doctest::Approx(75.0).epsilon(0.5) && sc->numeric_value == doctest::Approx(100.0)));
    r2.HandlePointerUp();
    CHECK((!r2.HandlePointerMove(sl_r->x + sl_r->w * 0.1f, sl_r->y + 8) &&
           r2.WidgetValue("slider_vol").value_or(-1.0) == doctest::Approx(100.0)));

    REQUIRE(r2.SetFocus("btn_ok"));
    const auto conf = r2.HandleConfirm();
    REQUIRE((conf && conf->kind == ModWidgetEventKind::Click && conf->widget_id == "btn_ok"));

    r2.InvalidateOwner("pack_a", 2u, &ov2);
    CHECK((!r2.IsOwnerCurrent("pack_a", 1u) && r2.IsOwnerCurrent("pack_a", 2u) && !r2.IsEventCurrent(*clk) &&
           !r2.IsEventCurrent(*sd) && !r2.HandlePointerDown(ok_r->x + 10, ok_r->y + 10) && !r2.HandleConfirm() &&
           !r2.FindWidgetRect("btn_ok") && r2.FindWidgetRect("panel_b") &&
           ov2.EntriesInBand(OverlayBand::ModWidgets).size() == 1u));

    dl.Reset();
    arena.Reset();
    r2.LayoutAndRender(g1, 640, 480, ov2, dl);
    CHECK((!r2.FindWidgetRect("btn_ok") && r2.FindWidgetRect("panel_b")));

    const std::array<ModWidgetNode, 1> g2{{{.id = "btn_ok_v2",
                                            .owner_pack = "pack_a",
                                            .generation = 2u,
                                            .kind = ModWidgetKind::Button,
                                            .caption = "OK v2",
                                            .height = 36}}};
    dl.Reset();
    arena.Reset();
    r2.LayoutAndRender(g2, 640, 480, ov2, dl);
    const auto v2r = r2.FindWidgetRect("btn_ok_v2");
    REQUIRE(v2r.has_value());
    const auto v2c = r2.HandlePointerDown(v2r->x + 10, v2r->y + 10);
    REQUIRE((v2c && v2c->generation == 2u && r2.IsEventCurrent(*v2c) && !r2.IsEventCurrent(*clk)));
}

TEST_CASE("ui_test: settings_registry SyncOwnedModSettings round-trip, bounds, atomicity, and removal") {
    using namespace client::settings;
    SettingsRegistry reg = SettingsRegistry::WithBuiltins();
    const usize base_n = reg.RegisteredSpecs().size();

    constexpr StrView kToml = "schema_version = 1\n[pack_alpha]\nenabled = true\nintensity = 150\ngain = 2.5\nmode = "
                              "\"turbo\"\nlegacy_flag = true\n";
    ClientSettings s{};
    Str err;
    REQUIRE_MESSAGE(ParseSettingsToml(kToml, reg, s, &err), err);
    REQUIRE(s.preserved_unknown_toml.size() == 5u);

    const std::array<ModSettingDescriptor, 5> g1{{
        {.key = "enabled", .kind = SettingKind::Bool, .default_value = false},
        {.key = "intensity", .kind = SettingKind::IntRange, .default_value = i32{50}, .min_int = 0, .max_int = 100},
        {.key = "gain", .kind = SettingKind::FloatRange, .default_value = 0.5f, .min_float = 0.0f, .max_float = 1.0f},
        {.key = "mode",
         .kind = SettingKind::Choice,
         .default_value = i32{0},
         .allowed_values = {{"normal", "Normal", 0}, {"turbo", "Turbo", 1}}},
        {.key = "legacy_flag", .kind = SettingKind::Bool, .default_value = false},
    }};
    REQUIRE((reg.SyncOwnedModSettings("pack_alpha", 1u, g1, &s) && reg.RegisteredSpecs().size() == base_n + 5u &&
             s.preserved_unknown_toml.empty()));
    CHECK((ReadSettingBool(*reg.Find("pack_alpha.enabled"), s) == true &&
           ReadSettingInt(*reg.Find("pack_alpha.intensity"), s) == 100 &&
           ReadSettingFloat(*reg.Find("pack_alpha.gain"), s).value_or(-1.0f) == doctest::Approx(1.0f) &&
           ReadSettingInt(*reg.Find("pack_alpha.mode"), s) == 1 &&
           ReadSettingBool(*reg.Find("pack_alpha.legacy_flag"), s) == true));

    const std::array<ModSettingDescriptor, 2> bad{
        {{.key = "enabled", .kind = SettingKind::Bool},
         {.key = "fullscreen", .kind = SettingKind::Bool, .section = "video"}}};
    CHECK((!reg.SyncOwnedModSettings("pack_alpha", 2u, bad, &s) && reg.RegisteredSpecs().size() == base_n + 5u &&
           reg.Find("pack_alpha.legacy_flag")->generation == 1u));

    const std::array<ModSettingDescriptor, 4> g2{{
        {.key = "enabled", .kind = SettingKind::Bool, .default_value = false},
        {.key = "intensity", .kind = SettingKind::IntRange, .default_value = i32{40}, .min_int = 0, .max_int = 80},
        {.key = "gain", .kind = SettingKind::FloatRange, .default_value = 0.5f, .min_float = 0.0f, .max_float = 1.0f},
        {.key = "mode",
         .kind = SettingKind::Choice,
         .default_value = i32{0},
         .allowed_values = {{"normal", "Normal", 0}, {"eco", "Eco", 2}}},
    }};
    REQUIRE((reg.SyncOwnedModSettings("pack_alpha", 2u, g2, &s) && reg.RegisteredSpecs().size() == base_n + 4u &&
             !reg.Find("pack_alpha.legacy_flag") && reg.Find("pack_alpha.intensity")->generation == 2u));
    CHECK((ReadSettingBool(*reg.Find("pack_alpha.enabled"), s) == true &&
           ReadSettingInt(*reg.Find("pack_alpha.intensity"), s) == 80 &&
           ReadSettingFloat(*reg.Find("pack_alpha.gain"), s).value_or(-1.0f) == doctest::Approx(1.0f) &&
           ReadSettingInt(*reg.Find("pack_alpha.mode"), s) == 0));

    ClientSettings rt{};
    REQUIRE_MESSAGE(ParseSettingsToml(SerializeSettingsToml(s, reg), reg, rt, &err), err);
    CHECK((ReadSettingBool(*reg.Find("pack_alpha.enabled"), rt) == true &&
           ReadSettingInt(*reg.Find("pack_alpha.intensity"), rt) == 80 &&
           ReadSettingInt(*reg.Find("pack_alpha.mode"), rt) == 0));

    REQUIRE(reg.SyncOwnedModSettings("pack_alpha", 3u, {}));
    CHECK((reg.RegisteredSpecs().size() == base_n && !reg.Find("pack_alpha.enabled")));
}

TEST_CASE("overlay_host: lifecycle, VFS loader, staggered teardown, and system fonts") {
    REQUIRE(OverlayHost::IsAvailable());

    // Flexbox doc, emit quads, resize, system fonts.
    OverlayHost host;
    REQUIRE((host.Initialize(1280, 720, "test_hud") && host.IsInitialized() &&
             host.MeasureTextWidth("Engine HUD Status", 16) > 0 && host.LoadDocumentFromMemory(kFlexboxDoc)));
    OverlayFrameOutput frame{};
    host.AdvanceClock(1.0 / 60.0);
    host.UpdateAndRender(frame);
    CHECK((!frame.commands.empty() && !frame.vertices.empty() && !frame.indices.empty() &&
           frame.compiled_geometry_count > 0u));

    sim::RenderFrameOutput rout{};
    EmitOverlayFrameQuads(frame, 1280, 720, 900u, rout);
    REQUIRE(
        (!rout.triangles.empty() && rout.triangles.front().layer == 900u && rout.triangles.front().has_vertex_colors));
    for (const auto& tri : rout.triangles)
        CHECK((tri.a.x >= -0.01f && tri.a.x <= 1.01f && tri.a.y >= -0.01f && tri.a.y <= 1.01f));

    host.Resize(1920, 1080);
    host.AdvanceClock(1.0 / 60.0);
    host.UpdateAndRender(frame);
    CHECK(!frame.commands.empty());
    REQUIRE(host.LoadDefaultSystemFonts());
    CHECK(
        (host.MeasureTextWidth("iii", 16) > 0 && host.MeasureTextWidth("WWW", 16) > host.MeasureTextWidth("iii", 16)));
    CHECK(host.MeasureTextWidth("Line\r\n", 16) == host.MeasureTextWidth("Line", 16));
    host.UnloadAllDocuments();
    host.Shutdown();
    CHECK_FALSE(host.IsInitialized());

    // VFS OverlayFileLoader with relative RCSS.
    bool read_css = false;
    OverlayHost vhost;
    vhost.SetFileLoader(
        {.ctx = &read_css, .read = [](void* c, StrView path, Str& out) {
             if (path == "ui/screens/hud.rml") {
                 out =
                     R"rml(<rml><head><link type="text/rcss" href="../styles/theme.rcss"/></head><body><div class="box">VFS HUD</div></body></rml>)rml";
                 return true;
             }
             if (path == "ui/styles/theme.rcss") {
                 *static_cast<bool*>(c) = true;
                 out = "body{display:flex;width:100%;height:100%;font-family:sans-serif;}.box{display:block;width:"
                       "240px;height:64px;background-color:#3060a0;}";
                 return true;
             }
             return false;
         }});
    REQUIRE((vhost.Initialize(1280, 720, "vfs_hud") && vhost.LoadDocument("ui/screens/hud.rml") && read_css));
    vhost.UpdateAndRender(frame);
    CHECK(!frame.commands.empty());
    vhost.Shutdown();

    // Multi-instance staggered teardown + re-bootstrap.
    CHECK(OverlayHost::ActiveHostCount() == 0u);
    auto ha = std::make_unique<OverlayHost>();
    auto hb = std::make_unique<OverlayHost>();
    REQUIRE((ha->Initialize(800, 600, "shared_ctx") && hb->Initialize(1024, 768, "shared_ctx") &&
             OverlayHost::ActiveHostCount() == 2u && ha->LoadDocumentFromMemory(kFlexboxDoc) &&
             hb->LoadDocumentFromMemory(kFlexboxDoc)));
    OverlayFrameOutput fa{};
    OverlayFrameOutput fb{};
    ha->UpdateAndRender(fa);
    hb->UpdateAndRender(fb);
    CHECK((!fa.commands.empty() && !fb.commands.empty()));
    ha.reset();
    CHECK((OverlayHost::ActiveHostCount() == 1u && hb->IsInitialized()));
    hb->AdvanceClock(1.0 / 60.0);
    hb->UpdateAndRender(fb);
    CHECK((!fb.commands.empty() && !fb.textures.empty()));
    hb.reset();
    CHECK(OverlayHost::ActiveHostCount() == 0u);

    OverlayHost hc;
    REQUIRE((hc.Initialize(640, 480, "reinit_ctx") && OverlayHost::ActiveHostCount() == 1u &&
             hc.LoadDocumentFromMemory(kFlexboxDoc)));
    hc.UpdateAndRender(fa);
    CHECK(!fa.commands.empty());
    hc.Shutdown();
    CHECK(OverlayHost::ActiveHostCount() == 0u);
}

std::vector<OverlayAction> ClickOverlay(OverlayHost& host, i32 y, i32 x = 12) {
    using Kind = OverlayInputEvent::Kind;
    host.ForwardInput({Kind::Move, x, y});
    host.ForwardInput({Kind::Press});
    host.ForwardInput({Kind::Release});
    return host.DrainActions();
}

void CheckChoiceRows(OverlayHost& host, OverlayFrameOutput& frame) {
    const auto count = frame.vertices.size();
    REQUIRE(count > 0u);
    host.SyncBinding("entries[0].name", "first choice");
    host.SyncBinding("entries[1].name", "second choice");
    host.UpdateAndRender(frame);
    const auto expanded = frame.vertices.size();
    REQUIRE(expanded > count);
    const auto choice = ClickOverlay(host, 100);
    REQUIRE(choice.size() == 1u);
    CHECK((choice.front().screen_id == "battle_hud" && choice.front().action_id == "choose" &&
           choice.front().value == "second choice"));
    host.SyncBinding("entries.size", "1");
    host.UpdateAndRender(frame);
    CHECK((frame.vertices.size() > count && frame.vertices.size() < expanded));
    CHECK(ClickOverlay(host, 100).empty());
    host.SyncBinding("entries.size", "0");
    host.UpdateAndRender(frame);
    CHECK(frame.vertices.size() == count);
}

TEST_CASE("overlay_host: dynamic list buttons dispatch bound indices and action ids") {
    OverlayHost host;
    host.SetFileLoader({.read = [](void*, StrView path, Str& out) {
        if (path != "ui/screens/dialogue_overlay.rml") return false;
        out = R"(<rml><head><style>
        body { margin:0; width:100%; height:100%; font-family:sans-serif; }
        button { display:block; width:90px; height:40px; tab-index:auto; }
        </style></head><body data-model="hud">
        <button data-for="choice : prompt.choices" data-action="choose" data-attr-value="it_index">{{choice}}</button>
        <button data-for="tab : settings.tabs" data-attr-id="tab.action">{{tab.title}}</button>
        </body></rml>)";
        return true;
    }});
    REQUIRE(host.Initialize(320, 200));
    REQUIRE(host.LoadDocumentHidden("ui/screens/dialogue_overlay.rml"));
    host.SyncBinding("prompt.choices[0]", "Yes");
    host.SyncBinding("prompt.choices[1]", "No");
    host.SyncTypedBinding("prompt.choices.size", ui::ViewModelValue::Int(2));
    host.SyncBinding("settings.tabs[0].action", "select-audio");
    host.SyncBinding("settings.tabs[0].title", "Audio");
    CHECK(ClickOverlay(host, 60).empty());
    host.SetScreenVisible("dialogue_overlay", true);
    OverlayFrameOutput frame;
    host.UpdateAndRender(frame);
    const auto choice = ClickOverlay(host, 60);
    REQUIRE(choice.size() == 1u);
    CHECK((choice.front().action_id == "choose" && choice.front().value == "1"));
    const auto tab = ClickOverlay(host, 100);
    REQUIRE(tab.size() == 1u);
    CHECK(tab.front().action_id == "select-audio");
    // More than one input tick can run before the next presentation.
    host.SyncBinding("settings.tabs[0].action", "select-controls");
    const auto changed = ClickOverlay(host, 100);
    REQUIRE(changed.size() == 1u);
    CHECK(changed.front().action_id == "select-controls");
    host.Resize(960, 720);
    host.UpdateAndRender(frame);
    const auto pointer = MapOverlayPointer({172, 60}, {160, 0, 960, 720}, {640, 360});
    REQUIRE(pointer.inside);
    const auto resized = ClickOverlay(host, static_cast<i32>(pointer.pixels.y), static_cast<i32>(pointer.pixels.x));
    REQUIRE(resized.size() == 1u);
    CHECK((resized.front().action_id == "choose" && resized.front().value == "1"));
}

TEST_CASE("overlay_host: a late game HUD cannot steal keyboard focus from an open menu") {
    ui::ScreenRegistry registry;
    REQUIRE(registry.Register(
        {.id = "status", .document_path = "ui/screens/status.rml", .input_mode = ui::InputRoutingMode::GameOnly}));
    OverlayHost host;
    host.SetScreenRegistry(&registry);
    host.SetFileLoader({
        .read =
            [](void*, StrView, Str& out) {
                out = R"(<rml><head><style>button { display:block; tab-index:auto; }</style></head>
                  <body><button id="first" autofocus></button><button id="second"></button></body></rml>)";
                return true;
            },
    });
    REQUIRE(host.Initialize(320, 200));
    host.SetScreenVisible("menu", true);
    REQUIRE(host.SetFocus("menu", "first"));
    using Kind = OverlayInputEvent::Kind;
    for (const auto key : {Kind::Next, Kind::Previous}) {
        host.SetScreenVisible("status", true);
        host.ForwardInput({key});
        host.ForwardInput({Kind::Confirm});
        const auto actions = host.DrainActions();
        REQUIRE(actions.size() == 1u);
        CHECK(actions.front().screen_id == "menu");
        CHECK(actions.front().action_id == (key == Kind::Next ? "second" : "first"));
        host.SetScreenVisible("status", false);
    }
}

TEST_CASE("overlay_host: only visible documents claim screens and dispatch bound actions") {
    OverlayHost host;
    host.SetFileLoader({.read = [](void*, StrView path, Str& out) {
        if (path != "ui/screens/battle_hud.rml") return false;
        out = R"(<rml><head><style>body{margin:0;width:100%;height:100%;}
            button{display:block;width:90px;height:40px;background-color:#204080;tab-index:auto;}</style></head>
            <body data-model="hud"><button autofocus id="accept" data-attr-value="selection.name"></button>
            <button data-for="row : entries" data-action="choose" data-attr-value="row.name"></button>
            </body></rml>)";
        return true;
    }});
    REQUIRE(host.Initialize(320, 200));
    host.SetScreenVisible("field_hud", true);
    CHECK(host.ReplacedScreensMask() == 0u);
    REQUIRE(host.LoadDocumentHidden("ui/screens/battle_hud.rml"));
    CHECK_FALSE(host.HasActiveDocument());
    host.SyncBinding("selection.name", "first");
    host.SetScreenVisible("battle_hud", true);
    REQUIRE(host.ReplacedScreensMask() == std::to_underlying(UiScreenBit::BattleHud));
    OverlayFrameOutput frame;
    host.UpdateAndRender(frame);
    host.SyncBinding("selection.name", "second");
    CheckChoiceRows(host, frame);
    const auto generation = host.ContentGeneration();
    host.SyncBinding("selection.name", "second");
    host.SetScreenVisible("battle_hud", true);
    host.SetDpRatio(1.0f);
    CHECK(host.ContentGeneration() == generation);
    host.SetDpRatio(2.0f);
    CHECK(host.ContentGeneration() > generation);
    const auto actions = ClickOverlay(host, 12);
    REQUIRE(actions.size() == 1u);
    CHECK((actions.front().screen_id == "battle_hud" && actions.front().action_id == "accept" &&
           actions.front().value == "second"));
    CHECK(host.DrainActions().empty());
    host.SetScreenVisible("battle_hud", false);
    host.ForwardInput({OverlayInputEvent::Kind::Confirm});
    CHECK((host.ReplacedScreensMask() == 0u && host.DrainActions().empty() && !host.HasActiveDocument()));
    host.SetScreenVisible("battle_hud", true);
    host.ForwardInput({OverlayInputEvent::Kind::Confirm});
    CHECK(host.DrainActions().size() == 1u);
    host.HideAllDocuments();
    CHECK((host.ReplacedScreensMask() == 0u && !host.HasActiveDocument()));
    host.SetScreenVisible("battle_hud", true);
    CHECK((host.ReplacedScreensMask() == std::to_underlying(UiScreenBit::BattleHud) && host.HasActiveDocument()));
    host.UnloadAllDocuments();
    CHECK(host.ReplacedScreensMask() == 0u);
    host.SetScreenVisible("battle_hud", true);
    CHECK(host.ReplacedScreensMask() == std::to_underlying(UiScreenBit::BattleHud));
}

TEST_CASE("overlay_host: idle ticks reuse geometry between scheduled updates") {
    OverlayHost host;
    REQUIRE(host.Initialize(200, 80));
    REQUIRE(host.LoadDocumentFromMemory(R"(<rml><head><style>
        body { margin: 0; width: 100%; height: 100%; }
        ui-progress { display: block; position: relative; width: 200px; height: 20px; }
        .ui-progress-trail { position: absolute; left: 0; height: 20px; background-color: #ff0000; }
        </style></head><body data-model="meter"><ui-progress data-attr-value="amount"
        data-attr-max="capacity" data-attr-meter-id="owner"></ui-progress></body></rml>)"));
    OverlayFrameOutput cache;
    const auto render = [&](f64 dt) {
        host.AdvanceClock(dt);
        sim::RenderFrameOutput frame;
        return EmitOverlayFrame(host, cache, 200, 80, true, 900u, frame);
    };
    const auto width = [&] {
        f32 right = 0.0f;
        for (const auto& vertex : cache.vertices) right = std::max(right, vertex.x);
        return right;
    };

    // The first sample has no trailing damage. Changing either the capacity or the owner starts a new pool.
    host.SyncBinding("amount", "240");
    host.SyncBinding("capacity", "960");
    host.SyncBinding("owner", "dragon");
    REQUIRE_FALSE(render(0.0));
    CHECK(width() == doctest::Approx(50.0f));
    host.SyncBinding("capacity", "100");
    host.SyncBinding("amount", "10");
    REQUIRE_FALSE(render(0.0));
    CHECK(width() == doctest::Approx(20.0f));
    host.SyncBinding("amount", "25");
    host.SyncBinding("capacity", "500");
    REQUIRE_FALSE(render(0.0));
    CHECK(width() == doctest::Approx(10.0f));
    host.SyncBinding("owner", "human");
    host.SyncBinding("amount", "0");
    REQUIRE_FALSE(render(0.0));
    CHECK(width() == doctest::Approx(0.0f));
    host.SyncBinding("capacity", "100");
    host.SyncBinding("amount", "100");
    REQUIRE_FALSE(render(0.0));
    REQUIRE(width() == doctest::Approx(200.0f));
    for (i32 tick = 0; tick < 60; ++tick) REQUIRE(render(1.0 / 60.0));
    host.SyncBinding("amount", "90");
    REQUIRE_FALSE(render(0.0));
    CHECK(width() == doctest::Approx(200.0f));
    CHECK(render(0.0));
    CHECK_FALSE(render(0.1));
    CHECK((width() > 180.0f && width() < 200.0f));
    CHECK_FALSE(render(0.1));
    CHECK(width() == doctest::Approx(180.0f));
    CHECK(render(0.1));

    host.SyncBinding("amount", "0");
    REQUIRE_FALSE(render(0.0));
    for (int i = 0; i < 24; ++i) (void)render(1.0 / 120.0);
    CHECK(width() == doctest::Approx(158.0f).epsilon(0.01));
    host.SyncBinding("capacity", "0");
    REQUIRE_FALSE(render(0.0));
    CHECK(width() == doctest::Approx(0.0f));
    host.SyncBinding("capacity", "100");
    host.SyncBinding("amount", "90");
    REQUIRE_FALSE(render(0.0));
    CHECK(width() == doctest::Approx(180.0f));

    host.SetBodyClass("reduced-motion", true);
    host.SyncBinding("amount", "50");
    CHECK_FALSE(render(0.0));
    CHECK(width() == doctest::Approx(100.0f));
    CHECK(render(0.1));

    // The text cursor requests its next update at the blink deadline.
    host.UnloadAllDocuments();
    REQUIRE(host.LoadDocumentFromMemory(
        R"(<rml><body><input type="text" autofocus style="width: 120px; height: 24px;"/></body></rml>)"));
    REQUIRE_FALSE(render(0.0));
    CHECK(render(0.1));
    CHECK_FALSE(render(0.65));
    CHECK(render(0.0));
}

TEST_CASE("overlay_host: an authored pixel grid shares the drawing and pointer transform after resize") {
    OverlayHost host;
    host.SetFileLoader({.read = [](void*, StrView, Str& out) {
        out = R"(<rml><head><style>
          body {margin:0;width:100%;height:100%;}
          button {position:absolute;display:block;width:24px;height:14px;}
          #cell {left:20px;top:15px;background-color:#ff0000;}
          #fixed {left:40px;top:30px;background-color:#00ff00;}
          </style></head><body>
          <ui-pixel-stage width="160" height="120">
            <button id="cell"/>
            <img src="game://ui/panel_tile.png" rect="48 64 16 16" style="position:absolute;left:100px;top:50px;"/>
          </ui-pixel-stage>
          <button id="fixed"/>
        </body></rml>)";
        return true;
    }});
    REQUIRE(host.Initialize(1280, 800));
    host.SetScreenVisible("battle_hud", true);
    OverlayFrameOutput frame;
    const auto click = [&](i32 x, i32 y) {
        using Kind = OverlayInputEvent::Kind;
        host.ForwardInput({Kind::Move, x, y});
        host.ForwardInput({Kind::Press});
        host.ForwardInput({Kind::Release});
        const auto actions = host.DrainActions();
        REQUIRE(actions.size() <= 1u);
        return actions.empty() ? Str{} : actions.front().action_id;
    };
    const auto verify = [&](i32 left, i32 top, i32 right) {
        host.UpdateAndRender(frame);
        REQUIRE(!frame.vertices.empty());
        auto cell =
            frame.vertices | std::views::filter([](const OverlayVertex& v) { return v.r == 255u && v.g == 0u; });
        REQUIRE(!cell.empty());
        const auto [low, high] = std::ranges::minmax(cell, {}, &OverlayVertex::x);
        CHECK(low.x == doctest::Approx(left));
        CHECK(high.x == doctest::Approx(right));
        const auto tile = std::ranges::find_if(frame.commands, [](const auto& cmd) { return cmd.texture_id != 0; });
        REQUIRE(tile != frame.commands.end());
        const auto corners = std::span{frame.vertices}.subspan(tile->vertex_offset, tile->vertex_count);
        REQUIRE(!corners.empty());
        // Restore the authored coordinates before the sampler wraps the tile.
        CHECK(std::ranges::min(corners, {}, &OverlayVertex::u).u * tile->u_scale == 3.0f);
        CHECK(std::ranges::min(corners, {}, &OverlayVertex::v).v * tile->v_scale == 4.0f);
        CHECK(click(left - 1, top + 1).empty());
        CHECK(click(left + 1, top + 1) == "cell");
        CHECK(click(right - 1, top + 1) == "cell");
        CHECK(click(right + 1, top + 1).empty());
        CHECK(click(40, 30) == "fixed");
        // The layout engine includes the right edge of a pointer target.
        CHECK(click(64, 30) == "fixed");
        CHECK(click(65, 30).empty());
    };
    verify(240, 100, 400);
    host.Resize(1920, 1080);
    verify(420, 135, 636);
}

TEST_CASE("overlay_host: glyph atlas, scissor clipping, >60Hz caching, and IOverlayHost factory/mock") {
    REQUIRE(OverlayHost::IsAvailable());
    constexpr const char* kClipped = R"rml(<rml><head><style>
body{display:block;width:400px;height:200px;margin:0;}
.clip{display:block;width:120px;height:40px;overflow:hidden;background-color:#204080;}
.txt{font-family:sans-serif;font-size:16px;color:#ffcc88;}
</style></head><body><div class="clip"><p class="txt">Real Glyph Atlas Text</p></div></body></rml>)rml";

    OverlayHost host;
    REQUIRE((host.Initialize(400, 200, "glyph_scissor_ctx") && host.LoadDocumentFromMemory(kClipped)));
    OverlayFrameOutput frame{};
    host.UpdateAndRender(frame);
    REQUIRE((!frame.commands.empty() && !frame.textures.empty()));

    bool saw_glyph = false;
    bool saw_scissor = false;
    for (const auto& cmd : frame.commands) {
        CHECK(cmd.blend_state == rhi::BlendState::PremultipliedAlpha);
        saw_scissor |= cmd.scissor.enabled;
        if (cmd.texture_id != 0u) {
            const auto* tex = frame.FindTexture(cmd.texture_id);
            REQUIRE((tex && tex->width > 1 && tex->height > 1 &&
                     tex->rgba.size() == static_cast<usize>(tex->width) * static_cast<usize>(tex->height) * 4u));
            bool has0 = false;
            bool has_nz = false;
            bool has_uv = false;
            for (usize i = 3u; i < tex->rgba.size(); i += 4u) {
                has0 |= (tex->rgba[i] == 0u);
                has_nz |= (tex->rgba[i] > 0u);
            }
            for (usize vi = 0u; vi < cmd.vertex_count; ++vi) {
                const auto& v = frame.vertices[cmd.vertex_offset + vi];
                has_uv |= (v.u > 0.0f && v.u < 1.0f && v.v > 0.0f && v.v < 1.0f);
            }
            CHECK((has0 && has_nz && has_uv));
            saw_glyph = true;
        }
    }
    CHECK((saw_glyph && saw_scissor));

    // Synthetic scissor + GPU PremultipliedAlpha preservation + texture revision/repeat/pixel_art + texel UV clipping.
    OverlayFrameOutput syn{};
    syn.textures.push_back({.id = 7u,
                            .width = 64,
                            .height = 32,
                            .revision = 9u,
                            .repeat = true,
                            .pixel_art = true,
                            .rgba = std::vector<u8>(64u * 32u * 4u, 255u)});
    syn.vertices = {{0, 0, 0, 0, 128, 64, 32, 128},
                    {200, 0, 1, 0, 128, 64, 32, 128},
                    {200, 100, 1, 1, 128, 64, 32, 128},
                    {0, 100, 0, 1, 128, 64, 32, 128}};
    syn.indices = {0, 1, 2, 0, 2, 3};
    syn.commands.push_back({.geometry_id = 1u,
                            .texture_id = 7u,
                            .scissor = {50, 25, 100, 50, true},
                            .blend_state = rhi::BlendState::PremultipliedAlpha,
                            .vertex_count = 4u,
                            .index_count = 6u});
    sim::RenderFrameOutput clip_out{};
    EmitOverlayFrameQuads(syn, 200, 100, 900u, clip_out);
    REQUIRE((clip_out.images.size() == 1u && !clip_out.triangles.empty()));
    CHECK((clip_out.images.front().asset_id == 7u && clip_out.images.front().revision == 9u &&
           clip_out.images.front().repeat && clip_out.images.front().pixel_art));
    for (const auto& t : clip_out.triangles) {
        CHECK((t.texture == 1u && t.blend == sim::BlendMode::PremultipliedAlpha &&
               t.rgba.x == doctest::Approx(128.0f / 255.0f).epsilon(0.01f) &&
               t.rgba.y == doctest::Approx(64.0f / 255.0f).epsilon(0.01f) &&
               t.rgba.z == doctest::Approx(32.0f / 255.0f).epsilon(0.01f) &&
               t.rgba.w == doctest::Approx(128.0f / 255.0f).epsilon(0.01f)));
        for (const Vec2& p : {t.a, t.b, t.c})
            CHECK((p.x >= 0.25f - 1e-4f && p.x <= 0.75f + 1e-4f && p.y >= 0.25f - 1e-4f && p.y <= 0.75f + 1e-4f));
        for (const Vec2& u : {t.uv_a, t.uv_b, t.uv_c})
            CHECK((u.x >= 16.0f - 1e-3f && u.x <= 48.0f + 1e-3f && u.y >= 8.0f - 1e-3f && u.y <= 24.0f + 1e-3f));
    }

    // >60 Hz cache hit & invalidation on focus, resize, and dirty generation.
    OverlayFrameOutput cache{};
    sim::RenderFrameOutput oa{};
    sim::RenderFrameOutput ob{};
    CHECK((!EmitOverlayFrame(host, cache, 400, 200, true, 900u, oa) && !oa.triangles.empty()));
    CHECK((EmitOverlayFrame(host, cache, 400, 200, true, 900u, ob) && ob.triangles.size() == oa.triangles.size()));
    CHECK((!EmitOverlayFrame(host, cache, 400, 200, false, 900u, ob) &&
           EmitOverlayFrame(host, cache, 400, 200, false, 900u, ob)));
    CHECK_FALSE(EmitOverlayFrame(host, cache, 800, 400, false, 900u, ob));
    host.MarkContentDirty();
    CHECK_FALSE(EmitOverlayFrame(host, cache, 800, 400, false, 900u, ob));
    host.Shutdown();

    // Factory + custom IOverlayHost mock.
    auto factory_host = CreateOverlayHost();
    REQUIRE((factory_host && factory_host->Initialize(640, 360, "factory_ctx") && factory_host->LoadDefaultDocument()));
    OverlayFrameOutput fc{};
    sim::RenderFrameOutput fo{};
    CHECK((!EmitOverlayFrame(*factory_host, fc, 640, 360, true, 900u, fo) && !fo.triangles.empty()));
    factory_host->Shutdown();

    class MockOverlayHost final : public IOverlayHost {
    public:
        void SetFileLoader(OverlayFileLoader) noexcept override {}
        bool Initialize(i32 w, i32 h, StrView) override {
            m_w = w;
            m_h = h;
            m_init = true;
            ++m_gen;
            return true;
        }
        void Shutdown() noexcept override { m_init = false; }
        bool IsInitialized() const noexcept override { return m_init; }
        void Resize(i32 w, i32 h) override {
            m_w = w;
            m_h = h;
            ++m_gen;
        }
        void SyncBinding(StrView, StrView) override {}
        void SetScreenVisible(StrView, bool) override {}
        void ForwardInput(const OverlayInputEvent&) override {}
        std::vector<OverlayAction> DrainActions() override { return {}; }
        u32 ReplacedScreensMask() const noexcept override { return 0u; }
        void AdvanceClock(f64) noexcept override {}
        void MarkContentDirty() noexcept override { ++m_gen; }
        u64 ContentGeneration() const noexcept override { return m_gen; }
        bool LoadFontFace(StrView, bool) override { return true; }
        bool LoadDefaultSystemFonts(StrView) override { return true; }
        bool LoadDocument(StrView) override { return true; }
        bool LoadDocumentFromMemory(StrView) override { return true; }
        bool LoadDefaultDocument() override { return true; }
        void UnloadAllDocuments() override {}
        i32 MeasureTextWidth(StrView t, i32) const override { return static_cast<i32>(t.size()) * 8; }
        void UpdateAndRender(OverlayFrameOutput& out) override {
            ++calls;
            out.ClearFrame();
            out.vertices = {{0, 0}, {100, 0}, {100, 50}};
            out.indices = {0, 1, 2};
            out.commands.push_back({.geometry_id = 1u, .vertex_count = 3u, .index_count = 3u});
            out.cached_viewport_width = m_w;
            out.cached_viewport_height = m_h;
            out.cached_content_generation = m_gen;
            out.valid = true;
        }
        u32 calls = 0u;

    private:
        i32 m_w = 0, m_h = 0;
        u64 m_gen = 0u;
        bool m_init = false;
    };
    MockOverlayHost mock;
    REQUIRE(mock.Initialize(320, 240, "mock"));
    OverlayFrameOutput mc{};
    sim::RenderFrameOutput mo{};
    CHECK((!EmitOverlayFrame(mock, mc, 320, 240, true, 900u, mo) && mock.calls == 1u && mo.triangles.size() == 1u));
    CHECK((EmitOverlayFrame(mock, mc, 320, 240, true, 900u, mo) && mock.calls == 1u));
    mock.MarkContentDirty();
    CHECK((!EmitOverlayFrame(mock, mc, 320, 240, true, 900u, mo) && mock.calls == 2u));
}

TEST_CASE("overlay_host: cooked chrome preserves color and alpha across redraws") {
    constexpr std::array<u8, 12> kPixels{21, 33, 95, 255, 51, 125, 255, 128, 240, 40, 2, 0};
    const auto png = core::EncodePNG(3, 1, std::as_bytes(std::span{kPixels}));
    REQUIRE(png.has_value());
    struct Tile {
        Str bytes;
        int reads{};
    } tile{Str(reinterpret_cast<const char*>(png->data()), png->size())};
    OverlayHost host;
    host.SetFileLoader({.ctx = &tile, .read = [](void* ctx, StrView path, Str& out) {
                            if (path != "legacy-cooked/ui/chrome/panel_tile.png") return false;
                            auto& asset = *static_cast<Tile*>(ctx);
                            ++asset.reads;
                            out = asset.bytes;
                            return true;
                        }});
    REQUIRE(host.Initialize(320, 200));
    REQUIRE(host.LoadDocumentFromMemory(R"(<rml><body data-model="hud">
        <img src="game://ui/panel_tile.png" data-attr-rect="glyph.bounds"/></body></rml>)"));
    host.SyncBinding("glyph.bounds", "0 0 1 1");
    OverlayFrameOutput frame;
    host.UpdateAndRender(frame);
    REQUIRE(frame.textures.size() == 1u);
    const auto& texture = frame.textures.front();
    CHECK((texture.pixel_art && texture.repeat && texture.width == 3 && texture.height == 1));
    CHECK(texture.rgba == std::vector<u8>{21, 33, 95, 255, 26, 63, 128, 128, 0, 0, 0, 0});
    const auto revision = texture.revision;
    const auto* atlas_data = texture.rgba.data();
    REQUIRE(frame.vertices.size() == 4u);
    CHECK(frame.vertices.front().u == doctest::Approx(0.0f));
    CHECK(frame.vertices[2].u == doctest::Approx(1.0f / 3.0f));
    host.SyncBinding("glyph.bounds", "1 0 1 1");
    host.UpdateAndRender(frame);
    REQUIRE(frame.vertices.size() == 4u);
    CHECK(frame.vertices.front().u == doctest::Approx(1.0f / 3.0f));
    CHECK(frame.vertices[2].u == doctest::Approx(2.0f / 3.0f));
    host.Resize(640, 400);
    host.UpdateAndRender(frame);
    REQUIRE(frame.textures.size() == 1u);
    CHECK((tile.reads == 1 && frame.textures.front().revision == revision));
    CHECK(frame.textures.front().rgba.data() == atlas_data);
    sim::RenderFrameOutput present;
    // The focus change redraws once, then the interpolated presentation reuses the frame.
    {
        ScopedOverlayDraw draw{present};
        present.images.emplace_back().asset_id = 42u;
        present.triangles.emplace_back().texture = 1u;
        draw.Emit(host, frame, {640, 400}, false, 900u);
        REQUIRE((present.images.size() == 2u && present.triangles.size() == 3u));
        draw.Emit(host, frame, {640, 400}, false, 900u);
        REQUIRE((present.images.size() == 2u && present.triangles.size() == 3u));
        const auto& image = present.images.back();
        CHECK((image.rgba.empty() && image.view.data() == std::as_bytes(std::span{atlas_data, 12u}).data()));
        CHECK((image.view.size() == 12u && image.revision == revision && image.pixel_art && image.repeat));
        CHECK(present.triangles.back().texture == 2u);
    }
    REQUIRE((present.images.size() == 1u && present.triangles.size() == 1u));
    CHECK((present.images.front().asset_id == 42u && present.triangles.front().texture == 1u));
    frame.textures.front().revision = 0u;
    frame.textures.front().rgba.front() = 0u;
    host.UpdateAndRender(frame);
    REQUIRE(frame.textures.size() == 1u);
    CHECK((frame.textures.front().revision == revision && frame.textures.front().rgba.front() == 21u));

    host.UnloadAllDocuments();
    REQUIRE(host.LoadDocumentFromMemory(R"(<rml><body>
        <img src="game://ui/panel_tile.png?tone=neutral"/></body></rml>)"));
    host.UpdateAndRender(frame);
    REQUIRE(frame.textures.size() == 1u);
    CHECK(frame.textures.front().rgba == std::vector<u8>{36, 36, 36, 255, 59, 59, 59, 128, 0, 0, 0, 0});

    host.UnloadAllDocuments();
    REQUIRE(host.LoadDocumentFromMemory(R"(<rml><body>
        <img src="game://ui/panel_tile.png?blend=half" rect="0 0 200 54" width="201" height="55"/>
        </body></rml>)"));
    host.UpdateAndRender(frame);
    REQUIRE((frame.textures.size() == 1u && frame.vertices.size() == 4u));
    CHECK(std::ranges::equal(frame.textures.front().rgba, kPixels));
    sim::RenderFrameOutput scene;
    EmitOverlayFrameQuads(frame, 640, 400, 900u, scene);
    REQUIRE((scene.images.size() == 1u && scene.triangles.size() == 2u));
    CHECK((scene.images.front().pixel_art && scene.images.front().repeat));
    CHECK((scene.images.front().view.empty() &&
           std::ranges::equal(scene.images.front().rgba, std::as_bytes(std::span{kPixels}))));
    const auto& tri = scene.triangles.front();
    CHECK((tri.blend == sim::BlendMode::Alpha && tri.rgba.w == 0.5f && tri.rgba.x == 1.0f));
    CHECK(std::max({tri.uv_a.x, tri.uv_b.x, tri.uv_c.x}) == doctest::Approx(200.0f));
    CHECK(std::max({tri.uv_a.y, tri.uv_b.y, tri.uv_c.y}) == doctest::Approx(54.0f));

    host.UnloadAllDocuments();
    REQUIRE(host.LoadDocumentFromMemory(R"(<rml><body style="width: 100vw; height: 100vh;">
        <img src="game://ui/panel_tile.png?blend=add" rect="1 0 1 1"
             style="position: absolute; left: 50%; width: 10vh; height: 10vh; opacity: 0.5;"/>
        </body></rml>)"));
    for (const auto size : {UVec2{640, 480}, UVec2{1280, 720}, UVec2{640, 480}}) {
        sim::RenderFrameOutput output;
        ScopedOverlayDraw draw{output};
        draw.Emit(host, frame, size, true, 900u);
        REQUIRE((output.images.size() == 1u && output.triangles.size() == 2u));
        CHECK(std::ranges::equal(output.images.front().view, std::as_bytes(std::span{kPixels})));
        const auto& flash = output.triangles.front();
        CHECK((flash.blend == sim::BlendMode::Additive && flash.rgba.x == 1.0f));
        CHECK(flash.rgba.w == doctest::Approx(0.5f).epsilon(0.01));
        CHECK(std::min({flash.a.x, flash.b.x, flash.c.x}) == doctest::Approx(0.5f));
        CHECK(std::max({flash.a.x, flash.b.x, flash.c.x}) ==
              doctest::Approx(0.5f + 0.1f * static_cast<float>(size.y) / static_cast<float>(size.x)));
    }
}

TEST_CASE("overlay_host: glyphs keep their texel bounds when the atlas grows during text layout") {
    OverlayHost host;
    REQUIRE(host.Initialize(1600, 480));
    REQUIRE(host.LoadDocumentFromMemory(R"(<rml><head><style>
        body { font-family: sans-serif; font-size: 112px; white-space: pre; }
        </style></head><body>ABCD
EFGHIJKLMN</body></rml>)"));
    OverlayFrameOutput frame;
    host.UpdateAndRender(frame);
    REQUIRE(frame.textures.size() == 1u);
    const auto& atlas = frame.textures.front();
    REQUIRE(atlas.width > 256);
    REQUIRE(frame.vertices.size() == 14u * 4u);
    for (usize i = 0; i < frame.vertices.size(); i += 4) {
        const auto& a = frame.vertices[i];
        const auto& c = frame.vertices[i + 2];
        CHECK((c.u - a.u) * static_cast<f32>(atlas.width) == doctest::Approx(c.x - a.x));
        CHECK((c.v - a.v) * static_cast<f32>(atlas.height) == doctest::Approx(c.y - a.y));
    }
}

TEST_CASE("overlay_host: multi-weight regular and bold faces at same size and font reload revision") {
    REQUIRE(OverlayHost::IsAvailable());
    const Str regular_font = FindSystemFont();
    REQUIRE_FALSE(regular_font.empty());

    Str bold_font{};
    std::error_code ec;
    for (const char* p :
         {"/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
          "/usr/share/fonts/TTF/Hack-Bold.ttf", "/usr/share/fonts/Adwaita/AdwaitaSans-Bold.ttf"}) {
        if (std::filesystem::exists(p, ec)) {
            bold_font = p;
            break;
        }
    }

    constexpr const char* kDualWeightDoc = R"rml(<rml><head><style>
body{display:flex;flex-direction:column;width:480px;height:160px;margin:0;}
.reg{font-family:sans-serif;font-weight:normal;font-size:18px;color:#ffffff;}
.bld{font-family:sans-serif;font-weight:bold;font-size:18px;color:#ffffff;}
</style></head><body><p class="reg">MMMMMM</p><p class="bld">MMMMMM</p></body></rml>)rml";

    OverlayHost host;
    REQUIRE(host.Initialize(480, 160, "multi_weight_ctx"));
    REQUIRE(host.LoadFontFace(regular_font, false));
    if (!bold_font.empty()) REQUIRE(host.LoadFontFace(bold_font, false));
    REQUIRE(host.LoadDocumentFromMemory(kDualWeightDoc));

    OverlayFrameOutput frame1{};
    host.UpdateAndRender(frame1);
    REQUIRE((!frame1.commands.empty() && !frame1.textures.empty()));

    // Collect distinct UV bounding boxes across textured glyph commands to verify Regular and Bold
    // at identical pixel size never collide in the glyph atlas.
    std::vector<u64> textured_cmds{};
    textured_cmds.reserve(frame1.commands.size());
    f32 first_min_u = 1.0f;
    f32 first_max_u = 0.0f;
    f32 second_min_u = 1.0f;
    f32 second_max_u = 0.0f;
    for (const auto& cmd : frame1.commands) {
        if (cmd.texture_id == 0u || cmd.vertex_count == 0u) continue;
        textured_cmds.push_back(cmd.texture_id);
        f32 min_u = 1.0f;
        f32 max_u = 0.0f;
        for (usize vi = 0u; vi < cmd.vertex_count; ++vi) {
            const auto& v = frame1.vertices[cmd.vertex_offset + vi];
            min_u = std::min(min_u, v.u);
            max_u = std::max(max_u, v.u);
        }
        if (textured_cmds.size() == 1u) {
            first_min_u = min_u;
            first_max_u = max_u;
        } else if (textured_cmds.size() == 2u) {
            second_min_u = min_u;
            second_max_u = max_u;
        }
    }
    REQUIRE(textured_cmds.size() >= 2u);
    CHECK((first_min_u != second_min_u || first_max_u != second_max_u));

    const u64 gen_before = host.ContentGeneration();
    const u64 tex_id_before = frame1.textures.front().id;
    const u64 tex_rev_before = frame1.textures.front().revision;

    // Reloading the font must bump content generation and invalidate stale atlas textures cleanly.
    REQUIRE(host.LoadFontFace(regular_font, false));
    CHECK(host.ContentGeneration() > gen_before);
    host.AdvanceClock(1.0 / 60.0);
    OverlayFrameOutput frame2{};
    host.UpdateAndRender(frame2);
    REQUIRE_FALSE(frame2.textures.empty());
    CHECK((frame2.textures.front().id != tex_id_before || frame2.textures.front().revision > tex_rev_before));
    host.Shutdown();
}

TEST_CASE("ui_test: RegisterEnhancedRootTabs and TabNavStack navigation, focus restore, and unregister fallback") {
    using namespace client::ui;
    PageRegistry registry{};
    RegisterEnhancedRootTabs(registry);

    MenuContext ctx{};
    const auto tabs = registry.Tabs(ctx);
    REQUIRE(tabs.size() == 6u);
    const std::array<StrView, 6u> expected_tabs{"play", "gameplay", "display", "audio", "controls", "system"};
    for (usize i = 0u; i < expected_tabs.size(); ++i) {
        CHECK(tabs[i]->id == expected_tabs[i]);
        CHECK(registry.FindPage(expected_tabs[i]) != nullptr);
    }

    const PageSpec* mods_page = registry.FindPage("system.mods");
    const PageSpec* store_page = registry.FindPage("system.mod_store");
    REQUIRE((mods_page != nullptr && store_page != nullptr));
    CHECK((mods_page->parent_id == "system" && mods_page->tab_id == "system"));
    CHECK((store_page->parent_id == "system" && store_page->tab_id == "system"));
    CHECK(registry.Breadcrumb("system.mods", ctx, true) == "System > Mods");

    const BuiltPage system_built = registry.BuildPage("system", ctx);
    CHECK(system_built.rows.size() == 2u);

    TabNavStack nav{};
    CHECK((nav.Empty() && nav.Current() == nullptr && !nav.Back()));

    nav.Push("system", "row_mods", 12.0f);
    nav.SaveFocus("row_mod_store", 48.0f);
    nav.Push("system.mods", "mod_alpha", 96.0f);
    REQUIRE((nav.Depth() == 2u && nav.Current() != nullptr));
    CHECK((nav.Current()->page_id == "system.mods" && nav.Current()->focused_row_id == "mod_alpha" &&
           nav.Current()->scroll_y == doctest::Approx(96.0f)));

    REQUIRE(nav.Back());
    REQUIRE((nav.Depth() == 1u && nav.Current() != nullptr));
    CHECK((nav.Current()->page_id == "system" && nav.Current()->focused_row_id == "row_mod_store" &&
           nav.Current()->scroll_y == doctest::Approx(48.0f)));
    CHECK_FALSE(nav.Back());

    // Unregistering the active child page pops back to its saved parent entry.
    nav.Push("system.mods", "mod_beta", 32.0f);
    REQUIRE(nav.OnPageUnregistered("system.mods", &registry));
    REQUIRE((nav.Depth() == 1u && nav.Current() != nullptr && nav.Current()->page_id == "system" &&
             nav.Current()->focused_row_id == "row_mod_store"));

    // Unregistering a sole active page falls back to its registered parent when available.
    registry.AddPage(PageSpec{.id = "mod.custom", .tab_id = "system", .parent_id = "system", .title = "Custom"});
    nav.Clear();
    nav.Push("mod.custom", "item_1", 10.0f);
    REQUIRE(nav.OnPageUnregistered("mod.custom", &registry));
    REQUIRE((nav.Current() != nullptr && nav.Current()->page_id == "system"));

    // Unregistering an unknown sole page falls back safely to the first root tab ("play").
    nav.Clear();
    nav.Push("mod.vanished", "item_x", 5.0f);
    REQUIRE(nav.OnPageUnregistered("mod.vanished", &registry));
    REQUIRE((nav.Current() != nullptr && nav.Current()->page_id == "play"));
}

TEST_CASE("ui_test: dynamic system.mod_store and system.mods pages backed by ModStoreService") {
    using namespace client::ui;
    using namespace client::updater;

    const auto tmp_dir = std::filesystem::temp_directory_path() / "engine-ui-mod-store-test";
    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);
    const auto mods_dir = tmp_dir / "mods";
    std::filesystem::create_directories(mods_dir, ec);

    auto make_zip = [](StrView manifest_name, StrView body) -> Str {
        const std::array<io::ZipWriteEntry, 1u> entries{{
            {.path = manifest_name,
             .data = std::as_bytes(std::span{body.data(), body.size()}),
             .compression = io::ZipCompression::Stored},
        }};
        const auto zipped = io::WriteZipBytes(entries);
        REQUIRE(zipped.has_value());
        return Str{reinterpret_cast<const core::c8*>(zipped->data()), zipped->size()};
    };

    const Str zip_ui_v1 = make_zip("pack.toml", "id = \"hd-ui\"\nname = \"HD UI\"\nversion = \"1.0.0\"\n");
    const Str zip_ui_v2 = make_zip("pack.toml", "id = \"hd-ui\"\nname = \"HD UI\"\nversion = \"2.0.0\"\n");
    const Str zip_audio =
        make_zip("mod.toml", "schema = 1\nid = \"audio-hd\"\nname = \"Audio HD\"\nversion = \"1.1.0\"\n");
    const Str pk4_classic =
        make_zip("mod.toml", "schema = 1\nid = \"classic-pk4\"\nname = \"Classic PK4\"\nversion = \"1.0.0\"\n");

    {
        std::ofstream out_ui(mods_dir / "mod-hd-ui.zip", std::ios::binary | std::ios::trunc);
        out_ui.write(zip_ui_v1.data(), static_cast<std::streamsize>(zip_ui_v1.size()));
        std::ofstream out_pk4(mods_dir / "classic-pk4.pk4", std::ios::binary | std::ios::trunc);
        out_pk4.write(pk4_classic.data(), static_cast<std::streamsize>(pk4_classic.size()));
    }

    const Str catalog_toml = std::format(
        "schema = 1\n\n"
        "[[packs]]\nid = \"hd-ui\"\nname = \"HD UI\"\ndescription = \"High-res menus\"\nversion = \"2.0.0\"\n"
        "category = \"ui\"\nurl = \"hd-ui.zip\"\nsha256 = \"{}\"\nbytes = {}\n\n"
        "[[packs]]\nid = \"audio-hd\"\nname = \"Audio HD\"\ndescription = \"Lossless tracks\"\nversion = \"1.1.0\"\n"
        "category = \"audio\"\nurl = \"audio-hd.pk4\"\nsha256 = \"{}\"\nbytes = {}\n\n"
        "[[packs]]\nid = \"classic-pk4\"\nname = \"Classic PK4\"\ndescription = \"Legacy pack\"\nversion = \"1.0.0\"\n"
        "category = \"gameplay\"\nurl = \"classic.pk4\"\nsha256 = \"{}\"\nbytes = {}\n",
        core::Sha256Hex(std::as_bytes(std::span{zip_ui_v2.data(), zip_ui_v2.size()})), zip_ui_v2.size(),
        core::Sha256Hex(std::as_bytes(std::span{zip_audio.data(), zip_audio.size()})), zip_audio.size(),
        core::Sha256Hex(std::as_bytes(std::span{pk4_classic.data(), pk4_classic.size()})), pk4_classic.size());

    const UpdateFetchFn fetch = [&](StrView url, usize) -> UpdateFetchResponse {
        UpdateFetchResponse r{};
        r.final_url = Str{url};
        r.ok = true;
        r.status_code = kHttpStatusOk;
        if (url.ends_with("catalog.toml")) {
            r.body = catalog_toml;
        } else if (url.ends_with("hd-ui.zip")) {
            r.body = zip_ui_v2;
        } else if (url.ends_with("audio-hd.pk4")) {
            r.body = zip_audio;
        } else if (url.ends_with("classic.pk4")) {
            r.body = pk4_classic;
        } else {
            r.ok = false;
            r.error = "missing";
        }
        return r;
    };

    ModStoreService service{ModStoreConfig{
        .mods_dir = mods_dir.string(),
        .catalogs = {{.url = "https://mods.example.org/catalog.toml", .allow_custom_source = true}},
        .fetch_fn = fetch,
        .allow_custom_sources = true,
    }};
    REQUIRE(service.ScanInstalled().has_value());
    REQUIRE(service.RefreshCatalogs().ok);

    class TestHost final : public IMenuHost {
    public:
        void Navigate(StrView, StrView = {}) override {}
        void Back() override {}
        void Close() override {}
        void Toast(StrView msg, bool err = false) override {
            last_toast = Str{msg};
            last_err = err;
        }
        void Confirm(StrView, std::function<void()> cb) override {
            if (cb) cb();
        }
        void ApplySetting(StrView) override {}
        void MarkModified(StrView, bool) override {}
        void ShowRestartNotice(StrView) override {}
        void Search(StrView) override {}

        Str last_toast{};
        bool last_err = false;
    };

    PageRegistry registry{};
    RegisterEnhancedRootTabs(registry);
    TestHost host{};
    MenuContext ctx{};
    ctx.host = &host;
    ctx.mod_store = &service;

    auto find_row = [](const BuiltPage& page, StrView id) -> const MenuRow* {
        const auto it = std::ranges::find(page.rows, id, &MenuRow::id);
        return it == page.rows.end() ? nullptr : &*it;
    };
    auto has_badge = [](const MenuRow& row, StrView badge) {
        return std::ranges::find(row.badges, badge) != row.badges.end();
    };

    // Build system.mod_store: verify filter, status badges, detail strings, and pick-and-choose selection.
    const BuiltPage store_page = registry.BuildPage("system.mod_store", ctx);
    const MenuRow* cat_filter = find_row(store_page, "mod_store.category");
    const MenuRow* ui_row = find_row(store_page, "mod_store.pack.hd-ui");
    const MenuRow* audio_row = find_row(store_page, "mod_store.pack.audio-hd");
    const MenuRow* pk4_row = find_row(store_page, "mod_store.pack.classic-pk4");
    const MenuRow* install_btn = find_row(store_page, "mod_store.install_selected");
    const MenuRow* update_btn = find_row(store_page, "mod_store.update_all");
    const MenuRow* refresh_btn = find_row(store_page, "mod_store.refresh");
    REQUIRE((cat_filter && ui_row && audio_row && pk4_row && install_btn && update_btn && refresh_btn));
    CHECK((cat_filter->options.size() == 4u && cat_filter->options[0] == "All"));
    CHECK((has_badge(*ui_row, "[Update]") && ui_row->detail().contains("v1.0.0 -> v2.0.0")));
    CHECK((has_badge(*audio_row, "[Available]") && audio_row->detail().contains("v1.1.0")));
    CHECK(has_badge(*pk4_row, "[Installed]"));
    CHECK((!install_btn->enabled && update_btn->enabled));

    // Category filter narrows rendered store rows.
    cat_filter->set(1); // "audio"
    const BuiltPage filtered_page = registry.BuildPage("system.mod_store", ctx);
    CHECK((find_row(filtered_page, "mod_store.pack.audio-hd") != nullptr &&
           find_row(filtered_page, "mod_store.pack.hd-ui") == nullptr));
    ctx.mod_store_category.clear();

    // Pick-and-choose toggle + Install Selected installs audio-hd cleanly.
    audio_row->set(1);
    const BuiltPage selected_page = registry.BuildPage("system.mod_store", ctx);
    const MenuRow* audio_sel = find_row(selected_page, "mod_store.pack.audio-hd");
    const MenuRow* install_enabled = find_row(selected_page, "mod_store.install_selected");
    REQUIRE((audio_sel && install_enabled && has_badge(*audio_sel, "[Selected]") && install_enabled->enabled));
    install_enabled->run();
    CHECK((!host.last_err && service.FindInstalled("audio-hd") != nullptr));

    // Update All upgrades hd-ui to v2.0.0 and Refresh Store succeeds.
    update_btn->run();
    CHECK((!host.last_err && service.FindInstalled("hd-ui")->version == "2.0.0"));
    refresh_btn->run();
    CHECK_FALSE(host.last_err);

    // Build system.mods: toggle enable/disable and uninstall a pack cleanly.
    const BuiltPage mods_page = registry.BuildPage("system.mods", ctx);
    const MenuRow* installed_pk4 = find_row(mods_page, "mods.installed.classic-pk4");
    const MenuRow* installed_audio = find_row(mods_page, "mods.installed.audio-hd");
    REQUIRE((installed_pk4 && installed_audio));
    CHECK((has_badge(*installed_pk4, "[Enabled]") && has_badge(*installed_pk4, "[PK4]")));
    installed_pk4->set(0);
    CHECK((!host.last_err && !service.FindInstalled("classic-pk4")->enabled));
    installed_audio->secondary_run();
    CHECK((!host.last_err && service.FindInstalled("audio-hd") == nullptr));

    std::filesystem::remove_all(tmp_dir, ec);
}

TEST_CASE("ui_test: layout_craft canonical skin WCAG contrast, non-stretchy solver, studio viewport, motion, and "
          "handheld legibility") {
    using namespace client::ui;

    const ThemePalette p = ResolveThemePalette();
    CHECK(p.bg_surface.z > p.bg_surface.x);
    CHECK(p.accent.x > p.accent.z);
    const auto neutral = ResolveThemePalette(UiThemePreset::Neutral);
    for (const auto& color : {
             neutral.bg_surface,
             neutral.bg_elevated,
             neutral.text_primary,
             neutral.text_secondary,
             neutral.accent,
             neutral.hairline_rgb,
             neutral.focus_pill_rgb,
         }) {
        CHECK((color.x == color.y && color.y == color.z));
    }
    for (const auto& palette : {p, neutral}) {
        for (const auto& background : {palette.bg_surface, palette.bg_elevated}) {
            CHECK(ComputeWcagContrastRatio(palette.text_primary, background) >= 4.5f);
            CHECK(ComputeWcagContrastRatio(palette.text_secondary, background) >= 4.5f);
            CHECK(ComputeWcagContrastRatio(palette.accent, background) >= 4.5f);
            CHECK(ComputeWcagContrastRatio(palette.focus_pill_rgb, background) >= 3.0f);
        }
    }

    const SurfaceStyleTokens modern = ResolveSurfaceStyle(LayoutDensityStyle::Modern);
    const SurfaceStyleTokens compact = ResolveSurfaceStyle(LayoutDensityStyle::Compact);
    CHECK((modern.hairline_px == 1.0f && modern.padding_x_px > compact.padding_x_px &&
           modern.surface_alpha == doctest::Approx(p.surface_alpha)));

    CHECK(IsHandheldViewport({1280u, 800u}, 1.0f));
    CHECK(IsHandheldViewport({1280u, 720u}, 1.0f));
    CHECK(IsHandheldViewport({2532u, 1170u}, 3.0f));
    CHECK_FALSE(IsHandheldViewport({1920u, 1080u}, 1.0f));
    CHECK_FALSE(IsHandheldViewport({3840u, 2160u}, 2.0f));

    // Legacy theme / layout config keys are silently ignored/preserved on settings TOML parse.
    {
        using namespace client::settings;
        const SettingsRegistry reg = SettingsRegistry::WithBuiltins();
        ClientSettings parsed{};
        Str err{};
        constexpr StrView kLegacyThemeToml =
            "schema_version = 1\n[ui]\ntheme = \"midnight_slate\"\nlayout_style = \"compact\"\nui_scale_percent = "
            "125\n";
        REQUIRE_MESSAGE(ParseSettingsToml(kLegacyThemeToml, reg, parsed, &err), err);
        CHECK(parsed.ui.ui_scale_percent == 125);
    }

    // 2. Non-stretchy 1:1 pixel aspect & bounded widths across 4:3, 16:10, 16:9, 21:9, and 32:9.
    const std::array<std::pair<u32, u32>, 5u> viewports{
        {{960u, 720u}, {1280u, 800u}, {1920u, 1080u}, {2560u, 1080u}, {3840u, 1080u}}};
    const NonStretchyPanelRect panel_16_9 =
        ComputeNonStretchyPanelRect(1920u, 1080u, LayoutDensityStyle::Modern, false, true);
    for (const auto& [vw, vh] : viewports) {
        const f32 fw = static_cast<f32>(vw);
        const f32 fh = static_cast<f32>(vh);
        for (const LayoutDensityStyle density : {LayoutDensityStyle::Modern, LayoutDensityStyle::Compact,
                                                 LayoutDensityStyle::Handheld, LayoutDensityStyle::Classic}) {
            const NonStretchyPanelRect panel = ComputeNonStretchyPanelRect(vw, vh, density, false, true);
            const NonStretchyPanelRect drawer = ComputeNonStretchyPanelRect(vw, vh, density, true, true);
            CHECK((panel.pixel_aspect == 1.0f && drawer.pixel_aspect == 1.0f));
            CHECK((panel.x >= fw * 0.05f - 0.01f && panel.x + panel.w <= fw * 0.95f + 0.01f &&
                   panel.y >= fh * 0.05f - 0.01f && panel.y + panel.h <= fh * 0.95f + 0.01f));
            CHECK((drawer.x >= fw * 0.05f - 0.01f && drawer.x + drawer.w <= fw * 0.95f + 0.01f &&
                   drawer.w <= fw * 0.27f + 0.01f));
        }
    }
    const NonStretchyPanelRect panel_21_9 =
        ComputeNonStretchyPanelRect(2560u, 1080u, LayoutDensityStyle::Modern, false, true);
    const NonStretchyPanelRect panel_32_9 =
        ComputeNonStretchyPanelRect(3840u, 1080u, LayoutDensityStyle::Modern, false, true);
    CHECK((panel_21_9.w == doctest::Approx(panel_16_9.w) && panel_32_9.w == doctest::Approx(panel_16_9.w)));

    // 3. Studio viewport area >= 55% at 1920x1080 across all non-focus tiers, and 100% in focus mode.
    for (const StudioDisclosureTier tier :
         {StudioDisclosureTier::Beginner, StudioDisclosureTier::Creator, StudioDisclosureTier::Engineer}) {
        const StudioViewportMetrics norm = ComputeStudioViewportLayout(1920u, 1080u, tier, false);
        const StudioViewportMetrics focus = ComputeStudioViewportLayout(1920u, 1080u, tier, true);
        CHECK((norm.area_ratio >= 0.55f && norm.pixel_aspect == 1.0f));
        CHECK((focus.area_ratio == doctest::Approx(1.0f) && focus.viewport_w == doctest::Approx(1920.0f) &&
               focus.viewport_h == doctest::Approx(1080.0f) && focus.pixel_aspect == 1.0f));
    }

    // 4. Motion timing profiles <= 100 ms, interruptible, and reduced_motion forces 0 ms.
    for (const MotionFeelProfile profile :
         {MotionFeelProfile::Instant, MotionFeelProfile::Crisp, MotionFeelProfile::Fluid}) {
        const MotionTimingSpec active = ResolveMotionTiming(profile, false);
        const MotionTimingSpec reduced = ResolveMotionTiming(profile, true);
        CHECK((active.transition_ms <= 100.0f && active.hover_ms <= 100.0f && active.focus_ring_ms <= 100.0f &&
               active.interruptible));
        CHECK((reduced.transition_ms == 0.0f && reduced.hover_ms == 0.0f && reduced.focus_ring_ms == 0.0f &&
               reduced.interruptible));
    }
    CHECK((ResolveMotionTiming(MotionFeelProfile::Instant, false).transition_ms == 0.0f &&
           ResolveMotionTiming(MotionFeelProfile::Crisp, false).transition_ms == doctest::Approx(65.0f) &&
           ResolveMotionTiming(MotionFeelProfile::Fluid, false).transition_ms == doctest::Approx(95.0f)));

    // 5. 8-slot StudioPreviewCompare wipe/blink/split/GPU-ms telemetry.
    StudioPreviewCompare cmp{};
    CHECK((cmp.Mode() == StudioCompareMode::Off && cmp.WipeRatio() == doctest::Approx(0.5f) && !cmp.BlinkShowingB()));
    cmp.SetMode(StudioCompareMode::Wipe);
    cmp.SetWipeRatio(0.01f);
    CHECK(cmp.WipeRatio() == doctest::Approx(0.05f));
    cmp.SetWipeRatio(0.99f);
    CHECK(cmp.WipeRatio() == doctest::Approx(0.95f));
    cmp.SetMode(StudioCompareMode::Blink);
    cmp.ToggleBlink();
    CHECK(cmp.BlinkShowingB());
    cmp.ToggleBlink();
    CHECK_FALSE(cmp.BlinkShowingB());
    cmp.SetMode(StudioCompareMode::SplitLocked);
    CHECK(cmp.Mode() == StudioCompareMode::SplitLocked);

    for (usize i = 0u; i < StudioPreviewCompare::kSnapshotSlotCount; ++i) {
        REQUIRE(cmp.CaptureSnapshot(i, "Preset", 100u + i, 1.5f + static_cast<f32>(i) * 0.25f));
        const auto* slot = cmp.Slot(i);
        REQUIRE((slot != nullptr && slot->occupied && slot->settings_hash == 100u + i));
    }
    CHECK_FALSE(cmp.CaptureSnapshot(StudioPreviewCompare::kSnapshotSlotCount, "Overflow", 0u, 1.0f));
    CHECK(cmp.Slot(StudioPreviewCompare::kSnapshotSlotCount) == nullptr);
    REQUIRE(cmp.SelectCompareSlots(2u, 7u));
    CHECK((cmp.SelectedSlotA() == 2u && cmp.SelectedSlotB() == 7u));
    CHECK_FALSE(cmp.SelectCompareSlots(0u, StudioPreviewCompare::kSnapshotSlotCount));
    cmp.SetLiveGpuMs(4.25f);
    CHECK(cmp.LiveGpuMs() == doctest::Approx(4.25f));
    cmp.SetLiveGpuMs(-1.0f);
    CHECK(cmp.LiveGpuMs() == 0.0f);

    // 6. Strict 3-tier resolution independence (game_res != platform_res != client_res).
    const ResolutionSpaces deck_low =
        ResolveResolutionSpaces({320u, 240u}, {1280u, 800u}, 1.0f, LayoutDensityStyle::Handheld);
    const ResolutionSpaces deck_hi =
        ResolveResolutionSpaces({3840u, 2160u}, {1280u, 800u}, 1.0f, LayoutDensityStyle::Handheld);
    CHECK((deck_low.platform_res == deck_hi.platform_res &&
           deck_low.client_res.x == doctest::Approx(deck_hi.client_res.x) &&
           deck_low.client_res.y == doctest::Approx(deck_hi.client_res.y) &&
           deck_low.dp_ratio == doctest::Approx(deck_hi.dp_ratio) &&
           deck_low.body_font_px == doctest::Approx(deck_hi.body_font_px)));
    CHECK((deck_low.body_font_px >= 18.0f && deck_low.pixel_aspect == doctest::Approx(1.0f)));

    const ResolutionSpaces uhd =
        ResolveResolutionSpaces({640u, 480u}, {3840u, 2160u}, 2.0f, LayoutDensityStyle::Modern);
    CHECK((uhd.client_res.x == doctest::Approx(1920.0f) && uhd.client_res.y == doctest::Approx(1080.0f) &&
           uhd.dp_ratio == doctest::Approx(2.0f) && uhd.body_font_px >= 18.0f &&
           uhd.pixel_aspect == doctest::Approx(1.0f)));

    const ResolutionSpaces retina =
        ResolveResolutionSpaces({320u, 240u}, {2532u, 1170u}, 3.0f, LayoutDensityStyle::Modern);
    CHECK((retina.client_res.x == doctest::Approx(844.0f) && retina.client_res.y == doctest::Approx(390.0f) &&
           retina.dp_ratio == doctest::Approx(3.0f) && retina.pixel_aspect == doctest::Approx(1.0f)));

    const ResolutionSpaces clamped_low =
        ResolveResolutionSpaces({320u, 240u}, {1920u, 1080u}, 0.5f, LayoutDensityStyle::Modern, 0.5f);
    CHECK(clamped_low.dp_ratio == doctest::Approx(0.75f));

    // 7. Single-authority UI exclusivity + zero-pixel bypass in Vanilla/Classic or when inactive.
    constexpr u32 kBattleHudBit = std::to_underlying(UiScreenBit::BattleHud);
    CHECK(client::ShouldRenderOverlayHost(true, true, false, false));
    CHECK_FALSE(client::ShouldRenderOverlayHost(true, false, false, false));
    CHECK_FALSE(client::ShouldRenderOverlayHost(true, true, true, false));
    CHECK_FALSE(client::ShouldRenderOverlayHost(true, true, false, true));
    CHECK_FALSE(client::ShouldRenderNativeUiScreen(kBattleHudBit, kBattleHudBit, false));
    CHECK(client::ShouldRenderNativeUiScreen(kBattleHudBit, kBattleHudBit, true));
    CHECK(client::ShouldRenderNativeUiScreen(0u, kBattleHudBit, false));

    // 8. Canonical game://ui/* procedural chrome fallback (transparent 9-slice center, repeat + pixel_art flags) +
    //    automatic layout-handheld body class.
    if (OverlayHost::IsAvailable()) {
        constexpr const char* kChromeDoc = R"rml(<rml><head><style>
@spritesheet skin-frame {
    src: game://ui/window_frame_9slice.png;
    frame-outer: 0px 0px 40px 40px;
    frame-inner: 16px 16px 8px 8px;
}
body { display: block; width: 100%; height: 100%; margin: 0; font-family: sans-serif; font-size: 16dp; }
body.layout-handheld { font-size: 18dp; }
.ui-window {
    display: block;
    width: 128dp;
    height: 64dp;
    decorator: image(game://ui/panel_tile.png repeat) padding-box,
               ninepatch(frame-outer, frame-inner) border-box;
}
</style></head><body><div class="ui-window"><span>Skin</span></div></body></rml>)rml";

        OverlayHost chrome_host;
        REQUIRE((chrome_host.Initialize(1280, 800, "chrome_fallback_ctx") &&
                 chrome_host.LoadDocumentFromMemory(kChromeDoc)));
        chrome_host.SetDpRatio(0.5f);
        const u64 gen_at_min = chrome_host.ContentGeneration();
        chrome_host.SetDpRatio(0.75f);
        CHECK(chrome_host.ContentGeneration() == gen_at_min);
        OverlayFrameOutput cframe{};
        chrome_host.UpdateAndRender(cframe);
        REQUIRE((!cframe.commands.empty() && !cframe.textures.empty()));
        bool saw_frame_tex = false;
        bool saw_tile_tex = false;
        for (const auto& tex : cframe.textures) {
            if (tex.width == 40 && tex.height == 40) {
                saw_frame_tex = true;
                CHECK((tex.pixel_art && !tex.repeat));
                // Center pixel (20, 20) must be transparent so panel_tile renders underneath.
                const usize center_alpha = (20u * 40u + 20u) * 4u + 3u;
                REQUIRE(center_alpha < tex.rgba.size());
                CHECK(tex.rgba[center_alpha] == 0u);
            }
            if (tex.width == 16 && tex.height == 16) {
                saw_tile_tex = true;
                CHECK((tex.pixel_art && tex.repeat));
            }
        }
        CHECK((saw_frame_tex && saw_tile_tex));
        for (const auto& v : cframe.vertices) {
            CHECK((v.u >= -1e-3f && v.u <= 1.0f + 1e-3f && v.v >= -1e-3f && v.v <= 1.0f + 1e-3f));
        }
        chrome_host.Resize(1920, 1080);
        chrome_host.UpdateAndRender(cframe);
        CHECK(!cframe.commands.empty());
        chrome_host.Shutdown();

        // 9. Guarded percentage bar binding evaluates "100" as 100% width (not falsy bool -> 0%).
        constexpr const char* kBarDoc = R"rml(<rml><head><style>
body { display: block; width: 200px; height: 40px; margin: 0; }
.track { display: block; width: 200px; height: 12px; }
.fill { display: block; height: 100%; min-height: 10px; background-color: #3ec46dff; }
</style></head><body data-model="bar_m"><div class="track"><div class="fill" data-style-width="(bar.pct != '' ? bar.pct : '0') + '%'"></div></div></body></rml>)rml";
        OverlayHost bar_host;
        REQUIRE((bar_host.Initialize(200, 40, "bar_ctx") && bar_host.LoadDocumentFromMemory(kBarDoc)));
        OverlayFrameOutput bf0{};
        bar_host.UpdateAndRender(bf0);
        const usize verts_at_zero = bf0.vertices.size();
        bar_host.SyncBinding("bar.pct", "100");
        OverlayFrameOutput bf100{};
        bar_host.UpdateAndRender(bf100);
        CHECK(bf100.vertices.size() > verts_at_zero);
        f32 max_fill_x = 0.0f;
        for (const auto& v : bf100.vertices) max_fill_x = std::max(max_fill_x, v.x);
        CHECK(max_fill_x >= 190.0f);
        bar_host.Shutdown();
    }
}

TEST_CASE("settings: follow nested links, step back once and compare live menu size without rolling back edits") {
    using namespace client::ui;
    settings::ClientSettings live{};
    const core::UVec2 viewport{1280u, 800u};
    UiSettingsController controller;
    settings::DisplayPreviewSession preview;
    StudioPreviewCompare compare;
    controller.Initialize(&live, viewport, true, false);
    const auto send = [&](Str id, Str value = {}) {
        return controller.HandleAction({.action_id = std::move(id), .value = std::move(value)}, preview, compare,
                                       viewport);
    };
    const auto& stack = controller.NavStack();
    REQUIRE(send("tab-system").handled);
    REQUIRE(stack.Current()->page_id == "system");
    REQUIRE(send("settings-row-activate", "0").handled);
    REQUIRE(stack.Current()->page_id == "system.accessibility");
    CHECK_FALSE(send("settings-back").close_requested);
    REQUIRE(stack.Current()->page_id == "system");
    REQUIRE(send("settings-row-activate", "1").handled);
    REQUIRE(stack.Current()->page_id == "system.mods");
    REQUIRE(send("settings-row-activate", "0").handled);
    REQUIRE(stack.Current()->page_id == "system.mod_store");
    CHECK_FALSE(send("settings-back").close_requested);
    CHECK(stack.Current()->page_id == "system.mods");
    CHECK_FALSE(send("settings-back").close_requested);
    CHECK(stack.Current()->page_id == "system");
    CHECK(send("settings-back").close_requested);

    REQUIRE(send("tab-display").handled);
    CHECK_FALSE(preview.Active());
    const auto original = live.ui.ui_scale_percent;
    REQUIRE(send("settings-row-inc", "1").settings_changed);
    REQUIRE(live.ui.ui_scale_percent > original);
    const auto adjusted = live.ui.ui_scale_percent;
    MenuContext context{};
    const auto page = controller.Registry().BuildPage("display", context);
    const auto row = std::ranges::find(page.rows, "preview-compare", &MenuRow::id);
    REQUIRE(row != page.rows.end());
    const auto index = std::to_string(row - page.rows.begin());
    REQUIRE(send("settings-row-activate", index).settings_changed);
    CHECK((preview.CompareHeld() && compare.BlinkShowingB()));
    CHECK(preview.EffectiveSettings().ui.ui_scale_percent == original);
    REQUIRE(send("settings-row-activate", index).settings_changed);
    CHECK_FALSE(preview.CompareHeld());
    CHECK(preview.EffectiveSettings().ui.ui_scale_percent == adjusted);
    REQUIRE(send("settings-row-activate", index).handled);
    REQUIRE(send("tab-audio").handled);
    CHECK_FALSE(preview.Active());
    CHECK(live.ui.ui_scale_percent == adjusted);
    const auto volume = live.audio.volume;
    REQUIRE(send("settings-row-dec", "0").settings_changed);
    CHECK(send("settings-back").close_requested);
    CHECK(live.audio.volume < volume);
    CHECK(live.ui.ui_scale_percent == adjusted);
    controller.Initialize(&live, viewport, true, true);
    CHECK_FALSE(send("settings-row-activate", index).settings_changed);
    CHECK_FALSE(preview.Active());
    CHECK_FALSE(send("settings-row-activate", "0").backend_toggled);
}

TEST_CASE("ViewModelStore, ScreenRegistry, ComponentRegistry, UiRouter, and UiSettingsController") {
    using namespace client::ui;

    // 1. ViewModelStore typed scalars, nested paths, arrays, and dirty-root coalescing.
    ViewModelStore store;
    CHECK(store.Set("hud.area_name", ViewModelValue::Text("Sanctuary")));
    CHECK(store.Set("hud.gold", ViewModelValue::Int(1250)));
    CHECK(store.Set("hud.alert", ViewModelValue::Bool(true)));
    CHECK(store.Set("party[0].hp", ViewModelValue::Int(84)));
    CHECK(store.Set("party[1].hp", ViewModelValue::Int(42)));
    CHECK_FALSE(store.Set("hud.gold", ViewModelValue::Int(1250))); // idempotent write

    const auto dirty = store.ConsumeDirtyRoots();
    CHECK(dirty.size() == 2u);
    CHECK(store.ConsumeDirtyRoots().empty());

    const auto* hud_root = store.RootField("hud");
    REQUIRE(hud_root != nullptr);
    const auto* area_node = hud_root->FindField("area_name");
    REQUIRE(area_node != nullptr);
    CHECK(area_node->value.ToString() == "Sanctuary");
    const auto* party_root = store.RootField("party");
    REQUIRE(party_root != nullptr);
    CHECK(party_root->rows.size() == 2u);
    const auto* hp1 = party_root->rows[1].FindField("hp");
    REQUIRE(hp1 != nullptr);
    CHECK(hp1->value.integer == 42);

    // 2. ScreenRegistry manifest parsing and bitmask mapping.
    ScreenRegistry screens;
    constexpr const char* kManifest = R"toml(
[[screens]]
id = "hud_main"
document = "ui/screens/hud.rml"
band = "base_hud"
role = "hud"
input_mode = "game_only"
native_policy = "coexist"
focus_policy = "remember"
default_focus_id = "hud-btn"
screen_bit = 0
pause_world_input = false
cancel_closes = false

[[screens]]
id = "pause_modal"
document = "ui/screens/pause.rml"
band = "menus"
role = "modal"
input_mode = "ui_only"
native_policy = "replace"
focus_policy = "remember"
default_focus_id = "pause-resume"
screen_bit = 6
pause_world_input = true
cancel_closes = true
)toml";
    Str manifest_err{};
    REQUIRE(screens.LoadManifestToml(kManifest, kBuiltinOverlayOwnerPackId, kBuiltinOverlayGeneration, &manifest_err));
    CHECK(screens.Count() == 2u);
    const auto* pause_desc = screens.Find("pause_modal");
    REQUIRE(pause_desc != nullptr);
    CHECK(pause_desc->band == OverlayBand::Menus);
    CHECK(pause_desc->role == ScreenRole::Modal);
    CHECK(pause_desc->input_mode == InputRoutingMode::UiOnly);
    CHECK(pause_desc->native_policy == NativeUiPolicy::ReplaceNativeUi);
    CHECK(pause_desc->pause_world_input);
    CHECK(pause_desc->cancel_closes);
    CHECK(screens.MaskForScreen("pause_modal") == (1u << 6u));

    // 3. ComponentRegistry expansion with props, defaults, <slot />, XML escaping, and cycle guard.
    ComponentRegistry comps;
    REQUIRE(comps.RegisterFromMarkup(
        "card",
        R"rml(<component name="card"><div class="card" title="{{prop.title|Untitled}}"><slot /></div></component>)rml"));
    REQUIRE(comps.RegisterFromMarkup("loop_a", R"rml(<component name="loop_a"><ui-loop-b /></component>)rml"));
    REQUIRE(comps.RegisterFromMarkup("loop_b", R"rml(<component name="loop_b"><ui-loop-a /></component>)rml"));
    const Str expanded = comps.ExpandMarkup(R"rml(<ui-card title="A & B"><span>Body</span></ui-card>)rml");
    CHECK(expanded.find("title=\"A &amp; B\"") != Str::npos);
    CHECK(expanded.find("<span>Body</span>") != Str::npos);
    const Str cycled = comps.ExpandMarkup("<ui-loop-a />", 4u);
    CHECK(!cycled.empty());

    // 4. UiRouter activatable stack, focus memory, cancel-pop, and UiOnly input consumption.
    UiRouter router;
    router.BindRegistry(&screens);
    CHECK(router.PushScreen("hud_main"));
    auto route = router.EvaluateInputRouting();
    CHECK_FALSE(route.consume_gameplay_input);
    CHECK_FALSE(route.cancel_pops_top);

    CHECK(router.PushScreen("pause_modal"));
    route = router.EvaluateInputRouting();
    CHECK(route.consume_gameplay_input);
    CHECK(route.cancel_pops_top);
    CHECK(route.focused_screen_id == "pause_modal");

    // Cancel pops pause_modal and restores hud_main without locking out input.
    const auto popped = router.PopTopCancelable();
    REQUIRE(popped.has_value());
    CHECK(*popped == "pause_modal");
    CHECK_FALSE(router.IsScreenActive("pause_modal"));
    CHECK(router.IsScreenActive("hud_main"));

    // 5. Changing tabs must not leave a preview that rolls back unrelated settings on close.
    settings::ClientSettings client_cfg{};
    settings::DisplayPreviewSession preview{};
    StudioPreviewCompare compare{};
    const core::UVec2 vp{1280u, 720u};
    UiSettingsController settings_ctrl;
    settings_ctrl.Initialize(&client_cfg, vp, true, false);
    CHECK(settings_ctrl.HandleAction(OverlayAction{.action_id = "tab-display"}, preview, compare, vp).handled);
    CHECK_FALSE(preview.Active());
    CHECK(settings_ctrl.DocumentUiEnabled());
    CHECK(settings_ctrl
              .HandleAction(OverlayAction{.action_id = "settings-row-activate", .value = "3"}, preview, compare, vp)
              .settings_changed);
    CHECK_FALSE(client_cfg.video.precise_geometry);
    CHECK(settings_ctrl
              .HandleAction(OverlayAction{.action_id = "settings-row-activate", .value = "4"}, preview, compare, vp)
              .settings_changed);
    CHECK(client_cfg.video.FxaaEnabled());
    CHECK(client_cfg.video.camera_lock);
    CHECK(settings_ctrl
              .HandleAction(OverlayAction{.action_id = "settings-row-activate", .value = "5"}, preview, compare, vp)
              .settings_changed);
    CHECK_FALSE(client_cfg.video.camera_lock);
    CHECK(settings_ctrl.HandleAction(OverlayAction{.action_id = "tab-audio"}, preview, compare, vp).handled);
    const auto volume = client_cfg.audio.volume;
    CHECK(settings_ctrl.HandleAction(OverlayAction{.action_id = "settings-row-dec", .value = "0"}, preview, compare, vp)
              .settings_changed);
    CHECK(client_cfg.audio.volume < volume);
    CHECK(
        settings_ctrl.HandleAction(OverlayAction{.action_id = "settings-close"}, preview, compare, vp).close_requested);
    CHECK_FALSE(preview.Active());
    CHECK(settings_ctrl.HandleAction(OverlayAction{.action_id = "tab-controls"}, preview, compare, vp).handled);
    CHECK(settings_ctrl.HandleAction(OverlayAction{.action_id = "settings-row-dec", .value = "0"}, preview, compare, vp)
              .settings_changed);
    CHECK(client_cfg.gameplay.fast_forward_speed == settings::kDefaultFastForwardSpeed - 1u);
    for (const auto* row : {"1", "2"})
        REQUIRE(settings_ctrl
                    .HandleAction(OverlayAction{.action_id = "settings-row-inc", .value = row}, preview, compare, vp)
                    .settings_changed);
    CHECK(client_cfg.gameplay.classic_controls);
    CHECK(client_cfg.gameplay.swap_confirm_cancel);
    CHECK(settings_ctrl.HandleAction(OverlayAction{.action_id = "tab-system"}, preview, compare, vp).handled);
    REQUIRE(settings_ctrl
                .HandleAction(OverlayAction{.action_id = "settings-row-activate", .value = "0"}, preview, compare, vp)
                .handled);
    REQUIRE(settings_ctrl.NavStack().Current()->page_id == "system.accessibility");
    const auto activate = [&](Str row) {
        REQUIRE(settings_ctrl
                    .HandleAction(OverlayAction{.action_id = "settings-row-activate", .value = std::move(row)}, preview,
                                  compare, vp)
                    .settings_changed);
    };
    activate("2");
    CHECK(client_cfg.ui.flash_reduction);
    CHECK_FALSE(client_cfg.ui.neutral_theme);
    activate("3");
    CHECK(client_cfg.ui.neutral_theme);
    activate("3");
    CHECK_FALSE(client_cfg.ui.neutral_theme);
    CHECK(settings_ctrl.HandleAction(OverlayAction{.action_id = "settings-backend-switch"}, preview, compare, vp)
              .backend_toggled);
    CHECK_FALSE(settings_ctrl.DocumentUiEnabled());
    CHECK(settings_ctrl.HandleAction(OverlayAction{.action_id = "settings-high-contrast"}, preview, compare, vp)
              .settings_changed);
    CHECK(settings_ctrl.HighContrastEnabled());
    CHECK(settings_ctrl.HandleAction(OverlayAction{.action_id = "settings-reduced-motion"}, preview, compare, vp)
              .settings_changed);
    CHECK(settings_ctrl.ReducedMotionEnabled());
    CHECK(settings_ctrl.HandleAction(OverlayAction{.action_id = "settings-safe-clamp"}, preview, compare, vp)
              .settings_changed);
    CHECK(settings_ctrl.SafeClamp16x9Enabled());

    // 5b. Save Sharing subpage: scope/card/slot selection, QR pagination, and offline clipboard callbacks.
    i32 export_clip_calls = 0;
    i32 import_clip_calls = 0;
    SaveShareRequest last_req{};
    settings_ctrl.SetSaveShareActions(SaveShareActions{
        .export_clipboard =
            [&](const SaveShareRequest& req) {
                ++export_clip_calls;
                last_req = req;
                settings_ctrl.SetQrPreview("memory_card_bundle", {"P1:1/2:abcd1234:chunk1", "P1:2/2:abcd1234:chunk2"});
            },
        .import_clipboard =
            [&](const SaveShareRequest& req) {
                ++import_clip_calls;
                last_req = req;
            },
    });
    REQUIRE(settings_ctrl.HandleAction(OverlayAction{.action_id = "tab-system"}, preview, compare, vp).handled);
    REQUIRE(settings_ctrl
                .HandleAction(OverlayAction{.action_id = "settings-row-activate", .value = "3"}, preview, compare, vp)
                .handled);
    REQUIRE(settings_ctrl.NavStack().Current() != nullptr);
    CHECK(settings_ctrl.NavStack().Current()->page_id == "system.saves");
    // Row 0 = scope (default MemoryCard=1 -> inc -> AllMemoryCards=2), Row 1 = card (0 -> 1), Row 2 = slot (0 -> 1).
    CHECK(settings_ctrl.HandleAction(OverlayAction{.action_id = "settings-row-inc", .value = "0"}, preview, compare, vp)
              .settings_changed);
    CHECK(settings_ctrl.HandleAction(OverlayAction{.action_id = "settings-row-inc", .value = "1"}, preview, compare, vp)
              .settings_changed);
    CHECK(settings_ctrl.HandleAction(OverlayAction{.action_id = "settings-row-inc", .value = "2"}, preview, compare, vp)
              .settings_changed);
    // Row 3 = copy string & QR, Row 4 = QR page (inc to page 2), Row 5 = import from clipboard.
    CHECK(settings_ctrl
              .HandleAction(OverlayAction{.action_id = "settings-row-activate", .value = "3"}, preview, compare, vp)
              .handled);
    CHECK((settings_ctrl.QrPreview().pages.size() == 2u && settings_ctrl.QrPreview().page_index == 0 &&
           settings_ctrl.CurrentQrPayload() == "P1:1/2:abcd1234:chunk1"));
    CHECK(settings_ctrl.HandleAction(OverlayAction{.action_id = "settings-row-inc", .value = "4"}, preview, compare, vp)
              .settings_changed);
    CHECK((settings_ctrl.QrPreview().page_index == 1 && settings_ctrl.CurrentQrPayload() == "P1:2/2:abcd1234:chunk2"));
    CHECK(settings_ctrl
              .HandleAction(OverlayAction{.action_id = "settings-row-activate", .value = "5"}, preview, compare, vp)
              .handled);
    CHECK((export_clip_calls == 1 && import_clip_calls == 1));
    CHECK(
        (last_req.scope == SaveShareScope::AllMemoryCards && last_req.card_index == 1u && last_req.slot_1based == 1u));

    // 6. Custom widget primitives (<ui-progress>, <ui-glyph>, <ui-focus-scope>) & pipe transforms.
    if (OverlayHost::IsAvailable()) {
        constexpr const char* kWidgetDoc = R"rml(<rml><head><style>
body { display: block; width: 100%; height: 100%; margin: 0; font-family: sans-serif; font-size: 16dp; }
ui-focus-scope { display: block; width: 320dp; padding: 8dp; }
ui-progress { display: block; position: relative; width: 200dp; height: 14dp; background-color: #112244ff; }
ui-progress .ui-progress-trail { position: absolute; left: 0dp; top: 0dp; bottom: 0dp; background-color: #e69f00ff; }
ui-progress .ui-progress-fill { position: absolute; left: 0dp; top: 0dp; bottom: 0dp; background-color: #3ec46dff; }
ui-glyph { display: inline-block; min-width: 24dp; padding: 2dp 4dp; background-color: #ffe680ff; color: #081230ff; }
</style></head><body data-model="widget_m">
<ui-focus-scope id="scope-root">
    <ui-progress id="hp-meter" data-attr-value="hero.hp" data-attr-max="hero.max_hp"></ui-progress>
    <ui-glyph id="confirm-glyph" action="confirm"></ui-glyph>
    <span id="gold-txt">{{hero.gold | comma}}</span>
    <span id="clock-txt">{{hero.clock | clock}}</span>
</ui-focus-scope>
</body></rml>)rml";

        OverlayHost host;
        host.SetComponentRegistry(&comps);
        REQUIRE((host.Initialize(1920, 1080, "widgets_ctx") && host.LoadDocumentFromMemory(kWidgetDoc)));
        host.SetInputGlyphFamily(static_cast<u8>(sim::InputGlyphFamily::DualSymbols));
        host.SyncTypedBinding("hero.hp", ViewModelValue::Int(20));
        host.SyncTypedBinding("hero.max_hp", ViewModelValue::Int(100));
        host.SyncTypedBinding("hero.gold", ViewModelValue::Int(123456));
        host.SyncTypedBinding("hero.clock", ViewModelValue::Int(3665));

        OverlayFrameOutput f1080{};
        host.UpdateAndRender(f1080);
        CHECK(!f1080.commands.empty());

        host.Resize(1280, 800);
        host.SetBodyClass("high-contrast", true);
        host.SetBodyClass("reduced-motion", true);
        host.SetInputGlyphFamily(static_cast<u8>(sim::InputGlyphFamily::Xbox));
        OverlayFrameOutput f800{};
        host.UpdateAndRender(f800);
        CHECK(!f800.commands.empty());
        host.Shutdown();
    }
}

} // namespace
