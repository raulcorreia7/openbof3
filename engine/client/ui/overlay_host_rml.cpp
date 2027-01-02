#include <engine/client/ui/layout_craft.hpp>
#include <engine/client/ui/ui_component_registry.hpp>
#include <engine/client/ui/ui_screen_registry.hpp>
#include <engine/client/ui/ui_viewmodel.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/vfs/overlay.hpp>
#include <engine/platform/system_fonts.hpp>

#include "overlay_rml_font.hpp"
#include "overlay_rml_internal.hpp"

#include <algorithm>
#include <filesystem>
#include <limits>
#include <mutex>
#include <utility>

#ifdef ENGINE_HAS_RMLUI
  #include <RmlUi/Core/BaseXMLParser.h>
  #include <RmlUi/Core/StreamMemory.h>
#endif

namespace client {

core::u32 OverlayScreenMask(core::StrView screen_id) noexcept {
    struct Screen {
        core::StrView id;
        UiScreenBit bit;
    };

    static constexpr Screen kScreens[] = {
        {"field_hud", UiScreenBit::FieldHud},
        {"battle_hud", UiScreenBit::BattleHud},
        {"camp_menu", UiScreenBit::CampMenu},
        {"dialogue_overlay", UiScreenBit::Dialogue},
        {"shop_menu", UiScreenBit::Shop},
        {"title_screen", UiScreenBit::Title},
        {"settings_and_mods", UiScreenBit::Settings},
        {"world_map", UiScreenBit::WorldMap},
        {"fishing_hud", UiScreenBit::Fishing},
        {"fairy_village", UiScreenBit::FairyVillage},
        {"save_browser", UiScreenBit::SaveBrowser},
        {"mod_widgets", UiScreenBit::ModWidgets},
    };

    for (const auto& screen : kScreens)
        if (screen.id == screen_id) return std::to_underlying(screen.bit);
    return 0u;
}

void IOverlayHost::SyncTypedBinding(core::StrView key, const ui::ViewModelValue& value) {
    SyncBinding(key, value.ToString());
}

#ifdef ENGINE_HAS_RMLUI

namespace {

// Coordinates process-wide Rml::Initialise / Rml::Shutdown across multiple OverlayHost instances
// so destroying one host never tears down global interfaces still used by another live host.
struct RmlGlobalRuntime {
    std::mutex mutex{};
    internal::RmlSystemBackend system{};
    internal::RmlRenderBackend render{};
    internal::RmlFontBackend font{};
    internal::RmlFileBackend files{};
    internal::RmlCustomWidgets widgets{};
    core::u64 active_hosts = 0u;
    core::u64 next_context_id = 1u;

    [[nodiscard]] bool AcquireLocked() {
        if (active_hosts == 0u) {
            Rml::SetSystemInterface(&system);
            Rml::SetRenderInterface(&render);
            Rml::SetFontEngineInterface(&font);
            Rml::SetFileInterface(&files);
            if (!Rml::Initialise()) {
                Rml::SetFileInterface(nullptr);
                Rml::SetFontEngineInterface(nullptr);
                Rml::SetRenderInterface(nullptr);
                Rml::SetSystemInterface(nullptr);
                return false;
            }
            widgets.RegisterAll();
        }
        ++active_hosts;
        return true;
    }

    void ReleaseLocked() noexcept {
        if (active_hosts == 0u) return;
        --active_hosts;
        if (active_hosts == 0u) {
            font.ReleaseFontResources();
            Rml::Shutdown();
            Rml::SetFileInterface(nullptr);
            Rml::SetFontEngineInterface(nullptr);
            Rml::SetRenderInterface(nullptr);
            Rml::SetSystemInterface(nullptr);
            render.Reset();
            font.Reset();
            files.Reset();
            system.Reset();
        }
    }
};

[[nodiscard]] RmlGlobalRuntime& GlobalRmlRuntime() noexcept {
    static RmlGlobalRuntime runtime{};
    return runtime;
}

class ScopedHostBindings {
public:
    ScopedHostBindings(RmlGlobalRuntime& runtime, OverlayFileLoader loader, OverlayTextureFallback tex_fallback,
                       core::f64 elapsed) noexcept
        : m_runtime(runtime) {
        m_runtime.files.SetLoader(loader);
        m_runtime.font.SetFileLoader(loader);
        m_runtime.render.SetFallbackResolver(tex_fallback);
        m_runtime.system.SetElapsed(elapsed);
    }

