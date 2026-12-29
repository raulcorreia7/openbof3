#include <engine/platform/system_fonts.hpp>

#include "overlay_rml_internal.hpp"

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <utility>

namespace client {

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

} // namespace

struct OverlayHost::Impl {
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
    ++m_impl->content_generation;
}

void OverlayHost::SetDpRatio(core::f32 dp_ratio) {
    if (!IsInitialized() || m_impl->context == nullptr) return;
    constexpr core::f32 kMinDp = 0.5f;
    constexpr core::f32 kMaxDp = 4.0f;
    const core::f32 clamped = std::clamp(dp_ratio, kMinDp, kMaxDp);
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    m_impl->context->SetDensityIndependentPixelRatio(clamped);
    ++m_impl->content_generation;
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
    Rml::ElementDocument* doc = m_impl->context->LoadDocument(Rml::String{document_path});
    if (doc == nullptr) return false;
    doc->Show();
    ++m_impl->content_generation;
    return true;
}

bool OverlayHost::LoadDocumentFromMemory(core::StrView document_markup) {
    if (!IsInitialized() || m_impl->context == nullptr) return false;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
    Rml::ElementDocument* doc = m_impl->context->LoadDocumentFromMemory(Rml::String{document_markup});
    if (doc == nullptr) return false;
    doc->Show();
    ++m_impl->content_generation;
    return true;
}

bool OverlayHost::LoadDefaultDocument() {
    if (!IsInitialized()) return false;
    if (LoadDocument("ui/screens/field_hud.rml")) return true;
    if (LoadDocument("ui/screens/settings_and_mods.rml")) return true;
    constexpr core::StrView kDefaultFallbackHudMarkup =
        "<rml><head><style>body { width: 100%; height: 100%; } "
        ".hud { position: fixed; top: 8px; left: 8px; width: 220px; height: 28px; "
        "background-color: rgba(16,24,40,180); border-width: 1px; border-color: #6080b0; color: #ffffff; "
        "}</style></head>"
        "<body><div class=\"hud\">HUD Ready</div></body></rml>";
    return LoadDocumentFromMemory(kDefaultFallbackHudMarkup);
}

void OverlayHost::UnloadAllDocuments() {
    if (!IsInitialized() || m_impl->context == nullptr) return;
    auto& runtime = GlobalRmlRuntime();
    std::scoped_lock lock{runtime.mutex};
    ScopedHostBindings bindings{runtime, m_impl->file_loader, m_impl->elapsed};
    m_impl->context->UnloadAllDocuments();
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
