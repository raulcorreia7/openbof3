#pragma once

#include <openbof3/sdk/host_bridge.hpp>

namespace bof3 {

using namespace engine::types;

// Ordering of decoded artwork shared by the adapter and the presentation layer.
enum class UiArt : u16 {
    Mural = 0,
    Numeral = 1,
    Wordmark = 2,
    Copyright = 3,
    NewGame = 4,
    LoadGame = 5,
    Cursor = 6,
    Window = 7,
    Latin = 8,
    Portraits = 9,
    FishCards = Portraits + 7,
    Fish = FishCards + 23,
    Lures = Fish + 23 * 4,
    Angler = Lures + 18 * 4,
    Fairies = Angler + 7,
    Chef = Fairies + 7 * 6,
    Shisu = Chef + 1,
    Cards = Shisu + 3,
    Jobs = Cards + 10,
    Commands = Jobs + 13,
    Night = Commands + 14,
    Dunes = Night + 1,
    Traveler = Dunes + 1,
    Well = Traveler + 6,
    Chrysm = Well + 5,
    Cage = Chrysm + 1,
    Car = Cage + 1,
    FrameCorners = Car + 1,
    FrameEdges = FrameCorners + 4,
    MenuBackdrop = FrameEdges + 4,
    Icons8 = MenuBackdrop + 4,
    StyleColors = Icons8 + 16,
    Count = StyleColors + 1,
};

// Bottom center and height in normalized screen coordinates.
void draw_chrysm(engine::sim::HostBridge& host, f32 x, f32 y, f32 height, u32 layer);
void draw_cage(engine::sim::HostBridge& host, f32 x, f32 y, f32 height, u32 layer);
void draw_car(engine::sim::HostBridge& host, f32 x, f32 y, f32 height, u32 layer);

void apply_menu_font(engine::sim::HostBridge& host);
void draw_window(engine::sim::HostBridge& host, f32 x, f32 y, f32 width, f32 height, bool ornate = true);
void draw_window_art(engine::sim::RenderFrameOutput& frame, Span<const engine::sim::RenderImage> art, f32 ratio, f32 x,
                     f32 y, f32 width, f32 height, u32 layer = 10, bool ornate = false);
void draw_menu_backdrop(engine::sim::HostBridge& host, u32 layer = 9);
void draw_gauge(engine::sim::RenderFrameOutput& frame, f32 x, f32 y, f32 width, f32 height, f32 fill_ratio,
                Vec4 fill_color, u32 layer = 14);
void draw_icon8_art(engine::sim::RenderFrameOutput& frame, Span<const engine::sim::RenderImage> art, f32 ratio,
                    u32 icon_id, f32 x, f32 y, f32 height, u32 layer = 15);
void draw_portrait_art(engine::sim::RenderFrameOutput& frame, Span<const engine::sim::RenderImage> art, f32 ratio,
                       u32 actor, f32 x, f32 y, f32 height, u32 layer = 15);
void draw_title_art(engine::sim::HostBridge& host);
void draw_title_menu(engine::sim::HostBridge& host, usize cursor, engine::core::StrView start_label,
                     engine::core::StrView continue_label = {}, engine::core::StrView options_label = {});
void draw_portrait(engine::sim::HostBridge& host, u32 actor, f32 x, f32 y, f32 height, u32 layer = 15);
void draw_cursor(engine::sim::HostBridge& host, f32 x, f32 y, f32 height, u32 layer = 16);
void draw_cursor_art(engine::sim::RenderFrameOutput& frame, Span<const engine::sim::RenderImage> art, f32 ratio, f32 x,
                     f32 y, f32 height, u32 layer = 16);

// Reuse the field catalog's baked tiles to show a section of the actual activity map.
struct MapSection {
    engine::core::StrView area;
    u32 left, top, columns, rows;
    f32 brightness = 1;
};

void scenery(engine::sim::HostBridge& host, MapSection map, Vec2 origin, Vec2 size, u32 layer = 12);

void draw_activity_background(engine::sim::HostBridge& host, engine::core::StrView family, u32 index, f32 x, f32 y,
                              f32 w, f32 h);
enum class FairyJob : u8;
void draw_command(engine::sim::RenderFrameOutput& frame, Span<engine::sim::RenderImage> art, f32 ratio, u32 command,
                  bool selected, f32 x, f32 y, f32 height);
void draw_card(engine::sim::HostBridge& host, u32 value, f32 x, f32 y, f32 height);
void draw_job(engine::sim::HostBridge& host, FairyJob job, f32 x, f32 y, f32 height);
void draw_catch(engine::sim::HostBridge& host, u32 fish, u32 frame, f32 x, f32 y, f32 height);
void draw_fairy(engine::sim::HostBridge& host, u32 color, u32 frame, f32 x, f32 y, f32 height);
void draw_lure(engine::sim::HostBridge& host, u32 id, u32 frame, f32 x, f32 y, f32 height);

} // namespace bof3