    ~ScopedHostBindings() noexcept {
        m_runtime.files.SetLoader(OverlayFileLoader{});
        m_runtime.font.SetFileLoader(OverlayFileLoader{});
        m_runtime.render.SetFallbackResolver(OverlayTextureFallback{});
    }

    ScopedHostBindings(const ScopedHostBindings&) = delete;
    ScopedHostBindings& operator=(const ScopedHostBindings&) = delete;

private:
    RmlGlobalRuntime& m_runtime;
};

core::StrView ScreenId(const Rml::ElementDocument& doc, const ui::ScreenRegistry* registry = nullptr) {
    const core::StrView path = doc.GetSourceURL();
    if (registry != nullptr) {
        if (const ui::ScreenDescriptor* desc = registry->FindByDocumentPath(path); desc != nullptr) {
            return desc->id;
        }
    }
    constexpr core::StrView kPrefix = "ui/screens/";
    constexpr core::StrView kSuffix = ".rml";
    if (path.starts_with(kPrefix) && path.ends_with(kSuffix))
        return path.substr(kPrefix.size(), path.size() - kPrefix.size() - kSuffix.size());
    return doc.GetId();
}

class ViewModelVariableDefinition final : public Rml::VariableDefinition {
public:
    ViewModelVariableDefinition() : VariableDefinition(Rml::DataVariableType::Struct) {}

    bool Get(void* ptr, Rml::Variant& value) override {
        const auto& v = static_cast<ui::ViewModelNode*>(ptr)->value;
        switch (v.kind) {
        case ui::ViewModelValueKind::Bool:
            value = v.flag;
            return true;
        case ui::ViewModelValueKind::Int:
            value = v.integer;
            return true;
        case ui::ViewModelValueKind::Float:
            value = v.number;
            return true;
        case ui::ViewModelValueKind::Text:
            value = v.text;
            return true;
        }
        value = Rml::String{};
        return true;
    }

    core::i32 Size(void* ptr) override {
        return static_cast<core::i32>(static_cast<ui::ViewModelNode*>(ptr)->rows.size());
    }

    Rml::DataVariable Child(void* ptr, const Rml::DataAddressEntry& address) override {
        auto& node = *static_cast<ui::ViewModelNode*>(ptr);
        if (address.index >= 0) {
            if (address.index >= Size(ptr)) return {};
            return {this, &node.rows[static_cast<core::usize>(address.index)]};
        }
        if (address.name == "size") return Rml::MakeLiteralIntVariable(Size(ptr));
        const auto it = node.fields.find(address.name);
        return it == node.fields.end() ? Rml::DataVariable{} : Rml::DataVariable{this, it->second.get()};
    }
};

// Model names belong to the document pack. Discover them before the DOM attaches its views.
class ModelDiscovery final : public Rml::BaseXMLParser {
public:
    core::StringSet names{};
    void HandleElementStart(const Rml::String&, const Rml::XMLAttributes& attributes) override {
        const auto it = attributes.find("data-model");
        if (it != attributes.end()) names.insert(internal::ScalarText(&it->second));
    }
};

void ForwardNavigation(Rml::Context& context, OverlayInputEvent::Kind kind) {
    using Kind = OverlayInputEvent::Kind;
    using namespace Rml::Input;
    KeyIdentifier key = KI_UNKNOWN;
    switch (kind) {
    case Kind::Up:
        key = KI_UP;
        break;
    case Kind::Down:
        key = KI_DOWN;
        break;
    case Kind::Left:
        key = KI_LEFT;
        break;
    case Kind::Right:
        key = KI_RIGHT;
        break;
    case Kind::Next:
    case Kind::Previous:
        key = KI_TAB;
        break;
    case Kind::Confirm:
        key = KI_RETURN;
        break;
    case Kind::Cancel:
        key = KI_ESCAPE;
        break;
    default:
        return;
    }
    const core::i32 modifiers = kind == Kind::Previous ? KM_SHIFT : 0;
    context.ProcessKeyDown(key, modifiers);
    context.ProcessKeyUp(key, modifiers);
}

} // namespace

struct OverlayHost::Impl final : Rml::EventListener {
    ui::ViewModelStore viewmodel{};
    ViewModelVariableDefinition definition{};
    core::StringMap<Rml::DataModelConstructor> models{};
    core::StringSet invalid_roots{};
    core::StringMap<core::Str> focused_by_screen{};
    core::StringMap<bool> body_classes{};
    std::vector<OverlayAction> actions{};
    const ui::ScreenRegistry* screen_registry = nullptr;
    const ui::ComponentRegistry* component_registry = nullptr;
    OverlayTextureFallback tex_fallback{};

