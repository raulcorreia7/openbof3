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
inline constexpr u32 kNotificationLayer = 200u;
inline constexpr f32 kToastRightOffsetPx = 300.0f;
inline constexpr f32 kToastTopPx = 12.0f;
inline constexpr f32 kToastGapPx = 8.0f;
inline constexpr f32 kToastWidthPx = 288.0f;
inline constexpr f32 kToastHeightPx = 40.0f;
inline constexpr Vec4 kToastErrorRgba{0.75f, 0.18f, 0.18f, 0.92f};

#if defined(ENGINE_HAS_RMLUI) && ENGINE_HAS_RMLUI
// Thin RmlUi 6.x RenderInterface forwarding geometry calls into RmlRenderBridge.
class RmlSystemRenderAdapter final : public Rml::RenderInterface {
public:
    explicit RmlSystemRenderAdapter(RmlRenderBridge& bridge) noexcept : m_bridge(&bridge) {}

    void SetActiveDrawList(ArenaUIDrawList* draw_list) noexcept { m_active_draw_list = draw_list; }

    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                                Rml::Span<const int> indices) override {
        constexpr f32 kByteMax = 255.0f;
        std::vector<RmlGeometryVertex> converted;
        converted.reserve(vertices.size());
        for (const Rml::Vertex& v : vertices) {
            converted.push_back(RmlGeometryVertex{
                .position = Vec2{v.position.x, v.position.y},
                .color =
                    Vec4{
                        static_cast<f32>(v.colour.red) / kByteMax,
                        static_cast<f32>(v.colour.green) / kByteMax,
                        static_cast<f32>(v.colour.blue) / kByteMax,
                        static_cast<f32>(v.colour.alpha) / kByteMax,
                    },
                .uv = Vec2{v.tex_coord.x, v.tex_coord.y},
            });
        }
        std::vector<i32> idx;
        idx.reserve(indices.size());
        for (const int i : indices) {
            idx.push_back(static_cast<i32>(i));
        }
        const RmlGeometryHandle handle = m_bridge->CompileGeometry(converted, idx, 0u);
        return static_cast<Rml::CompiledGeometryHandle>(handle.Packed());
    }

    void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation, Rml::TextureHandle) override {
        if (m_active_draw_list == nullptr) {
            return;
        }
        const RmlGeometryHandle handle = RmlGeometryHandle::Unpack(static_cast<u64>(geometry));
        (void)m_bridge->RenderGeometry(handle, Vec2{translation.x, translation.y}, *m_active_draw_list, 0u);
    }

    void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override {
        const RmlGeometryHandle handle = RmlGeometryHandle::Unpack(static_cast<u64>(geometry));
        (void)m_bridge->ReleaseGeometry(handle);
    }

private:
    RmlRenderBridge* m_bridge = nullptr;
    ArenaUIDrawList* m_active_draw_list = nullptr;
};

// RmlUi 6 DataModelHandle binder for live zero-churn theme-pack hot-swapping.
class RmlThemeDataModelBinder {
public:
    bool Bind(Rml::Context& context, RmlThemeBindings& bindings) {
        Rml::DataModelConstructor ctor = context.CreateDataModel("theme");
        if (!ctor) return false;
        ctor.Bind("surface_r", &bindings.surface_rgba.x);
        ctor.Bind("surface_g", &bindings.surface_rgba.y);
        ctor.Bind("surface_b", &bindings.surface_rgba.z);
        ctor.Bind("surface_a", &bindings.surface_rgba.w);
        ctor.Bind("accent_r", &bindings.accent_rgba.x);
        ctor.Bind("accent_g", &bindings.accent_rgba.y);
        ctor.Bind("accent_b", &bindings.accent_rgba.z);
        ctor.Bind("accent_a", &bindings.accent_rgba.w);
        ctor.Bind("text_r", &bindings.text_rgba.x);
        ctor.Bind("text_g", &bindings.text_rgba.y);
        ctor.Bind("text_b", &bindings.text_rgba.z);
        ctor.Bind("text_a", &bindings.text_rgba.w);
        ctor.Bind("scale", &bindings.scale);
        ctor.Bind("generation", &bindings.generation);
        m_handle = ctor.GetModelHandle();
        return static_cast<bool>(m_handle);
    }

