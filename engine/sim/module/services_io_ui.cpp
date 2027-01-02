#include <engine/core/i18n/text_metrics.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>

#include "game_host_services_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <span>
#include <utility>
#include <vector>

namespace sim {

namespace {

using namespace internal;

constexpr f32 kMinNoticeTtlSec = 0.1f;

} // namespace

void GameHost::SetPackVfs(io::Vfs files) {
    m_pack_files = std::make_shared<const io::Vfs>(std::move(files));
    if (m_pack_files->empty()) {
        m_services.capability_flags &= ~contract::kServiceCapPackVFS;
    } else {
        m_services.capability_flags |= contract::kServiceCapPackVFS;
    }
}

bool GameHost::SetProfileSaves(std::shared_ptr<ProfileSaves> saves) noexcept {
    if (IsLoaded()) return false;
    m_profile_saves = std::move(saves);
    if (m_profile_saves)
        m_services.capability_flags |= contract::kServiceCapProfileSaves;
    else
        m_services.capability_flags &= ~contract::kServiceCapProfileSaves;
    return true;
}

bool GameHost::CbReadSave(void* host, u32 slot, u8* out, usize size, bool* present) noexcept {
    if (!host || !present || !out || !size) return false;
    auto& self = *static_cast<GameHost*>(host);
    *present = false;
    if (!self.IsLoaded() || !self.m_profile_saves) return false;
    try {
        return self.m_profile_saves->Read(slot, std::as_writable_bytes(std::span{out, size}), *present);
    } catch (...) {
        return false;
    }
}

bool GameHost::CbWriteSave(void* host, u32 slot, const u8* image, usize size) noexcept {
    if (!host || !image || !size) return false;
    auto& self = *static_cast<GameHost*>(host);
    // Loading a candidate module may read the profile. Only an activated module can publish a save.
    if (!self.m_module_active || !self.m_profile_saves || ActiveStagingBridge(&self)) return false;
    try {
        return self.m_profile_saves->Write(slot, std::as_bytes(std::span{image, size}));
    } catch (...) {
        return false;
    }
}

const io::Vfs* GameHost::PackFiles(void* host, cstr path) noexcept {
    if (!host || !path) return nullptr;
    const auto* packs = static_cast<GameHost*>(host)->m_pack_files.get();
    if (!packs || (*path != 'm' && *path != 'M' && *path != '.')) return nullptr;
    if (StrView{path}.starts_with("mods/")) return packs;
    const auto normalized = io::NormalizeDirectory(path);
    return normalized && (*normalized == "mods" || normalized->starts_with("mods/")) ? packs : nullptr;
}

bool GameHost::CbStatFile(void* host, cstr path, contract::FileStat* out) noexcept {
    if (const auto* packs = PackFiles(host, path)) {
        if (!out) return false;
        *out = {};
        const auto info = packs->Stat(path);
        if (!info) return info.error() == io::VfsError::NotFound;
        out->exists = true;
        out->size = info->size;
        out->is_directory = info->directory;
        return true;
    }
    auto* bridge = FindProviderBridge(host);
    if (!bridge || !path || !out || !bridge->vfs_provider.stat_file) return false;
    *out = {};
    return bridge->vfs_provider.stat_file(bridge->vfs_provider.context, path, &out->size, &out->is_directory,
                                          &out->exists);
}

bool GameHost::CbReadFile(void* host, cstr path, u8* out, usize capacity, usize* out_size) noexcept {
    if (const auto* packs = PackFiles(host, path)) return VfsReadSnapshot(*packs, path, out, capacity, out_size);
    auto* bridge = FindProviderBridge(host);
    if (!bridge || !path || !out_size || (capacity > 0 && !out) || !bridge->vfs_provider.read_file) return false;
    *out_size = 0u;
    return bridge->vfs_provider.read_file(bridge->vfs_provider.context, path, out, capacity, out_size);
}

bool GameHost::CbReadFileRange(void* host, cstr path, u64 offset, u8* out, usize capacity, usize* out_size) noexcept {
    if (const auto* packs = PackFiles(host, path)) {
        return VfsReadRangeSnapshot(*packs, path, offset, out, capacity, out_size);
    }
    auto* bridge = FindProviderBridge(host);
    if (!bridge || !path || !out_size || (capacity > 0 && !out) || !bridge->vfs_provider.read_range) return false;
    *out_size = 0u;
    return bridge->vfs_provider.read_range(bridge->vfs_provider.context, path, offset, out, capacity, out_size);
}

bool GameHost::CbPrefetchFile(void* host, cstr path) noexcept {
    if (PackFiles(host, path)) return false;
    auto* bridge = FindProviderBridge(host);
    if (!bridge || !path || !bridge->vfs_provider.prefetch_file) return false;
    return bridge->vfs_provider.prefetch_file(bridge->vfs_provider.context, path);
}

bool GameHost::CbGetContent(void* host, u64* out_schema, const void** out_data) noexcept {
    auto* bridge = FindProviderBridge(host);
    if (!bridge || !out_schema || !out_data) return false;
    *out_schema = bridge->content.schema;
    *out_data = bridge->content.data.get();
    return bridge->content.data != nullptr;
}

bool GameHost::CbShowScreen(void* host, cstr screen_id) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !screen_id || screen_id[0] == '\0') return false;
    try {
        bridge->frame.ui_commands.show_screens.emplace_back(screen_id);
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbHideScreen(void* host, cstr screen_id) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !screen_id || screen_id[0] == '\0') return false;
    try {
        bridge->frame.ui_commands.hide_screens.emplace_back(screen_id);
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbSetUIValue(void* host, cstr key, const contract::UIValue* value) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !key || !value) return false;
    try {
        auto& commands = bridge->frame.ui_commands;
        auto upd = commands.NextBinding();
        upd.key.assign(key);
        switch (value->kind) {
        case contract::kUIBool:
            upd.kind = UIBindingUpdate::Kind::Bool;
            upd.flag = value->flag;
            break;
        case contract::kUIInt:
            upd.kind = UIBindingUpdate::Kind::Int;
            upd.integer = value->integer;
            break;
        case contract::kUIFloat:
            if (!std::isfinite(value->number)) return false;
            upd.kind = UIBindingUpdate::Kind::Float;
            upd.number = value->number;
            break;
        case contract::kUIText:
            upd.kind = UIBindingUpdate::Kind::Text;
            upd.text.assign(value->text ? value->text : "");
            break;
        default:
            return false;
        }
        commands.bindings.push_back(std::move(upd));
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbNotify(void* host, u8 severity, cstr title, cstr body, f32 ttl_sec) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !std::isfinite(ttl_sec)) return false;
    try {
        bridge->frame.ui_commands.notifications.push_back(
            {severity, Str{title ? title : ""}, Str{body ? body : ""}, std::max(kMinNoticeTtlSec, ttl_sec)});
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbRumble(void* host, const contract::RumblePulse* pulse) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !pulse || !std::isfinite(pulse->low_frequency) || !std::isfinite(pulse->high_frequency)) {
        return false;
    }
    bridge->frame.rumble = {
        std::clamp(pulse->low_frequency, 0.0f, 1.0f),
        std::clamp(pulse->high_frequency, 0.0f, 1.0f),
        pulse->duration_ms,
    };
    return true;
}