    void ProcessEvent(Rml::Event& event) override {
        auto* target = event.GetTargetElement();
        if (!target) return;
        const auto* doc = target->GetOwnerDocument();
        if (!doc || !doc->IsVisible()) return;
        const core::StrView screen = ScreenId(*doc, screen_registry);
        if (event.GetId() == Rml::EventId::Focus) {
            if (!target->GetId().empty() && !screen.empty()) {
                focused_by_screen.insert_or_assign(core::Str{screen}, target->GetId());
            }
            return;
        }
        while (target && target != doc) {
            const auto action = internal::ScalarText(target->GetAttribute("data-action"));
            if (!action.empty() || target->GetTagName() == "button" || event.GetId() == Rml::EventId::Change) {
                const auto& id = action.empty() ? target->GetId() : action;
                if (!id.empty()) {
                    const auto& params = event.GetParameters();
                    const auto value = params.find("value");
                    const auto* fallback = target->GetAttribute("value");
                    actions.push_back({core::Str{screen}, id,
                                       internal::ScalarText(value == params.end() ? fallback : &value->second),
                                       event.GetId() == Rml::EventId::Change ? OverlayAction::Kind::ValueChanged
                                                                             : OverlayAction::Kind::Click});
                }
                return;
            }
            target = target->GetParentNode();
        }
    }

    void ApplyLayoutClasses(Rml::ElementDocument* doc) const {
        if (doc == nullptr || context == nullptr) return;
        const bool handheld = ui::IsHandheldViewport(
            {static_cast<core::u32>(std::max(1, viewport_width)), static_cast<core::u32>(std::max(1, viewport_height))},
            context->GetDensityIndependentPixelRatio());
        doc->SetClass("layout-handheld", handheld);
        for (const auto& [cls, enabled] : body_classes) {
            doc->SetClass(cls, enabled);
        }
    }

    void SyncAllDocumentLayoutClasses() const {
        if (context == nullptr) return;
        const core::i32 count = context->GetNumDocuments();
        for (core::i32 i = 0; i < count; ++i) ApplyLayoutClasses(context->GetDocument(i));
    }

    [[nodiscard]] Rml::ElementDocument* FindDocument(core::StrView screen_id) const noexcept {
        if (context == nullptr) return nullptr;
        for (core::i32 i = 0; i < context->GetNumDocuments(); ++i) {
            if (auto* doc = context->GetDocument(i); doc != nullptr && ScreenId(*doc, screen_registry) == screen_id) {
                return doc;
            }
        }
        return nullptr;
    }

    void Show(Rml::ElementDocument& doc) const {
        const auto* screen = screen_registry ? screen_registry->FindByDocumentPath(doc.GetSourceURL()) : nullptr;
        const bool hud = screen && screen->input_mode == ui::InputRoutingMode::GameOnly;
        doc.Show(Rml::ModalFlag::None, hud ? Rml::FocusFlag::None : Rml::FocusFlag::Auto);
    }