    void NotifyDirty() noexcept {
        if (m_handle) m_handle.DirtyAllVariables();
    }

private:
    Rml::DataModelHandle m_handle{};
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
    slot.vertices.assign(vertices.begin(), vertices.end());
    slot.indices.assign(indices.begin(), indices.end());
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
    slot.vertices.clear();
    slot.indices.clear();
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

RmlUiBackend::RmlUiBackend() noexcept
    : m_theme_bindings{m_theme.id, m_theme.surface_rgba, m_theme.accent_rgba, m_theme.text_rgba, m_theme.scale, 0u},
      m_theme_model_handle{1u, 1u} {}

RmlUiBackend::DocumentSlot* RmlUiBackend::FindDocument(StrID id) noexcept {
    for (DocumentSlot& slot : m_documents) {
        if (slot.id == id) {
            return &slot;
        }
    }
    return nullptr;
}

void RmlUiBackend::RebuildDocument(DocumentSlot& slot, f32 viewport_w, f32 viewport_h) {
    slot.cached_tree = BuildUiTree(slot.doc, m_store, viewport_w, viewport_h);
    slot.dirty = false;
}

bool RmlUiBackend::MountDocument(StrID id, StrView source_markup) {
    if (!id || source_markup.empty()) {
        return false;
    }
    auto parsed = ParseUiDocumentRml(source_markup);
    if (!parsed) {
        return false;
    }
    if (DocumentSlot* existing = FindDocument(id)) {
        existing->markup.assign(source_markup);
        existing->doc = std::move(*parsed);
        existing->dirty = true;
        return true;
    }
    m_documents.push_back(DocumentSlot{
        .id = id,
        .markup = Str{source_markup},
        .doc = std::move(*parsed),
        .cached_tree = {},
        .geometry = {},
        .dirty = true,
    });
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

bool RmlUiBackend::HotSwapThemePack(const UIThemeSpec& theme) noexcept {
    if (!m_theme_model_handle.Valid()) return false;
    m_theme = theme;
    m_theme.scale = std::isfinite(theme.scale) && theme.scale > 0.0f ? theme.scale : 1.0f;
    m_theme_bindings.theme_id = m_theme.id;
    m_theme_bindings.surface_rgba = m_theme.surface_rgba;
    m_theme_bindings.accent_rgba = m_theme.accent_rgba;
    m_theme_bindings.text_rgba = m_theme.text_rgba;
    m_theme_bindings.scale = m_theme.scale;
    ++m_theme_bindings.generation;
    ++m_theme_dirty_count;
    return true;
}

void RmlUiBackend::SetTheme(const UIThemeSpec& theme) {
    (void)HotSwapThemePack(theme);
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
    const bool size_changed = target.viewport_w != m_last_viewport_w || target.viewport_h != m_last_viewport_h;
    m_last_viewport_w = target.viewport_w;
    m_last_viewport_h = target.viewport_h;
    usize emitted = 0u;
    for (DocumentSlot& slot : m_documents) {
        if (slot.dirty || size_changed) {
            RebuildDocument(slot, target.viewport_w, target.viewport_h);
        }
        emitted += EmitUiTreeQuads(*target.draw_list, slot.cached_tree, m_textures, m_md_cache, 0u);
    }
    usize toast_idx = 0u;
    for (const NotificationEntry& entry : m_notifications.ActiveEntries()) {
        UIDrawQuad toast{};
        const f32 y = kToastTopPx + static_cast<f32>(toast_idx++) * (kToastHeightPx + kToastGapPx);
        toast.rect = UIRect{target.viewport_w - kToastRightOffsetPx, y, kToastWidthPx, kToastHeightPx};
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
