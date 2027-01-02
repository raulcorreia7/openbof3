#include <engine/core/types.hpp>

#include "games/bof3/bridge/ext/text_i18n_bridge.hpp"
#include "games/bof3/bridge/ext/ui_bindings.hpp"
#include "games/bof3/bridge/host/port.h"
#include "games/bof3/bridge/scene/scene_hooks.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <span>
#include <vector>

extern "C" {
#include "engine/slus/slus.h"
#include "engine/state/mode/mode.h"
#include "game.h"
#include "match/bss_aliases.h"
#include "menu/gameui.h"
#include "slus/exports.h"
#include "sys/sched.h"
}

namespace bof3::bridge {
using namespace bindings;
namespace {
constexpr int kChoiceInput = 3;
constexpr int kPanelShift = 4;
constexpr int kChoiceWidth = 71;
constexpr int kChoiceHeight = 32;
constexpr int kChoiceInset = 4;
constexpr int kHandOffset = 22;
constexpr int kMarkerU = 208;
constexpr int kMarkerV = 248;
constexpr u16 kMarkerClut = 0x780c;
constexpr u16 kPanelClut = 0x7841;
constexpr int kPanelWidth = 200;
constexpr int kPanelHeight = 54;
constexpr int kPanelTile = 16;
constexpr int kPanelQuads = 9;
constexpr int kTextInsetX = 10;
constexpr int kTextInsetY = 6;

// choice_mode drives animation. The two message dispatch tables accept input at different steps.
bool AcceptsChoice(const MessageState& message) noexcept {
    return (message.state == MESSAGE_STATE_CHOICE && message.step == kChoiceInput) ||
           (message.state == MESSAGE_STATE_SCROLL_CHOICE && message.step == 2u);
}

struct DialogueFrame {
    struct Glyph {
        int x, y, tile;
        int palette = 0;
    };
    Str body;
    std::vector<Glyph> glyphs;
    std::vector<Str> choices;
    const RecordedVertex* marker = nullptr;
    bool translated = false;
    bool colored = false;
    int cursor_row = -1;
    ::core::usize body_cells = 0;
};

bool IsDialogueTextByte(u8 c) {
    return (c >= ' ' && c <= '~') || c == STRING_SPACE || c == STRING_FULLWIDTH_COMMA || c == STRING_PLUS ||
           c == STRING_APOSTROPHE || c == STRING_FULLWIDTH_COLON;
}

struct DialoguePage {
    int left, x, y;
    int palette = 0;
    std::array<u8, TEXT_LENGTH_MAX> bytes{};
    ::core::usize count = 0;