    bool Load(const Rml::String& raw_markup, const Rml::String& path, bool show_on_load = true) {
        if (raw_markup.empty()) return false;
        const Rml::String markup =
            component_registry != nullptr ? component_registry->ExpandMarkup(raw_markup) : raw_markup;
        if (markup.contains("data-model")) {
            ModelDiscovery discovery;
            discovery.RegisterCDATATag("style");
            discovery.RegisterCDATATag("script");
            Rml::StreamMemory stream(reinterpret_cast<const Rml::byte*>(markup.data()), markup.size());
            discovery.Parse(&stream);
            for (const auto& name : discovery.names) {
                if (models.contains(name)) continue;
                auto model = context->CreateDataModel(name, nullptr, true);
                if (!model) return false;
                internal::RegisterRmlDataTransforms(model);
                for (const auto& [root, node] : viewmodel.Roots()) {
                    if (!model.BindCustomDataVariable(root, {&definition, node.get()})) invalid_roots.insert(root);
                }
                models.emplace(name, model);
            }
        }
        auto* doc = context->LoadDocumentFromMemory(markup, path);
        if (!doc) return false;
        ApplyLayoutClasses(doc);
        doc->AddEventListener(Rml::EventId::Click, this);
        doc->AddEventListener(Rml::EventId::Change, this);
        doc->AddEventListener(Rml::EventId::Focus, this, true);
        if (show_on_load) {
            Show(*doc);
        } else {
            doc->Hide();
        }
        ++content_generation;
        return true;
    }

    void ApplyTypedBinding(core::StrView key, const ui::ViewModelValue& value) {
        const core::StrView root = key.substr(0u, key.find_first_of(".["));
        if (root.empty() || invalid_roots.contains(root)) return;
        const bool added = viewmodel.RootField(root) == nullptr;
        if (!viewmodel.Set(key, value) && !added) return;
        ui::ViewModelNode* node = viewmodel.RootFieldMutable(root);
        if (node == nullptr) return;
        const core::Str name{root};
        for (auto& [_, model] : models) {
            if (added && !model.BindCustomDataVariable(name, {&definition, node})) {
                invalid_roots.insert(name);
                return;
            }
            model.GetModelHandle().DirtyVariable(name);
        }
        bindings_dirty = true;
        ++content_generation;
    }

    OverlayFileLoader file_loader{};
    Rml::String context_name{};
    Rml::Context* context = nullptr;
    core::f64 elapsed = 0.0;
    core::f64 next_update = std::numeric_limits<core::f64>::infinity();
    core::i32 viewport_width = 0;
    core::i32 viewport_height = 0;
    core::u64 content_generation = 0u;
    bool bindings_dirty = false;
    bool initialized = false;
};

OverlayHost::OverlayHost() : m_impl(std::make_unique<Impl>()) {}

OverlayHost::~OverlayHost() {
    Shutdown();
}

bool OverlayHost::IsAvailable() noexcept {
    return true;
}

core::u64 OverlayHost::ActiveHostCount() noexcept {
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    return runtime.active_hosts;
}

void OverlayHost::SetFileLoader(OverlayFileLoader loader) noexcept {
    if (m_impl) m_impl->file_loader = loader;
}

void OverlayHost::SetScreenRegistry(const ui::ScreenRegistry* registry) noexcept {
    if (m_impl) m_impl->screen_registry = registry;
}

void OverlayHost::SetComponentRegistry(const ui::ComponentRegistry* components) noexcept {
    if (m_impl) m_impl->component_registry = components;
}

void OverlayHost::SetTextureFallback(OverlayTextureFallback fallback) noexcept {
    if (m_impl) m_impl->tex_fallback = fallback;
}

void OverlayHost::SetBodyClass(core::StrView class_name, bool enabled) {
    if (!m_impl || class_name.empty()) return;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    const auto it = m_impl->body_classes.find(class_name);
    if (it != m_impl->body_classes.end() && it->second == enabled) return;
    m_impl->body_classes.insert_or_assign(core::Str{class_name}, enabled);
    if (m_impl->initialized && m_impl->context != nullptr) {
        m_impl->SyncAllDocumentLayoutClasses();
        ++m_impl->content_generation;
    }
}

void OverlayHost::SetInputGlyphFamily(core::u8 glyph_family) noexcept {
    if (internal::ActiveInputGlyphFamily() == glyph_family) return;
    internal::SetActiveInputGlyphFamily(glyph_family);
    if (!IsInitialized() || m_impl->context == nullptr) return;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    internal::RefreshGlyphElements(*m_impl->context);
    ++m_impl->content_generation;
}

bool OverlayHost::SetFocus(core::StrView screen_id, core::StrView element_id) {
    if (!IsInitialized() || m_impl->context == nullptr || screen_id.empty() || element_id.empty()) return false;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    Rml::ElementDocument* doc = m_impl->FindDocument(screen_id);
    if (doc == nullptr || !doc->IsVisible()) return false;
    Rml::Element* target = doc->GetElementById(Rml::String{element_id});
    if (target == nullptr) return false;
    if (!target->Focus()) return false;
    m_impl->focused_by_screen.insert_or_assign(core::Str{screen_id}, core::Str{element_id});
    ++m_impl->content_generation;
    return true;
}

core::Str OverlayHost::FocusedElementId(core::StrView screen_id) const {
    if (!IsInitialized() || screen_id.empty()) return {};
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    const auto it = m_impl->focused_by_screen.find(screen_id);
    return it != m_impl->focused_by_screen.end() ? it->second : core::Str{};
}

bool OverlayHost::HasDocumentLoaded(core::StrView screen_id) const noexcept {
    if (!IsInitialized() || m_impl->context == nullptr || screen_id.empty()) return false;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    return m_impl->FindDocument(screen_id) != nullptr;
}

bool OverlayHost::Initialize(core::i32 viewport_width, core::i32 viewport_height, core::StrView context_name) {
    if (m_impl->initialized) Shutdown();
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    if (!runtime.AcquireLocked()) return false;

    const core::i32 w = std::max(1, viewport_width);
    const core::i32 h = std::max(1, viewport_height);
    Rml::String name = context_name.empty() ? Rml::String{"main"} : Rml::String{context_name};
    if (Rml::GetContext(name) != nullptr) {
        name += "#" + std::to_string(runtime.next_context_id++);
    }
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->tex_fallback, m_impl->elapsed};
    m_impl->context = Rml::CreateContext(name, Rml::Vector2i{w, h});
    if (m_impl->context == nullptr) {
        runtime.ReleaseLocked();
        return false;
    }
    m_impl->context_name = std::move(name);
    m_impl->viewport_width = w;
    m_impl->viewport_height = h;
    m_impl->initialized = true;
    ++m_impl->content_generation;
    return true;
}

