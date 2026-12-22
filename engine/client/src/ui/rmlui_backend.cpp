#include <engine/client/ui_backend.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

#if defined(ENGINE_HAS_RMLUI) && ENGINE_HAS_RMLUI
  #include <RmlUi/Core.h>
#endif

namespace client {

namespace {

inline constexpr u32 kRmlCancelButton = 1u;
inline constexpr f32 kDefaultCardWidth = 240.0f;
inline constexpr f32 kDefaultCardHeight = 64.0f;
inline constexpr u32 kNotificationLayer = 200u;
inline constexpr f32 kDocPaddingPx = 16.0f;
inline constexpr f32 kDocGapPx = 8.0f;
inline constexpr f32 kToastRightOffsetPx = 300.0f;
inline constexpr f32 kToastTopPx = 12.0f;
inline constexpr f32 kToastWidthPx = 288.0f;
inline constexpr f32 kToastHeightPx = 40.0f;
inline constexpr Vec4 kToastErrorRgba{0.75f, 0.18f, 0.18f, 0.92f};

#if defined(ENGINE_HAS_RMLUI) && ENGINE_HAS_RMLUI
// Thin RmlUi 6.x RenderInterface forwarding geometry calls into RmlRenderBridge.
class RmlSystemRenderAdapter final : public Rml::RenderInterface {
public:
    explicit RmlSystemRenderAdapter(RmlRenderBridge& bridge) noexcept : bridge_(&bridge) {}

    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                                Rml::Span<const int> indices) override {
        std::vector<RmlGeometryVertex> converted;
        converted.reserve(vertices.size());
        for (const Rml::Vertex& v : vertices) {
            converted.push_back(RmlGeometryVertex{
                .position = Vec2{v.position.x, v.position.y},
                .color =
                    Vec4{
                        static_cast<f32>(v.colour.red) / 255.0f,
                        static_cast<f32>(v.colour.green) / 255.0f,
                        static_cast<f32>(v.colour.blue) / 255.0f,
                        static_cast<f32>(v.colour.alpha) / 255.0f,
                    },
                .uv = Vec2{v.tex_coord.x, v.tex_coord.y},
            });
        }
        std::vector<i32> idx;
        idx.reserve(indices.size());
        for (const int i : indices) {
            idx.push_back(static_cast<i32>(i));
        }
        const RmlGeometryHandle handle = bridge_->compile_geometry(converted, idx, 0u);
        return static_cast<Rml::CompiledGeometryHandle>(handle.packed());
    }

    void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation, Rml::TextureHandle) override {
        if (active_draw_list_ == nullptr) {
            return;
        }
        const RmlGeometryHandle handle = RmlGeometryHandle::Unpack(static_cast<u64>(geometry));
        (void)bridge_->render_geometry(handle, Vec2{translation.x, translation.y}, *active_draw_list_, 0u);
    }

    void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override {
        const RmlGeometryHandle handle = RmlGeometryHandle::Unpack(static_cast<u64>(geometry));
        (void)bridge_->release_geometry(handle);
    }

private:
    RmlRenderBridge* bridge_ = nullptr;
    ArenaUIDrawList* active_draw_list_ = nullptr;
};
#endif

} // namespace