u64 GameHost::CbVideoOpen(void* host, contract::StrView path) noexcept {
    auto* bridge = FindProviderBridge(host);
    if (!bridge || !path.utf8 || path.size == 0u || !bridge->video_provider.open) return 0u;
    return bridge->video_provider.open(bridge->video_provider.context, path);
}

bool GameHost::CbVideoReadFrame(void* host, u64 stream_handle, contract::VideoFrame* out_frame) noexcept {
    auto* bridge = FindProviderBridge(host);
    if (!bridge || stream_handle == 0u || !out_frame || !bridge->video_provider.read_frame) return false;
    *out_frame = {};
    return bridge->video_provider.read_frame(bridge->video_provider.context, stream_handle, out_frame);
}

void GameHost::CbVideoClose(void* host, u64 stream_handle) noexcept {
    auto* bridge = FindProviderBridge(host);
    if (!bridge || stream_handle == 0u || !bridge->video_provider.close) return;
    bridge->video_provider.close(bridge->video_provider.context, stream_handle);
}

namespace internal {

u32 CbGetReplacedUiScreensMask(void* host) noexcept {
    const auto* bridge = FindProviderBridge(host);
    return bridge != nullptr ? bridge->frame.ui_replaced_screens_mask : 0u;
}

u8 CbPollUiAction(void* host, UiActionEvent* out_event) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !out_event || bridge->frame.ui_action_queue.empty()) return 0u;
    *out_event = bridge->frame.ui_action_queue.front();
    bridge->frame.ui_action_queue.erase(bridge->frame.ui_action_queue.begin());
    return 1u;
}