void OverlayHost::Shutdown() noexcept {
    if (!m_impl || !m_impl->initialized) return;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    if (m_impl->context != nullptr) {
        ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->tex_fallback, m_impl->elapsed};
        m_impl->context->UnloadAllDocuments();
        Rml::RemoveContext(m_impl->context_name);
        m_impl->context = nullptr;
    }
    m_impl->models.clear();
    m_impl->invalid_roots.clear();
    m_impl->viewmodel.Clear();
    m_impl->focused_by_screen.clear();
    m_impl->actions.clear();
    m_impl->context_name.clear();
    m_impl->initialized = false;
    ++m_impl->content_generation;
    runtime.ReleaseLocked();
}

bool OverlayHost::IsInitialized() const noexcept {
    return m_impl != nullptr && m_impl->initialized;
}

bool OverlayHost::HasActiveDocument() const noexcept {
    if (!IsInitialized() || m_impl->context == nullptr) return false;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    const int count = m_impl->context->GetNumDocuments();
    for (int i = 0; i < count; ++i) {
        if (const auto* doc = m_impl->context->GetDocument(i); doc != nullptr && doc->IsVisible()) return true;
    }
    return false;
}

void OverlayHost::Resize(core::i32 viewport_width, core::i32 viewport_height) {
    if (!IsInitialized() || m_impl->context == nullptr) return;
    const core::i32 w = std::max(1, viewport_width);
    const core::i32 h = std::max(1, viewport_height);
    if (m_impl->viewport_width == w && m_impl->viewport_height == h) return;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    m_impl->context->SetDimensions(Rml::Vector2i{w, h});
    m_impl->viewport_width = w;
    m_impl->viewport_height = h;
    m_impl->SyncAllDocumentLayoutClasses();
    ++m_impl->content_generation;
}