RmlGeometryHandle RmlRenderBridge::CompileGeometry(Span<const RmlGeometryVertex> vertices, Span<const i32> indices,
                                                   u32 texture_slot) {
    if (vertices.empty() || indices.empty()) {
        return {};
    }
    f32 min_x = std::numeric_limits<f32>::max();
    f32 min_y = std::numeric_limits<f32>::max();
    f32 max_x = std::numeric_limits<f32>::lowest();
    f32 max_y = std::numeric_limits<f32>::lowest();
    f32 min_u = std::numeric_limits<f32>::max();
    f32 min_v = std::numeric_limits<f32>::max();
    f32 max_u = std::numeric_limits<f32>::lowest();
    f32 max_v = std::numeric_limits<f32>::lowest();

    for (const RmlGeometryVertex& v : vertices) {
        min_x = std::min(min_x, v.position.x);
        min_y = std::min(min_y, v.position.y);
        max_x = std::max(max_x, v.position.x);
        max_y = std::max(max_y, v.position.y);
        min_u = std::min(min_u, v.uv.x);
        min_v = std::min(min_v, v.uv.y);
        max_u = std::max(max_u, v.uv.x);
        max_v = std::max(max_v, v.uv.y);
    }

    usize slot_index = m_slots.size();
    for (usize i = 0u; i < m_slots.size(); ++i) {
        if (!m_slots[i].alive) {
            slot_index = i;
            break;
        }
    }
    if (slot_index == m_slots.size()) {
        m_slots.push_back(GeometrySlot{});
    }
    GeometrySlot& slot = m_slots[slot_index];
    slot.bounds = UIRect{min_x, min_y, std::max(0.0f, max_x - min_x), std::max(0.0f, max_y - min_y)};
    slot.color = vertices[0].color;
    slot.uv_min = Vec2{min_u, min_v};
    slot.uv_max = Vec2{max_u, max_v};
    slot.texture_slot = texture_slot;
    slot.alive = true;
    return RmlGeometryHandle{static_cast<u32>(slot_index), slot.generation};
}

usize RmlRenderBridge::RenderGeometry(RmlGeometryHandle handle, Vec2 translation, ArenaUIDrawList& draw_list,
                                      u32 base_layer) const {
    if (!handle.Valid() || handle.index >= m_slots.size()) {
        return 0u;
    }
    const GeometrySlot& slot = m_slots[handle.index];
    if (!slot.alive || slot.generation != handle.generation) {
        return 0u;
    }
    UIDrawQuad quad{};
    quad.rect = UIRect{slot.bounds.x + translation.x, slot.bounds.y + translation.y, slot.bounds.w, slot.bounds.h};
    quad.rgba = slot.color;
    quad.layer = base_layer;
    quad.texture_slot = slot.texture_slot;
    quad.uv_min = slot.uv_min;
    quad.uv_max = slot.uv_max;
    return draw_list.PushQuad(quad) ? 1u : 0u;
}

bool RmlRenderBridge::ReleaseGeometry(RmlGeometryHandle handle) noexcept {
    if (!handle.Valid() || handle.index >= m_slots.size()) {
        return false;
    }
    GeometrySlot& slot = m_slots[handle.index];
    if (!slot.alive || slot.generation != handle.generation) {
        return false;
    }
    slot.alive = false;
    slot.generation = slot.generation == std::numeric_limits<u32>::max() ? 1u : slot.generation + 1u;
    return true;
}

usize RmlRenderBridge::LiveCount() const noexcept {
    usize live = 0u;
    for (const GeometrySlot& slot : m_slots) {
        if (slot.alive) {
            ++live;
        }
    }
    return live;
}

RmlUiBackend::DocumentSlot* RmlUiBackend::FindDocument(StrID id) noexcept {
    for (DocumentSlot& slot : m_documents) {
        if (slot.id == id) {
            return &slot;
        }
    }
    return nullptr;
}

void RmlUiBackend::RebuildGeometry(DocumentSlot& slot) {
    if (slot.geometry.Valid()) {
        (void)m_bridge.ReleaseGeometry(slot.geometry);
    }
    const f32 w = kDefaultCardWidth * m_theme.scale;
    const f32 h = kDefaultCardHeight * m_theme.scale;
    const std::array<RmlGeometryVertex, 4> verts = {
        RmlGeometryVertex{.position = Vec2{0.0f, 0.0f}, .color = m_theme.surface_rgba, .uv = Vec2{0.0f, 0.0f}},
        RmlGeometryVertex{.position = Vec2{w, 0.0f}, .color = m_theme.surface_rgba, .uv = Vec2{1.0f, 0.0f}},
        RmlGeometryVertex{.position = Vec2{w, h}, .color = m_theme.surface_rgba, .uv = Vec2{1.0f, 1.0f}},
        RmlGeometryVertex{.position = Vec2{0.0f, h}, .color = m_theme.surface_rgba, .uv = Vec2{0.0f, 1.0f}},
    };
    const std::array<i32, 6> indices = {0, 1, 2, 0, 2, 3};
    slot.geometry = m_bridge.CompileGeometry(verts, indices, 0u);
    slot.dirty = false;
}