namespace {

constexpr usize kInlineWrappedTextLines = 16u;
using WrappedLineList = core::SmallVector<StrView, kInlineWrappedTextLines>;

void WrapTextLinesInto(StrView text, i32 max_width_px, i32 cell_w, i32 wide_w, i32 max_rows, WrappedLineList& lines) {
    lines.clear();
    const auto has_room = [&] { return max_rows <= 0 || lines.size() < static_cast<usize>(max_rows); };
    usize start = 0u;
    while (start < text.size() && has_room()) {
        const usize nl = text.find('\n', start);
        const StrView seg = nl == StrView::npos ? text.substr(start) : text.substr(start, nl - start);
        if (max_width_px <= 0 || core::i18n::EstimatePixelWidth(seg, cell_w, wide_w) <= max_width_px) {
            lines.push_back(seg);
        } else {
            usize cur = 0u;
            while (cur < seg.size() && has_room()) {
                usize end = cur;
                usize last_space = StrView::npos;
                while (end < seg.size()) {
                    usize next = end;
                    (void)core::DecodeUtf8Next(seg, next);
                    const StrView cand = seg.substr(cur, next - cur);
                    if (end > cur && core::i18n::EstimatePixelWidth(cand, cell_w, wide_w) > max_width_px) {
                        break;
                    }
                    if (seg[end] == ' ') last_space = end;
                    end = next;
                }
                if (end < seg.size() && last_space != StrView::npos && last_space > cur) {
                    lines.push_back(seg.substr(cur, last_space - cur));
                    cur = last_space + 1u;
                } else {
                    lines.push_back(seg.substr(cur, end - cur));
                    cur = end;
                }
            }
        }
        if (nl == StrView::npos) break;
        start = nl + 1u;
    }
}

} // namespace