void OverlayHost::SetDpRatio(core::f32 dp_ratio) {
    if (!IsInitialized() || m_impl->context == nullptr) return;
    constexpr core::f32 kMinDp = 0.75f;
    constexpr core::f32 kMaxDp = 4.0f;
    const core::f32 clamped = std::clamp(dp_ratio, kMinDp, kMaxDp);
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    if (m_impl->context->GetDensityIndependentPixelRatio() == clamped) return;
    m_impl->context->SetDensityIndependentPixelRatio(clamped);
    m_impl->SyncAllDocumentLayoutClasses();
    ++m_impl->content_generation;
}

void OverlayHost::SyncBinding(core::StrView key, core::StrView value) {
    if (!IsInitialized() || key.empty()) return;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    m_impl->ApplyTypedBinding(key, ui::ViewModelValue::Text(value));
}

void OverlayHost::SyncTypedBinding(core::StrView key, const ui::ViewModelValue& value) {
    if (!IsInitialized() || key.empty()) return;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    m_impl->ApplyTypedBinding(key, value);
}

void OverlayHost::SetScreenVisible(core::StrView screen_id, bool visible) {
    if (!IsInitialized() || screen_id.empty() || screen_id.find_first_of(R"(/\:)") != core::StrView::npos ||
        screen_id.contains(".."))
        return;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->tex_fallback, m_impl->elapsed};
    if (auto* doc = m_impl->FindDocument(screen_id); doc != nullptr) {
        if (visible == doc->IsVisible()) return;
        if (visible)
            m_impl->Show(*doc);
        else
            doc->Hide();
        ++m_impl->content_generation;
        return;
    }
    if (!visible || !m_impl->file_loader.read) return;
    core::Str path = "ui/screens/" + core::Str{screen_id} + ".rml";
    if (m_impl->screen_registry != nullptr) {
        if (const auto* desc = m_impl->screen_registry->Find(screen_id);
            desc != nullptr && !desc->document_path.empty()) {
            path = desc->document_path;
        }
    }
    core::Str markup;
    if (m_impl->file_loader.read(m_impl->file_loader.ctx, path, markup)) m_impl->Load(markup, path, true);
}

core::u32 OverlayHost::ReplacedScreensMask() const noexcept {
    if (!IsInitialized()) return 0u;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    core::u32 mask = 0u;
    for (core::i32 i = 0; i < m_impl->context->GetNumDocuments(); ++i) {
        const auto* doc = m_impl->context->GetDocument(i);
        if (!doc || !doc->IsVisible()) continue;
        const core::StrView id = ScreenId(*doc, m_impl->screen_registry);
        mask |= m_impl->screen_registry != nullptr ? m_impl->screen_registry->MaskForScreen(id) : OverlayScreenMask(id);
    }
    return mask;
}

void OverlayHost::ForwardInput(const OverlayInputEvent& ev) {
    if (!HasActiveDocument()) return;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->tex_fallback, m_impl->elapsed};
    auto& context = *m_impl->context;
    // Simulation can change the active controls between two presentations.
    if (std::exchange(m_impl->bindings_dirty, false)) context.Update();
    using Kind = OverlayInputEvent::Kind;
    switch (ev.kind) {
    case Kind::Move:
        context.ProcessMouseMove(ev.x, ev.y, 0);
        break;
    case Kind::Press:
        context.ProcessMouseButtonDown(0, 0);
        break;
    case Kind::Release:
        context.ProcessMouseButtonUp(0, 0);
        break;
    case Kind::Scroll:
        context.ProcessMouseWheel(ev.wheel, 0);
        break;
    case Kind::Text:
        context.ProcessTextInput(Rml::String{ev.text});
        break;
    default:
        ForwardNavigation(context, ev.kind);
        break;
    }
    ++m_impl->content_generation;
}

std::vector<OverlayAction> OverlayHost::DrainActions() {
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    return std::exchange(m_impl->actions, {});
}

void OverlayHost::AdvanceClock(core::f64 dt_seconds) noexcept {
    if (!m_impl || !(dt_seconds > 0.0)) return;
    m_impl->elapsed += dt_seconds;
    if (m_impl->elapsed >= m_impl->next_update) {
        ++m_impl->content_generation;
        m_impl->next_update = std::numeric_limits<core::f64>::infinity();
    }
}

void OverlayHost::MarkContentDirty() noexcept {
    if (m_impl != nullptr) ++m_impl->content_generation;
}