bool RmlUiBackend::MountDocument(StrID id, StrView source_markup) {
    if (!id || source_markup.empty()) {
        return false;
    }
    if (DocumentSlot* existing = FindDocument(id)) {
        existing->markup.assign(source_markup);
        existing->dirty = true;
        return true;
    }
    m_documents.push_back(DocumentSlot{.id = id, .markup = Str{source_markup}, .geometry = {}, .dirty = true});
    return true;
}

bool RmlUiBackend::UnmountDocument(StrID id) {
    const auto it = std::ranges::find_if(m_documents, [id](const DocumentSlot& slot) { return slot.id == id; });
    if (it == m_documents.end()) {
        return false;
    }
    if (it->geometry.Valid()) {
        (void)m_bridge.ReleaseGeometry(it->geometry);
    }
    m_documents.erase(it);
    return true;
}

void RmlUiBackend::SetTheme(const UIThemeSpec& theme) {
    m_theme = theme;
    m_theme.scale = std::isfinite(theme.scale) && theme.scale > 0.0f ? theme.scale : 1.0f;
    for (DocumentSlot& slot : m_documents) {
        slot.dirty = true;
    }
}

void RmlUiBackend::BindModel(StrView key, UIDataValue value) {
    if (m_store.Set(key, std::move(value))) {
        for (DocumentSlot& slot : m_documents) {
            slot.dirty = true;
        }
    }
}

void RmlUiBackend::MarkDirty(StrID id) {
    if (DocumentSlot* slot = FindDocument(id)) {
        slot->dirty = true;
    }
}

u64 RmlUiBackend::PushNotification(const NotificationRequest& request) {
    return m_notifications.Push(request);
}

bool RmlUiBackend::HandleInput(const UIInputEvent& event) {
    if (event.kind == UIInputKind::GamepadButton && event.pressed && event.code == kRmlCancelButton) {
        return m_notifications.DismissTopGamepad();
    }
    return event.kind == UIInputKind::PointerMove || event.kind == UIInputKind::TextInput ||
           event.kind == UIInputKind::IMECommit;
}

void RmlUiBackend::Update(f32 dt_seconds) {
    (void)m_notifications.Update(dt_seconds);
}

usize RmlUiBackend::Render(const UIRenderTarget& target) {
    if (target.draw_list == nullptr || target.viewport_w <= 0.0f || target.viewport_h <= 0.0f) {
        return 0u;
    }
    usize emitted = 0u;
    f32 y = kDocPaddingPx * m_theme.scale;
    for (DocumentSlot& slot : m_documents) {
        if (slot.dirty) {
            RebuildGeometry(slot);
        }
        emitted +=
            m_bridge.RenderGeometry(slot.geometry, Vec2{kDocPaddingPx * m_theme.scale, y}, *target.draw_list, 0u);
        y += (kDefaultCardHeight + kDocGapPx) * m_theme.scale;
    }
    for (const NotificationEntry& entry : m_notifications.ActiveEntries()) {
        UIDrawQuad toast{};
        toast.rect = UIRect{target.viewport_w - kToastRightOffsetPx, kToastTopPx, kToastWidthPx, kToastHeightPx};
        toast.rgba = entry.severity == NotificationSeverity::Error ? kToastErrorRgba : m_theme.accent_rgba;
        toast.layer = kNotificationLayer;
        if (!target.draw_list->PushQuad(toast)) {
            break;
        }
        ++emitted;
    }
    return emitted;
}

bool RmlUiBackend::HotReload(StrID id, StrView updated_markup) {
    if (!FindDocument(id) || updated_markup.empty()) {
        return false;
    }
    return MountDocument(id, updated_markup);
}

} // namespace client
