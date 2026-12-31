#include <engine/client/ui/layout_craft.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/platform/system_fonts.hpp>

#include "overlay_rml_internal.hpp"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <mutex>
#include <utility>

#if defined(ENGINE_HAS_RMLUI)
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

#if defined(ENGINE_HAS_RMLUI)

namespace {

// Coordinates process-wide Rml::Initialise / Rml::Shutdown across multiple OverlayHost instances
// so destroying one host never tears down global interfaces still used by another live host.
struct RmlGlobalRuntime {
    std::mutex mutex{};
    internal::RmlSystemBackend system{};
    internal::RmlRenderBackend render{};
    internal::RmlFontBackend font{};
    internal::RmlFileBackend files{};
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
    ScopedHostBindings(RmlGlobalRuntime& runtime, OverlayFileLoader loader, core::f64 elapsed) noexcept
        : m_runtime(runtime) {
        m_runtime.files.SetLoader(loader);
        m_runtime.font.SetFileLoader(loader);
        m_runtime.system.SetElapsed(elapsed);
    }

    ~ScopedHostBindings() noexcept {
        m_runtime.files.SetLoader(OverlayFileLoader{});
        m_runtime.font.SetFileLoader(OverlayFileLoader{});
    }

    ScopedHostBindings(const ScopedHostBindings&) = delete;
    ScopedHostBindings& operator=(const ScopedHostBindings&) = delete;

private:
    RmlGlobalRuntime& m_runtime;
};

core::StrView ScreenId(const Rml::ElementDocument& doc) {
    constexpr core::StrView kPrefix = "ui/screens/";
    constexpr core::StrView kSuffix = ".rml";
    core::StrView path = doc.GetSourceURL();
    if (path.starts_with(kPrefix) && path.ends_with(kSuffix))
        return path.substr(kPrefix.size(), path.size() - kPrefix.size() - kSuffix.size());
    return doc.GetId();
}

// Each root keeps a stable address for the lifetime of the context. Child addresses
// are resolved on demand so rows can be added and removed between updates.
struct Binding {
    core::Str value{};
    core::StringMap<std::unique_ptr<Binding>> fields{};
    std::vector<Binding> rows{};

    Binding& Field(core::StrView name, bool* created = nullptr) {
        auto it = fields.find(name);
        if (it == fields.end()) {
            it = fields.emplace(core::Str{name}, std::make_unique<Binding>()).first;
            if (created != nullptr) *created = true;
        }
        return *it->second;
    }