core::u64 OverlayHost::ContentGeneration() const noexcept {
    return m_impl != nullptr ? m_impl->content_generation : 0u;
}

bool OverlayHost::LoadFontFace(core::StrView font_path, bool fallback_face) {
    if (!IsInitialized()) return false;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->tex_fallback, m_impl->elapsed};
    const bool ok = Rml::LoadFontFace(Rml::String{font_path}, fallback_face);
    if (ok) ++m_impl->content_generation;
    return ok;
}

bool OverlayHost::LoadDefaultSystemFonts(core::StrView primary_override) {
    if (!IsInitialized()) return false;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    const auto* supplied = m_impl->file_loader.fonts;
    const auto defaults = supplied ? UiAssets{} : ResolveUiAssets({}, primary_override);
    const auto& fonts = supplied ? *supplied : defaults.fonts;
    if (!runtime.font.InstallFonts(fonts)) return false;
    ++m_impl->content_generation;
    return true;
}

bool OverlayHost::LoadDocument(core::StrView document_path) {
    if (!IsInitialized() || m_impl->context == nullptr || document_path.empty()) return false;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->tex_fallback, m_impl->elapsed};
    core::Str markup;
    const auto loader = m_impl->file_loader;
    return loader.read && loader.read(loader.ctx, document_path, markup) &&
           m_impl->Load(markup, Rml::String{document_path}, true);
}

bool OverlayHost::LoadDocumentHidden(core::StrView document_path) {
    if (!IsInitialized() || m_impl->context == nullptr || document_path.empty()) return false;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->tex_fallback, m_impl->elapsed};
    core::Str markup;
    const auto loader = m_impl->file_loader;
    return loader.read && loader.read(loader.ctx, document_path, markup) &&
           m_impl->Load(markup, Rml::String{document_path}, false);
}

bool OverlayHost::LoadDocumentFromMemory(core::StrView document_markup) {
    if (!IsInitialized() || m_impl->context == nullptr) return false;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->tex_fallback, m_impl->elapsed};
    return m_impl->Load(Rml::String{document_markup}, "[document from memory]", true);
}

bool OverlayHost::LoadDefaultDocument() {
    if (!IsInitialized()) return false;
    if (LoadDocument("ui/screens/field_hud.rml")) return true;
    if (LoadDocument("ui/screens/settings_and_mods.rml")) return true;
    constexpr core::StrView kDefaultFallbackHudMarkup =
        "<rml><head><style>body { width: 100%; height: 100%; font-family: sans-serif; } "
        ".hud { position: fixed; top: 8px; left: 8px; width: 220px; height: 28px; "
        "background-color: rgba(16,24,40,180); border-width: 1px; border-color: #6080b0; color: #ffffff; "
        "}</style></head>"
        "<body><div class=\"hud\">HUD Ready</div></body></rml>";
    return LoadDocumentFromMemory(kDefaultFallbackHudMarkup);
}

void OverlayHost::HideAllDocuments() {
    if (!IsInitialized() || m_impl->context == nullptr) return;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->tex_fallback, m_impl->elapsed};
    bool changed = false;
    for (core::i32 i = 0; i < m_impl->context->GetNumDocuments(); ++i) {
        if (auto* doc = m_impl->context->GetDocument(i); doc != nullptr && doc->IsVisible()) {
            doc->Hide();
            changed = true;
        }
    }
    if (changed) {
        ++m_impl->content_generation;
    }
}

void OverlayHost::UnloadAllDocuments() {
    if (!IsInitialized() || m_impl->context == nullptr) return;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->tex_fallback, m_impl->elapsed};
    m_impl->context->UnloadAllDocuments();
    Rml::Factory::ClearStyleSheetCache();
    Rml::Factory::ClearTemplateCache();
    m_impl->focused_by_screen.clear();
    m_impl->actions.clear();
    ++m_impl->content_generation;
}

core::i32 OverlayHost::MeasureTextWidth(core::StrView text, core::i32 font_size_px) const {
    if (!m_impl) return 0;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    return runtime.font.MeasureUtf8(text, std::clamp(font_size_px, internal::kMinFontSizePx, internal::kMaxFontSizePx));
}

