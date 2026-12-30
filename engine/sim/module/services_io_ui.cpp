#include "game_host_services_internal.hpp"

#include <algorithm>
#include <cmath>

namespace sim {

namespace {

using namespace internal;

constexpr f32 kMinNoticeTtlSec = 0.1f;

} // namespace

bool GameHost::CbStatFile(void* host, cstr path, contract::FileStat* out) noexcept {
    auto* bridge = FindProviderBridge(host);
    if (!bridge || !path || !out || !bridge->vfs_provider.stat_file) return false;
    *out = {};
    return bridge->vfs_provider.stat_file(bridge->vfs_provider.context, path, &out->size, &out->is_directory,
                                          &out->exists);
}

bool GameHost::CbReadFile(void* host, cstr path, u8* out, usize capacity, usize* out_size) noexcept {
    auto* bridge = FindProviderBridge(host);
    if (!bridge || !path || !out_size || (capacity > 0 && !out) || !bridge->vfs_provider.read_file) return false;
    *out_size = 0u;
    return bridge->vfs_provider.read_file(bridge->vfs_provider.context, path, out, capacity, out_size);
}

bool GameHost::CbReadFileRange(void* host, cstr path, u64 offset, u8* out, usize capacity, usize* out_size) noexcept {
    auto* bridge = FindProviderBridge(host);
    if (!bridge || !path || !out_size || (capacity > 0 && !out) || !bridge->vfs_provider.read_range) return false;
    *out_size = 0u;
    return bridge->vfs_provider.read_range(bridge->vfs_provider.context, path, offset, out, capacity, out_size);
}

bool GameHost::CbPrefetchFile(void* host, cstr path) noexcept {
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
        UIBindingUpdate upd{};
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
        bridge->frame.ui_commands.bindings.push_back(std::move(upd));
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

} // namespace internal

} // namespace sim