    bool Place(DialogueFrame& result, u8 c, const TextI18nBridge::DialogueCell* cell) {
        if (count == bytes.size()) return false;
        if (c == STRING_NEWLINE) {
            x = left;
            y += TEXT_DIALOGUE_LINE_HEIGHT;
        } else {
            // Leave effects and cells outside the cooked Latin sheet to the game.
            if (c < TEXT_FONT_FIRST_CHAR || (!IsDialogueTextByte(c) && c != STRING_BACKSPACE)) return false;
            if (c == STRING_BACKSPACE && x == left) x -= TEXT_GLYPH_WIDTH;
            if (cell && (cell->x != x || cell->y != y + 1)) return false;
            // HOOK_TextDrawCell places the sprite one pixel below the message pen.
            if (c != STRING_SPACE) {
                result.glyphs.push_back({x, y + 1, c - TEXT_FONT_FIRST_CHAR, palette});
                result.colored |= palette != 0 && palette != kMutedClut - kNormalClut;
            }
            x += TEXT_GLYPH_WIDTH;
        }
        bytes[count++] = c;
        return true;
    }
};

// A substitution changes the source pointer. Rebuild the displayed page
// from the script's resolved draw calls without following that pointer.
bool ReadResolvedCells(DialogueFrame& result, DialoguePage& line, const MessageState& message, const auto& pen) {
    const auto cells = ActiveTextI18nBridge().DialogueCells(message.entry, pen.frame);
    if (cells.size() != static_cast<::core::usize>(pen.count)) return false;
    result.glyphs.clear();
    result.colored = false;
    const auto& origin = message.window.origin;
    line = {origin.x, origin.x, origin.y};
    for (const auto& cell : cells) {
        if (cell.glyph < TEXT_FONT_FIRST_CHAR) return false;
        if (cell.y == line.y + 1 + TEXT_DIALOGUE_LINE_HEIGHT && !line.Place(result, STRING_NEWLINE, nullptr))
            return false;
        if (!line.Place(result, cell.glyph, &cell)) return false;
    }
    return true;
}

bool IsSubstitution(u8 c) {
    return c == STRING_VAR || c == STRING_INSERT || c == STRING_GOTO || c == STRING_LINK;
}

bool ReadScriptCells(DialogueFrame& result, DialoguePage& line, const MessageState& message, const auto& pen) {
    int remaining = pen.count;
    for (::core::usize i = 0; i < line.bytes.size(); ++i) {
        const u8 c = message.entry[i];
        if (IsSubstitution(c)) return ReadResolvedCells(result, line, message, pen);
        switch (c) {
        case STRING_BOX:
        case STRING_SE:
            ++i;
            continue;
        case STRING_COLOR:
            ++i;
            if (i == line.bytes.size() || message.entry[i] >= kStatusPalettes) return false;
            line.palette = message.entry[i];
            continue;
        case STRING_NOCOLOR:
            line.palette = 0;
            continue;
        case STRING_NOP:
        case STRING_GAP:
        case STRING_STYLE_ALT:
        case STRING_WAIT:
            continue;
        default:
            if (!line.Place(result, c, nullptr)) return false;
            if (c != STRING_NEWLINE && --remaining == 0) return true;
        }
    }
    return false;
}

bool CanReadBody(const MessageState& message, const auto& pen) {
    const auto& panel = g_UIPanelTasks[0];
    return message.entry && pen.entry == message.entry && pen.frame + 1u == g_FrameCount && pen.count &&
           pen.count <= message.index && !message.phase && (!message.step || AcceptsChoice(message)) && panel.active &&
           panel.state == 2 && (message.flags & FRONTEND_FLAG_SELECTION) == 0;
}

// UI_MessageDrawScript counts cells, including spaces, rather than bytes. Never
// inspect the next unrevealed command or expose a whole translated page early.
DialogueFrame ReadDialogueBody(const MessageState& message, const auto& pen) {
    if (!CanReadBody(message, pen)) return {};
    DialogueFrame result;
    const auto& origin = message.window.origin;
    DialoguePage line{origin.x, origin.x, origin.y};
    if (!ReadScriptCells(result, line, message, pen) || line.x != pen.x || line.y != pen.y) return {};
    result.body = TextI18nBridge::DecodeBof3MessageBytes(line.bytes.data(), line.count);
    result.body_cells = result.glyphs.size();
    // A translated page has no byte-for-cell mapping. Only present it when
    // the native script has finished revealing the page.
    const bool last_page = message.state == MESSAGE_STATE_END;
    if ((last_page || message.state == MESSAGE_STATE_PAGE) && pen.count == message.index) {
        auto& bridge = ActiveTextI18nBridge();
        auto translation = last_page ? bridge.DialogueTranslation(message.entry) : StrView{};
        if (translation.empty()) translation = bridge.ImportedDialoguePage(message.entry, message.cursor, last_page);
        if (!translation.empty()) {
            result.body = translation;
            result.translated = true;
        }
    }
    return result;
}

Str ReadChoiceRow(const u8*& cursor, DialogueFrame& frame, int row) {
    std::array<u8, TEXT_LENGTH_MAX> glyphs{};
    ::core::usize count = 0;
    for (::core::usize i = 0; i < glyphs.size(); ++i) {
        const u8 c = *cursor++;
        if (c == STRING_END) return TextI18nBridge::DecodeBof3MessageBytes(glyphs.data(), count);
        if (frame.cursor_row >= 0) {
            // UI_MessageDrawPresetRows uses the same layout for text and hand.
            // Keep substitutions, colored runs and multi-line options native.
            const auto& layout = g_UIPresetRowLayouts[g_UIMessageWindow.panel_index];
            const auto& panel = g_UIPanelTasks[1];
            const int column = layout.col_offset + static_cast<int>(count) * TEXT_GLYPH_WIDTH;
            if (c < TEXT_FONT_FIRST_CHAR || !IsDialogueTextByte(c) ||
                column + TEXT_GLYPH_WIDTH > (panel.u.grow.w >> kPanelShift))
                return {};
            if (c != STRING_SPACE)
                frame.glyphs.push_back({(panel.pos.vx >> kPanelShift) + column,
                                        (panel.pos.vy >> kPanelShift) + layout.row_offset + row * layout.scale + 1,
                                        c - TEXT_FONT_FIRST_CHAR});
        }
        if (c == STRING_COLOR) {
            ++cursor;
            ++i;
            continue;
        }
        if (c == STRING_NOCOLOR) continue;
        if (c != STRING_NEWLINE && !IsDialogueTextByte(c)) return {};
        glyphs[count++] = c;
    }
    return {};
}

bool PresetReady(const MessageState& message, int drawn) {
    const auto& window = message.window;
    const auto& panel = g_UIPanelTasks[1];
    return message.state == MESSAGE_STATE_SCROLL_CHOICE && window.panel_index == 0 && window.last_row == 1 &&
           panel.mode == 2 && panel.state == 2 && !panel.flags && (panel.u.grow.w >> kPanelShift) == kChoiceWidth &&
           (panel.u.grow.h >> kPanelShift) == kChoiceHeight && drawn >= 0 && drawn <= window.last_row;
}

DialogueFrame ReadDialogue(const MessageState& message, const auto& pen) {
    if (message.state != MESSAGE_STATE_CHOICE && message.state != MESSAGE_STATE_SCROLL_CHOICE)
        return ReadDialogueBody(message, pen);
    DialogueFrame result;
    const auto& window = message.window;
    const u8* cursor = message.cursor;
    if (!AcceptsChoice(message) || !cursor || window.last_row < 0 || window.last_row >= MESSAGE_CHOICE_ROW_COUNT ||
        window.selection_index < 0 || window.selection_index > window.last_row)
        return {};
    const auto& panel = g_UIPanelTasks[1];
    if (panel.active) {
        if (!PresetReady(message, pen.drawn)) return {};
        result = ReadDialogueBody(message, pen);
        if (result.glyphs.empty() || pen.count != message.index) return {};
        result.cursor_row = pen.drawn;
    }
    for (int i = 0; i <= window.last_row; ++i) {
        Str row = ReadChoiceRow(cursor, result, i);
        if (row.empty()) return {};
        result.choices.push_back(std::move(row));
    }
    return result;
}

// UI_MessageWaitInput draws into the next page. Use the displayed sprite,
// including its blink and vertical offset, instead of a second frame counter.
bool IsWaitMarker(const RecordedPrim& prim, const RecordedVertex& a, const RecordedVertex& b) {
    return prim.tpage == kTextPage && prim.clut == kMarkerClut && prim.semi && !prim.raw_tex && a.u == kMarkerU &&
           a.v == kMarkerV && b.u == (kMarkerU + kPixelCell) && b.v == kTextureExtent && b.x == a.x + kPixelCell &&
           b.y == a.y + kPixelCell && a.r == kNeutralTint && a.g == kNeutralTint && a.b == kNeutralTint;
}

bool MatchesBodyCell(const DialogueFrame::Glyph& glyph, const RecordedVertex& a, const RecordedVertex& b) {
    return a.r == kNeutralTint && a.g == kNeutralTint && a.b == kNeutralTint && a.x == glyph.x && a.y == glyph.y &&
           b.x - a.x == TEXT_GLYPH_WIDTH && b.y - a.y == TEXT_GLYPH_HEIGHT &&
           a.u == glyph.tile % TEXT_FONT_COLS * TEXT_GLYPH_WIDTH &&
           a.v == TEXT_FONT_V_OFFSET + static_cast<int>(glyph.tile / TEXT_FONT_COLS) * TEXT_GLYPH_HEIGHT;
}

bool ConflictsWithPage(const RecordedPrim& prim) {
    return prim.bucket == psx::DrawBucket::TopFade ||
           (prim.bucket == psx::DrawBucket::Unknown && prim.scene_layer == psx::SceneLayer::Overlay);
}

bool IsPageQuad(const RecordedPrim& prim, ::core::usize size) {
    return prim.vertex_count == kQuadCorners && prim.first_vertex <= size && size - prim.first_vertex >= kQuadCorners;
}

bool IsWaitPanel(const RecordedPrim& prim, const RecordedVertex& a, const RecordedVertex& b) {
    const auto& panel = g_UIPanelTasks[0];
    return prim.tpage == kFontPage && prim.clut == kPanelClut && prim.semi && a.x == (panel.pos.vx >> kPanelShift) &&
           a.y == (panel.pos.vy >> kPanelShift) && b.x == a.x + (kPanelWidth + 1) && b.y == a.y + (kPanelHeight + 1);
}

bool ReadPanelPage(DialogueFrame& frame, const DisplayPageBuffer& page) {
    ::core::usize cells = 0;
    int flat_quads = 0;
    int panels = 0;
    for (const auto& prim : page.prims) {
        if (ConflictsWithPage(prim)) return false;
        if (prim.bucket != psx::DrawBucket::GameUI) continue;
        if (!IsPageQuad(prim, page.vertices.size())) return false;
        const auto& a = page.vertices[prim.first_vertex];
        const auto& b = page.vertices[prim.first_vertex + kLastCorner];
        if (!InsideUiClip(prim, a, b)) return false;
        if (!prim.textured) {
            ++flat_quads;
        } else if (IsWaitPanel(prim, a, b)) {
            ++panels;
        } else if (g_UIMessageState.state == MESSAGE_STATE_PAGE && !frame.marker && IsWaitMarker(prim, a, b)) {
            frame.marker = &a;
        } else {
            if (cells >= frame.glyphs.size()) return false;
            const auto& glyph = frame.glyphs[cells++];
            if (prim.tpage != kTextPage || prim.clut != kNormalClut + glyph.palette || !prim.semi || prim.raw_tex ||
                !MatchesBodyCell(glyph, a, b))
                return false;
        }
    }
    // Standard window fill and eight rules. Leave portraits and effects native.
    return panels == 1 && flat_quads == kPanelQuads && cells == frame.glyphs.size();
}

bool HasDialogueArt(const UiFiles& vfs, const DialogueFrame& frame, bool waiting, LatinSheet& latin) {
    if (waiting && !HasUiImage(vfs, "ui/chrome/wait_marker.png", "legacy-cooked/ui/chrome/wait_marker.png", kPixelCell,
                               kPixelCell))
        return false;
    if (frame.cursor_row >= 0 && !HasUiImage(vfs, "ui/chrome/cursor_hand.png",
                                             "legacy-cooked/ui/chrome/cursor_hand.png", kHandWidth, kHandHeight))
        return false;
    if (!frame.colored) latin = ReadLatinSheet(vfs);
    const bool font = frame.colored
                          ? HasUiImage(vfs, "ui/chrome/battle_status.png", "legacy-cooked/ui/chrome/battle_status.png",
                                       kTextureExtent, kStatusHeight)
                          : latin != LatinSheet::Missing;
    return font && HasUiImage(vfs, "ui/chrome/dialogue_panel.png", "legacy-cooked/ui/chrome/dialogue_panel.png",
                              kPanelTile, kPanelTile);
}

bool SupportedDialogueStyle(const DialogueFrame& frame) {
    const auto& m = g_UIMessageState;
    const auto& panel = g_UIPanelTasks[0];
    const bool caption = panel.flags == 1 && m.panel_placement == 1 && frame.cursor_row < 0;
    return (m.flags & ~FRONTEND_FLAG_TIMER_ACTIVE) == 0 && !m.choice_mode &&
           (!g_UIPanelTasks[1].active || frame.cursor_row >= 0) && (!panel.flags || caption) && panel.mode == 0 &&
           g_SaveData.window_style == 0 && ActiveTextI18nBridge().DialogueTranslation(m.entry).empty();
}

bool VisibleBody(const DialogueFrame& frame) {
    const auto& m = g_UIMessageState;
    const auto& panel = g_UIPanelTasks[0];
    const auto x = panel.pos.vx >> kPanelShift;
    const auto y = panel.pos.vy >> kPanelShift;
    const auto w = panel.u.grow.w >> kPanelShift;
    const auto h = panel.u.grow.h >> kPanelShift;
    if (w != kPanelWidth || h != kPanelHeight || x + kTextInsetX != m.window.origin.x ||
        y + kTextInsetY != m.window.origin.y)
        return false;
    return std::ranges::all_of(std::span{frame.glyphs}.first(frame.body_cells), [&](const auto& glyph) {
        return glyph.x >= x && glyph.x + TEXT_GLYPH_WIDTH <= x + w && glyph.y >= y &&
               glyph.y + TEXT_GLYPH_HEIGHT <= y + h;
    });
}

bool DialoguePixelGrid(u32 width, u32 height, const DisplayPageBuffer* page) {
    return SupportsPixelGrid(width, height, page && HookSystem::Policy().widescreen);
}

bool CanDrawDialoguePanel(DialogueFrame& frame, u32 width, u32 height, const DisplayPageBuffer* page) {
    if (frame.translated || frame.glyphs.empty()) return false;
    const auto& m = g_UIMessageState;
    if (m.state != MESSAGE_STATE_PAGE && m.state != MESSAGE_STATE_RUN_SCRIPT && m.state != MESSAGE_STATE_WAIT_TIMER &&
        m.state != MESSAGE_STATE_BOX_END && m.state != MESSAGE_STATE_END && frame.cursor_row < 0)
        return false;
    // A colored run must match the displayed CLUT as well as the script pen.
    if ((m.state == MESSAGE_STATE_PAGE || frame.colored) && (!page || !ReadPanelPage(frame, *page))) return false;
    return DialoguePixelGrid(width, height, page) && SupportedDialogueStyle(frame) && VisibleBody(frame);
}
// Keep coordinates in the same 320x240 space as the native message pen.
void BindDialogueLayout(const ScreenBindings& ui, const DialogueFrame& frame) {
    const auto& panel = g_UIPanelTasks[0];
    if (!frame.glyphs.empty()) {
        BindInt(ui, "dialogue.panel_x", panel.pos.vx >> kPanelShift);
        BindInt(ui, "dialogue.panel_y", panel.pos.vy >> kPanelShift);
        BindInt(ui, "dialogue.panel_width", panel.u.grow.w >> kPanelShift);
        BindInt(ui, "dialogue.panel_height", panel.u.grow.h >> kPanelShift);
        BindInt(ui, "dialogue.panel_style", g_SaveData.window_style);
        BindText(ui, "dialogue.panel_rect",
                 std::format("0 0 {} {}", panel.u.grow.w >> kPanelShift, panel.u.grow.h >> kPanelShift));
    }
    // UI_MessageDrawPanel skips the box for unframed captions.
    const bool visible = !frame.glyphs.empty() && !(panel.flags & 1);
    const int panels = visible ? 1 + static_cast<int>(frame.cursor_row >= 0) : 0;
    for (int i = 0; i < panels; ++i) {
        const auto& box = g_UIPanelTasks[i];
        const Str prefix = std::format("dialogue.panels[{}].", i);
        BindInt(ui, prefix + "x", box.pos.vx >> kPanelShift);
        BindInt(ui, prefix + "y", box.pos.vy >> kPanelShift);
        BindInt(ui, prefix + "w", box.u.grow.w >> kPanelShift);
        BindInt(ui, prefix + "h", box.u.grow.h >> kPanelShift);
        BindText(ui, prefix + "rect",
                 std::format("0 0 {} {}", box.u.grow.w >> kPanelShift, box.u.grow.h >> kPanelShift));
    }
    BindInt(ui, "dialogue.panels.size", panels);
    BindBool(ui, "dialogue.preset", frame.cursor_row >= 0);
    if (frame.cursor_row >= 0) {
        const auto& layout = g_UIPresetRowLayouts[g_UIMessageWindow.panel_index];
        const auto& box = g_UIPanelTasks[1];
        const auto x = box.pos.vx >> kPanelShift;
        const auto y = box.pos.vy >> kPanelShift;
        BindInt(ui, "dialogue.choice_x", x);
        BindInt(ui, "dialogue.choice_y", y);
        BindInt(ui, "dialogue.choice_w", box.u.grow.w >> kPanelShift);
        BindInt(ui, "dialogue.choice_stride", layout.scale);
        // UI_MessageDrawPresetCursor passes x + 4 to UI_CursorDraw, which subtracts 22.
        BindInt(ui, "dialogue.hand_x", x + kChoiceInset - kHandOffset);
        BindInt(ui, "dialogue.hand_y", y + layout.row_offset + layout.scale * frame.cursor_row + 2);
    }
    BindText(ui, "dialogue.atlas", frame.colored ? "game://ui/battle_status.png" : "game://ui/latin.png");
    for (::core::usize i = 0; i < frame.glyphs.size(); ++i) {
        const auto& glyph = frame.glyphs[i];
        const Str prefix = std::format("dialogue.glyphs[{}].", i);
        BindInt(ui, prefix + "x", glyph.x);
        BindInt(ui, prefix + "y", glyph.y);
        BindText(
            ui, prefix + "rect",
            std::format("{} {} {} {}", glyph.tile % TEXT_FONT_COLS * TEXT_GLYPH_WIDTH,
                        (frame.colored ? glyph.palette * kStatusBand
                                       : LatinRow(ui.latin, kLetterTop, glyph.palette == kMutedClut - kNormalClut)) +
                            glyph.tile / TEXT_FONT_COLS * TEXT_GLYPH_HEIGHT,
                        TEXT_GLYPH_WIDTH, TEXT_GLYPH_HEIGHT));
    }
    BindInt(ui, "dialogue.glyphs.size", static_cast<i64>(frame.glyphs.size()));
}

[[nodiscard]] bool BindPrompt(const ScreenBindings& prompt, const UiRmlBridge& bridge, const DialogueFrame& dialogue,
                              bool pixel_panel) {
    const bool choosing = !dialogue.choices.empty();
    BindText(prompt, "dialogue.speaker", "");
    BindText(prompt, "dialogue.body", dialogue.body);
    BindDialogueLayout(prompt, dialogue);
    BindBool(prompt, "dialogue.choice_active", choosing);
    BindInt(prompt, "dialogue.choice_index", choosing ? g_UIMessageChoice : 0);
    for (::core::usize i = 0; i < dialogue.choices.size(); ++i) {
        BindText(prompt, std::format("dialogue.choices[{}]", i), dialogue.choices[i]);
    }
    BindInt(prompt, "dialogue.choices.size", static_cast<i64>(dialogue.choices.size()));
    BindText(prompt, "dialogue.label.continue", bridge.ResolveUiText("ui.dialogue.continue", "Continue", "つづける"));
    BindText(prompt, "dialogue.label.skip", bridge.ResolveUiText("ui.dialogue.skip", "Skip / Back", "スキップ / 戻る"));
    BindBool(prompt, "dialogue.marker", pixel_panel && dialogue.marker);
    if (pixel_panel && dialogue.marker) {
        BindInt(prompt, "dialogue.marker_x", static_cast<int>(dialogue.marker->x));
        BindInt(prompt, "dialogue.marker_y", static_cast<int>(dialogue.marker->y));
    }
    const auto state = g_UIMessageState.state;
    BindBool(prompt, "dialogue.can_advance",
             pixel_panel && (state == MESSAGE_STATE_END || state == MESSAGE_STATE_PAGE));
    BindBool(prompt, "dialogue.pixel_panel", prompt.accepted && pixel_panel);
    const bool dialogue_ready =
        prompt.accepted && (dialogue.translated || (choosing && dialogue.cursor_row < 0) || pixel_panel);
    BindBool(prompt, "dialogue.ready", dialogue_ready);
    return dialogue_ready && prompt.accepted;
}

// The preset draws its hand before polling input, one game frame behind the live selection.
int DisplayedChoiceRow(const auto& previous, const MessageState& message) {
    if (previous.entry != message.entry || previous.frame + 1u != g_FrameCount) return -1;
    return previous.selected;
}

} // namespace

bool UiRmlBridge::SelectDialogueChoice(i64 index) noexcept {
    if (g_SysThreads[0].entry != Game_UpdateMain || g_GameMode != GAME_MODE_MESSAGE ||
        !HookSystem::ShouldSuppressNativeUiLayer(kBitDialogue & HookSystem::ReplacedUiScreensMask()) ||
        !g_UIMessageState.cursor || !AcceptsChoice(g_UIMessageState))
        return false;
    auto& window = g_UIMessageState.window;
    if (index < 0 || index > window.last_row || window.last_row >= MESSAGE_CHOICE_ROW_COUNT) return false;
    window.selection_index = static_cast<s8>(index);
    return true;
}

bool UiRmlBridge::BindDialogue(const sdk::HostServices& host_svc, bool in_dialogue, const DisplayPageBuffer* page) {
    if (!host_svc.UI().raw) return false;
    // The game builds the next ordering table while the other one is visible.
    // Repeated host vblanks within a game frame must not advance the reveal.
    const auto buffer = g_GfxBufferIndex & 1u;
    const auto& message = g_UIMessageState;
    if (in_dialogue) {
        const bool preset = message.state == MESSAGE_STATE_SCROLL_CHOICE && AcceptsChoice(message);
        const int drawn = preset ? DisplayedChoiceRow(m_dialogue_pens[buffer ^ 1u], message) : -1;
        m_dialogue_pens[buffer] = {message.entry,
                                   g_FrameCount,
                                   message.index,
                                   message.window.text.x,
                                   message.window.text.y,
                                   preset ? message.window.selection_index : -1,
                                   drawn};
    } else {
        m_dialogue_art = DialogueArt::None;
        m_dialogue_pens = {};
    }
    if (!in_dialogue && (m_last_mask & kBitDialogue) == 0u && m_seeded) return false;
    auto dialogue = in_dialogue ? ReadDialogue(message, m_dialogue_pens[buffer ^ 1u]) : DialogueFrame{};
    const bool waiting = message.state == MESSAGE_STATE_PAGE;
    auto required = dialogue.cursor_row >= 0 ? DialogueArt::Choice : DialogueArt::Panel;
    if (waiting) required = DialogueArt::Page;
    if (dialogue.colored) required = waiting ? DialogueArt::ColorPage : DialogueArt::ColorPanel;
    const auto files = host_svc.VFS();
    const bool ready = files.Available() && CanDrawDialoguePanel(dialogue, m_viewport_w, m_viewport_h, page) &&
                       (m_dialogue_art == required || HasDialogueArt(files, dialogue, waiting, m_latin));
    m_dialogue_art = ready ? required : DialogueArt::None;
    return BindPrompt({host_svc.UI(), m_latin}, *this, dialogue, ready);
}

} // namespace bof3::bridge