bool CbDrawText(void* host, const contract::UiTextDraw* desc) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !desc || desc->struct_size < sizeof(contract::UiTextDraw) || !desc->utf8) return false;
    if (!std::isfinite(desc->x) || !std::isfinite(desc->y) || !std::isfinite(desc->box_width) ||
        !std::isfinite(desc->box_height) || !std::isfinite(desc->font_scale) || !std::isfinite(desc->line_height) ||
        !ValidColor(desc->color) || !ValidColor(desc->shadow_color)) {
        return false;
    }
    const usize text_len = desc->utf8_size > 0u ? desc->utf8_size : std::strlen(desc->utf8);
    if (text_len == 0u) return true;
    const StrView text{desc->utf8, text_len};
    const bool virtual_px = desc->viewport_w > 0u && desc->viewport_h > 0u;
    const f32 inv_w = virtual_px ? (1.0f / static_cast<f32>(desc->viewport_w)) : 1.0f;
    const f32 inv_h = virtual_px ? (1.0f / static_cast<f32>(desc->viewport_h)) : 1.0f;
    const f32 scale = desc->font_scale > 0.0f ? desc->font_scale : 1.0f;
    const auto style = static_cast<core::i18n::TextStyle>(desc->style_hint);
    const auto family = static_cast<core::i18n::TextFamily>(desc->family_hint);

    core::i18n::TextBoxMetrics metrics{virtual_px ? static_cast<i32>(desc->viewport_w)
                                                  : core::i18n::TextBoxMetrics::kViewportWidth};
    const core::i18n::TextBoxBounds bounds =
        metrics.BoundsFor(virtual_px ? static_cast<i32>(std::lround(desc->y)) : 0, style, family);
    const f32 default_line_h = virtual_px ? static_cast<f32>(bounds.line_height) : 0.04f;
    const f32 base_line_h = desc->line_height > 0.0f ? desc->line_height : default_line_h;
    const f32 scaled_line_h = base_line_h * scale;
    const f32 norm_h = std::max(1e-4f, scaled_line_h * inv_h);
    const Vec4 color{std::clamp(desc->color.r, 0.0f, 1.0f), std::clamp(desc->color.g, 0.0f, 1.0f),
                     std::clamp(desc->color.b, 0.0f, 1.0f), std::clamp(desc->color.a, 0.0f, 1.0f)};
    const Vec4 shadow_color{std::clamp(desc->shadow_color.r, 0.0f, 1.0f), std::clamp(desc->shadow_color.g, 0.0f, 1.0f),
                            std::clamp(desc->shadow_color.b, 0.0f, 1.0f), std::clamp(desc->shadow_color.a, 0.0f, 1.0f)};
    const bool flag_shadow = (desc->flags & contract::kUiTextFlagShadow) != 0u;
    const bool flag_bold = (desc->flags & contract::kUiTextFlagBold) != 0u;
    const bool flag_mono = (desc->flags & contract::kUiTextFlagMonospace) != 0u;

    const bool do_wrap = (desc->flags & contract::kUiTextFlagWrap) != 0u || desc->box_width > 0.0f;
    const i32 cell_w = std::max(1, static_cast<i32>(std::lround(static_cast<f32>(bounds.cell_width) * scale)));
    const i32 wide_w = cell_w + std::max(1, cell_w / 2);
    i32 max_box_w_px = 0;
    if (do_wrap) {
        if (desc->box_width > 0.0f) {
            max_box_w_px = virtual_px
                               ? static_cast<i32>(std::lround(desc->box_width))
                               : static_cast<i32>(std::lround(desc->box_width * static_cast<f32>(bridge->width)));
        } else if (virtual_px) {
            max_box_w_px = std::max(cell_w, bounds.right - static_cast<i32>(std::lround(desc->x)));
        }
    }
    i32 max_rows = 0;
    if (desc->box_height > 0.0f && scaled_line_h > 0.0f) {
        max_rows = std::max(1, static_cast<i32>(std::floor(desc->box_height / scaled_line_h)));
    } else if (do_wrap && virtual_px && bounds.max_rows > 0) {
        max_rows = bounds.max_rows;
    }

    try {
        WrappedLineList lines{};
        if (do_wrap) {
            WrapTextLinesInto(text, max_box_w_px, cell_w, wide_w, max_rows, lines);
        } else {
            lines.push_back(text);
        }
        const bool clip_enabled = (desc->flags & contract::kUiTextFlagClip) != 0u && desc->clip.enabled;
        const f32 clip_x0 = clip_enabled ? static_cast<f32>(desc->clip.x) * inv_w : 0.0f;
        const f32 clip_y0 = clip_enabled ? static_cast<f32>(desc->clip.y) * inv_h : 0.0f;
        const f32 clip_x1 = clip_enabled ? static_cast<f32>(desc->clip.x + desc->clip.w) * inv_w : 1.0f;
        const f32 clip_y1 = clip_enabled ? static_cast<f32>(desc->clip.y + desc->clip.h) * inv_h : 1.0f;
        const f32 norm_x = desc->x * inv_w;
        const f32 base_y = desc->y * inv_h;
        for (usize i = 0u; i < lines.size(); ++i) {
            if (lines[i].empty()) continue;
            const f32 line_y = base_y + (static_cast<f32>(i) * norm_h);
            if (clip_enabled && (norm_x >= clip_x1 || line_y + norm_h <= clip_y0 || line_y >= clip_y1)) continue;
            RenderLabel lbl{
                .x = clip_enabled ? std::max(norm_x, clip_x0) : norm_x,
                .y = line_y,
                .height = norm_h,
                .text = Str{lines[i]},
                .rgba = color,
                .layer = desc->layer,
                .has_explicit_shadow = true,
                .shadow_enabled = flag_shadow,
                .shadow_rgba = shadow_color,
                .bold = flag_bold,
                .monospace = flag_mono,
            };
            bridge->frame.ui_commands.text_draws.push_back(lbl);
            bridge->frame.labels.push_back(std::move(lbl));
        }
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace internal

} // namespace sim