    bool Assign(core::StrView path, core::StrView text) {
        Binding* node = this;
        bool grew = false;
        while (!path.empty()) {
            if (path == ".size") {
                core::usize count = 0;
                const auto end = text.data() + text.size();
                const auto parsed = std::from_chars(text.data(), end, count);
                if (parsed.ec != std::errc{} || parsed.ptr != end) return false;
                if (count >= node->rows.size()) return grew;
                node->rows.resize(count);
                return true;
            }
            if (path.front() == '.') {
                path.remove_prefix(1);
                const auto field = path.substr(0, path.find_first_of(".["));
                if (field.empty()) return false;
                node = &node->Field(field, &grew);
                path.remove_prefix(field.size());
                continue;
            }
            if (path.front() != '[') return false;
            core::usize index = 0;
            const auto end = path.data() + path.size();
            const auto parsed = std::from_chars(path.data() + 1, end, index);
            if (parsed.ec != std::errc{} || parsed.ptr == end || *parsed.ptr != ']' || index > node->rows.size())
                return false;
            if (index == node->rows.size()) {
                node->rows.emplace_back();
                grew = true;
            }
            node = &node->rows[index];
            path = core::StrView(parsed.ptr + 1, end);
        }
        if (node->value == text) return grew;
        node->value = text;
        return true;
    }
};

class BindingDefinition final : public Rml::VariableDefinition {
public:
    BindingDefinition() : VariableDefinition(Rml::DataVariableType::Struct) {}
    bool Get(void* ptr, Rml::Variant& value) override {
        value = static_cast<Binding*>(ptr)->value;
        return true;
    }
    core::i32 Size(void* ptr) override { return static_cast<core::i32>(static_cast<Binding*>(ptr)->rows.size()); }
    Rml::DataVariable Child(void* ptr, const Rml::DataAddressEntry& address) override {
        auto& node = *static_cast<Binding*>(ptr);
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
        if (it != attributes.end()) names.insert(it->second.Get<Rml::String>());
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
    Binding bindings{};
    BindingDefinition definition{};
    core::StringMap<Rml::DataModelConstructor> models{};
    core::StringSet invalid_roots{};
    std::vector<OverlayAction> actions{};

    void ProcessEvent(Rml::Event& event) override {
        auto* target = event.GetTargetElement();
        if (!target) return;
        const auto* doc = target->GetOwnerDocument();
        if (!doc || !doc->IsVisible()) return;
        while (target && target != doc) {
            const auto action = target->GetAttribute<Rml::String>("data-action", {});
            if (!action.empty() || target->GetTagName() == "button" || event.GetId() == Rml::EventId::Change) {
                const auto& id = action.empty() ? target->GetId() : action;
                if (!id.empty())
                    actions.push_back(
                        {core::Str{ScreenId(*doc)}, id,
                         event.GetParameter<Rml::String>("value", target->GetAttribute<Rml::String>("value", {})),
                         event.GetId() == Rml::EventId::Change ? OverlayAction::Kind::ValueChanged
                                                               : OverlayAction::Kind::Click});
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
    }

    void SyncAllDocumentLayoutClasses() const {
        if (context == nullptr) return;
        const core::i32 count = context->GetNumDocuments();
        for (core::i32 i = 0; i < count; ++i) ApplyLayoutClasses(context->GetDocument(i));
    }

    bool Load(const Rml::String& markup, const Rml::String& path) {
        if (markup.empty()) return false;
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
                for (auto& [root, node] : bindings.fields)
                    if (!model.BindCustomDataVariable(root, {&definition, node.get()})) invalid_roots.insert(root);
                models.emplace(name, model);
            }
        }
        auto* doc = context->LoadDocumentFromMemory(markup, path);
        if (!doc) return false;
        ApplyLayoutClasses(doc);
        doc->AddEventListener(Rml::EventId::Click, this);
        doc->AddEventListener(Rml::EventId::Change, this);
        doc->Show();
        ++content_generation;
        return true;
    }
    OverlayFileLoader file_loader{};
    Rml::String context_name{};
    Rml::Context* context = nullptr;
    core::f64 elapsed = 0.0;
    core::i32 viewport_width = 0;
    core::i32 viewport_height = 0;
    core::u64 content_generation = 0u;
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
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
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
        ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
        m_impl->context->UnloadAllDocuments();
        Rml::RemoveContext(m_impl->context_name);
        m_impl->context = nullptr;
    }
    m_impl->models.clear();
    m_impl->invalid_roots.clear();
    m_impl->bindings = {};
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
    const auto root = key.substr(0, key.find_first_of(".["));
    if (root.empty() || m_impl->invalid_roots.contains(root)) return;
    const bool added = !m_impl->bindings.fields.contains(root);
    auto& node = m_impl->bindings.Field(root);
    if (!node.Assign(key.substr(root.size()), value) && !added) return;
    const core::Str name{root};
    for (auto& [_, model] : m_impl->models) {
        if (added && !model.BindCustomDataVariable(name, {&m_impl->definition, &node})) {
            m_impl->invalid_roots.insert(name);
            return;
        }
        model.GetModelHandle().DirtyVariable(name);
    }
    ++m_impl->content_generation;
}

void OverlayHost::SetScreenVisible(core::StrView screen_id, bool visible) {
    if (!IsInitialized() || screen_id.empty() || screen_id.find_first_of(R"(/\:)") != core::StrView::npos ||
        screen_id.contains(".."))
        return;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
    auto& context = *m_impl->context;
    for (core::i32 i = 0; i < context.GetNumDocuments(); ++i) {
        auto* doc = context.GetDocument(i);
        if (!doc || ScreenId(*doc) != screen_id) continue;
        if (visible == doc->IsVisible()) return;
        if (visible)
            doc->Show();
        else
            doc->Hide();
        ++m_impl->content_generation;
        return;
    }
    if (!visible || !m_impl->file_loader.read) return;
    const auto path = "ui/screens/" + core::Str{screen_id} + ".rml";
    core::Str markup;
    if (m_impl->file_loader.read(m_impl->file_loader.ctx, path, markup)) m_impl->Load(markup, path);
}

core::u32 OverlayHost::ReplacedScreensMask() const noexcept {
    if (!IsInitialized()) return 0u;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    core::u32 mask = 0u;
    for (core::i32 i = 0; i < m_impl->context->GetNumDocuments(); ++i) {
        const auto* doc = m_impl->context->GetDocument(i);
        if (!doc || !doc->IsVisible()) continue;
        mask |= OverlayScreenMask(ScreenId(*doc));
    }
    return mask;
}

void OverlayHost::ForwardInput(const OverlayInputEvent& ev) {
    if (!HasActiveDocument()) return;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
    auto& context = *m_impl->context;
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
    if (m_impl != nullptr && dt_seconds > 0.0) m_impl->elapsed += dt_seconds;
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
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
    const bool ok = Rml::LoadFontFace(Rml::String{font_path}, fallback_face);
    if (ok) ++m_impl->content_generation;
    return ok;
}

bool OverlayHost::LoadDefaultSystemFonts(core::StrView primary_override) {
    if (!IsInitialized()) return false;
    const platform::SystemFontPaths font_paths = platform::DefaultSystemFontPaths();
    core::Str loaded_primary{};
    if (!primary_override.empty() && LoadFontFace(primary_override, false)) {
        loaded_primary = core::Str{primary_override};
    } else {
        for (const core::Str& candidate : font_paths.primary) {
            if (LoadFontFace(candidate, false)) {
                loaded_primary = candidate;
                break;
            }
        }
    }
    if (loaded_primary.empty()) return false;
    std::error_code ec;
    for (const core::Str& fb : font_paths.fallbacks) {
        if (fb == loaded_primary) continue;
        if (!std::filesystem::exists(fb, ec) || ec) continue;
        (void)LoadFontFace(fb, true);
    }
    return true;
}

bool OverlayHost::LoadDocument(core::StrView document_path) {
    if (!IsInitialized() || m_impl->context == nullptr || document_path.empty()) return false;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
    core::Str markup;
    const auto loader = m_impl->file_loader;
    return loader.read && loader.read(loader.ctx, document_path, markup) &&
           m_impl->Load(markup, Rml::String{document_path});
}

bool OverlayHost::LoadDocumentFromMemory(core::StrView document_markup) {
    if (!IsInitialized() || m_impl->context == nullptr) return false;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
    return m_impl->Load(Rml::String{document_markup}, "[document from memory]");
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
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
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
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
    m_impl->context->UnloadAllDocuments();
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
    out_frame.ClearFrame();
    if (!IsInitialized() || m_impl->context == nullptr) return;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
    m_impl->context->Update();
    runtime.render.BeginFrame(out_frame);
    m_impl->context->Render();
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