void OverlayHost::UpdateAndRender(OverlayFrameOutput& out_frame) {
    if (!IsInitialized() || m_impl->context == nullptr) {
        out_frame.ClearFrame();
        return;
    }
    out_frame.InvalidateCache();
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->tex_fallback, m_impl->elapsed};
    m_impl->bindings_dirty = false;
    m_impl->context->Update();
    runtime.render.BeginFrame(out_frame);
    m_impl->context->Render();
    // A zero delay requests the next clock tick. Interpolated frames still share this render.
    m_impl->next_update = m_impl->elapsed + m_impl->context->GetNextUpdateDelay();
    runtime.render.EndFrame(m_impl->viewport_width, m_impl->viewport_height, m_impl->content_generation);
    runtime.font.PurgeRetiredTextures(m_impl->context->GetRenderManager());
}

#else

struct OverlayHost::Impl {};

OverlayHost::OverlayHost() : m_impl(std::make_unique<Impl>()) {}
OverlayHost::~OverlayHost() = default;
bool OverlayHost::IsAvailable() noexcept {
    return false;
}
core::u64 OverlayHost::ActiveHostCount() noexcept {
    return 0u;
}
void OverlayHost::SetFileLoader(OverlayFileLoader) noexcept {}
void OverlayHost::SetScreenRegistry(const ui::ScreenRegistry*) noexcept {}
void OverlayHost::SetComponentRegistry(const ui::ComponentRegistry*) noexcept {}
void OverlayHost::SetTextureFallback(OverlayTextureFallback) noexcept {}
void OverlayHost::SetBodyClass(core::StrView, bool) {}
void OverlayHost::SetInputGlyphFamily(core::u8) noexcept {}
bool OverlayHost::SetFocus(core::StrView, core::StrView) {
    return false;
}
core::Str OverlayHost::FocusedElementId(core::StrView) const {
    return {};
}
bool OverlayHost::HasDocumentLoaded(core::StrView) const noexcept {
    return false;
}
bool OverlayHost::Initialize(core::i32, core::i32, core::StrView) {
    return false;
}
void OverlayHost::Shutdown() noexcept {}
bool OverlayHost::IsInitialized() const noexcept {
    return false;
}
bool OverlayHost::HasActiveDocument() const noexcept {
    return false;
}
void OverlayHost::Resize(core::i32, core::i32) {}
void OverlayHost::SetDpRatio(core::f32) {}
void OverlayHost::SyncBinding(core::StrView, core::StrView) {}
void OverlayHost::SyncTypedBinding(core::StrView, const ui::ViewModelValue&) {}
void OverlayHost::SetScreenVisible(core::StrView, bool) {}
void OverlayHost::ForwardInput(const OverlayInputEvent&) {}
std::vector<OverlayAction> OverlayHost::DrainActions() {
    return {};
}
core::u32 OverlayHost::ReplacedScreensMask() const noexcept {
    return 0u;
}
void OverlayHost::AdvanceClock(core::f64) noexcept {}
void OverlayHost::MarkContentDirty() noexcept {}
core::u64 OverlayHost::ContentGeneration() const noexcept {
    return 0u;
}
bool OverlayHost::LoadFontFace(core::StrView, bool) {
    return false;
}
bool OverlayHost::LoadDefaultSystemFonts(core::StrView) {
    return false;
}
bool OverlayHost::LoadDocument(core::StrView) {
    return false;
}
bool OverlayHost::LoadDocumentHidden(core::StrView) {
    return false;
}
bool OverlayHost::LoadDocumentFromMemory(core::StrView) {
    return false;
}
bool OverlayHost::LoadDefaultDocument() {
    return false;
}
void OverlayHost::HideAllDocuments() {}
void OverlayHost::UnloadAllDocuments() {}
core::i32 OverlayHost::MeasureTextWidth(core::StrView, core::i32) const {
    return 0;
}
void OverlayHost::UpdateAndRender(OverlayFrameOutput& out_frame) {
    out_frame.ClearFrame();
}

#endif

std::unique_ptr<IOverlayHost> CreateOverlayHost() {
    return std::make_unique<OverlayHost>();
}

} // namespace client
