#include <engine/core/crash_report.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/text.hpp>
#include <engine/modding/pack_planner.hpp>
#include <engine/modding/provider_mount.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/zip/file_mount.hpp>

#include "client.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace client {

using namespace core;
using namespace sim;

namespace {

using core::PathFromUtf8;
using core::PathToUtf8;
namespace fs = std::filesystem;

constexpr usize kMaxOverlayDocBytes = usize{4u} << 20u;

void CollectProviderStageInputs(Span<const Str> specs, StrView disc_path, bool standalone, bool allow_custom_providers,
                                std::vector<modding::MountStageInput>& out) {
    if (allow_custom_providers && !specs.empty()) {
        for (const StrView spec : specs) {
            const usize eq = spec.find('=');
            if (eq == StrView::npos || eq == 0u || eq + 1u >= spec.size()) {
                throw std::runtime_error("malformed --provider spec: " + Str{spec});
            }
            const StrView lib = spec.substr(0u, eq);
            const StrView src = spec.substr(eq + 1u);
            auto mount = modding::LoadMountProvider(lib, src);
            if (!mount) {
                throw std::runtime_error("failed to mount provider " + Str{lib} + ": " + mount.error());
            }
            out.push_back(modding::MountStageInput{modding::MountLayerKind::Provider, Str{"provider:"} + Str{lib},
                                                   std::move(*mount)});
        }
        return;
    }
#ifdef DEFAULT_PROVIDER_PATH
    constexpr StrView kDefaultProvider = DEFAULT_PROVIDER_PATH;
    if (standalone || kDefaultProvider.empty() || disc_path.empty()) return;
    const auto probed = modding::ProbeMountProvider(kDefaultProvider, disc_path);
    if (!probed || !probed->probed) return;
    if (auto mount = modding::LoadMountProvider(kDefaultProvider, disc_path)) {
        out.push_back(
            modding::MountStageInput{modding::MountLayerKind::Provider, Str{"provider:default"}, std::move(*mount)});
    }
#else
    (void)disc_path;
    (void)standalone;
#endif
}

void CollectPathStageInputs(Span<const Str> paths, modding::MountLayerKind kind,
                            std::vector<modding::MountStageInput>& out) {
    for (const Str& path : paths) {
        const fs::path fs_path = PathFromUtf8(path);
        std::error_code ec;
        auto raw = fs::is_directory(fs_path, ec) ? platform::MakeDirectoryMount(fs_path)
                                                 : platform::MakeZipMount(fs_path, platform::ZipLimits::ModArchive());
        if (!raw) {
            throw std::runtime_error("failed to open mount '" + path + "': " + Str{io::VfsErrorName(raw.error())});
        }
        out.push_back(modding::MountStageInput{kind, path, std::move(*raw)});
    }
}

bool ReadVfsTextForOverlay(void* ctx, StrView path, Str& out) {
    const auto* vfs = static_cast<const io::AsyncVFS*>(ctx);
    if (vfs == nullptr || path.empty()) return false;
    auto text = io::ReadText(vfs->Snapshot(), path, kMaxOverlayDocBytes);
    if (!text) return false;
    out = std::move(*text);
    return true;
}

[[nodiscard]] constexpr StrView HostBuildCompatToken() noexcept {
#if defined(__clang__)
  #define ENGINE_COMPAT_COMPILER "clang"
#elif defined(__GNUC__)
  #define ENGINE_COMPAT_COMPILER "gcc"
#elif defined(_MSC_VER)
  #define ENGINE_COMPAT_COMPILER "msvc"
#else
  #define ENGINE_COMPAT_COMPILER "unknown"
#endif
#if defined(_LIBCPP_VERSION)
  #define ENGINE_COMPAT_STDLIB "libcxx"
#elif defined(__GLIBCXX__)
  #define ENGINE_COMPAT_STDLIB "libstdcxx"
#elif defined(_MSC_VER)
  #define ENGINE_COMPAT_STDLIB "msvcstl"
#else
  #define ENGINE_COMPAT_STDLIB "unknown"
#endif
    constexpr usize kPointerBytes64Bit = 8u;
    return sizeof(void*) == kPointerBytes64Bit
               ? StrView{"engine-abi1-" ENGINE_COMPAT_COMPILER "-" ENGINE_COMPAT_STDLIB "-64"}
               : StrView{"engine-abi1-" ENGINE_COMPAT_COMPILER "-" ENGINE_COMPAT_STDLIB "-32"};
#undef ENGINE_COMPAT_COMPILER
#undef ENGINE_COMPAT_STDLIB
}

void ValidateAdapterCompatToken(const platform::os::DynLib& adapter) {
    using BuildCompatTokenFn = cstr (*)();
    const auto token_fn = reinterpret_cast<BuildCompatTokenFn>(adapter.Symbol("engine_adapter_build_compat_token"));
    if (token_fn == nullptr) return;
    const cstr adapter_token = token_fn();
    if (adapter_token == nullptr || StrView{adapter_token} != HostBuildCompatToken()) {
        throw std::runtime_error("content adapter build-compatibility token mismatch");
    }
}

void ValidateAdapterContentSchema(const platform::os::DynLib& adapter, u64 schema) {
    if (schema == 0u) {
        throw std::runtime_error("content adapter returned invalid zero GameContent schema");
    }
    using ContentSchemaFn = u64 (*)();
    const auto schema_fn = reinterpret_cast<ContentSchemaFn>(adapter.Symbol("engine_adapter_content_schema"));
    if (schema_fn != nullptr) {
        const u64 expected = schema_fn();
        if (expected == 0u || schema != expected) {
            throw std::runtime_error("content adapter GameContent schema mismatch");
        }
    }
}

} // namespace

void StageAndPublishHostMounts(io::AsyncVFS& vfs, const Options& options) {
    const bool allow_mods = !options.vanilla && options.launch_policy.allow_mods;
    const bool allow_loose = !options.vanilla && options.launch_policy.allow_loose_overrides;
    std::vector<modding::MountStageInput> inputs;
    CollectProviderStageInputs(options.providers, options.disc, options.standalone, allow_mods, inputs);
    CollectPathStageInputs(options.packs, modding::MountLayerKind::DeclaredPack, inputs);
    if (allow_mods) {
        CollectPathStageInputs(options.mods, modding::MountLayerKind::DeclaredPack, inputs);
    }
    if (allow_loose) {
        CollectPathStageInputs(options.asset_dirs, modding::MountLayerKind::LooseDirectory, inputs);
    }
    if (inputs.empty()) return;

    auto staged = modding::PackPlanner::StageMountStack(inputs, modding::SemVer{1, 0, 0}, true);
    if (!staged) {
        throw std::runtime_error("pack/mod staging failed for '" + staged.error().pack_id +
                                 "': " + staged.error().detail);
    }
    (void)modding::PackPlanner::PublishMountStack(vfs, *staged);
}

void Client::OpenOverlay() {
    const auto& options = m_sim.options;
    if ((options.ui_backend != "document" && options.ui_document.empty()) || !OverlayHost::IsAvailable()) return;
    m_present.overlay_host = CreateOverlayHost();
    if (!m_present.overlay_host) return;
    m_present.overlay_host->SetFileLoader(OverlayFileLoader{.ctx = &m_core.vfs, .read = &ReadVfsTextForOverlay});
    if (!m_present.overlay_host->Initialize(static_cast<i32>(m_session.window_size.x),
                                            static_cast<i32>(m_session.window_size.y), "client_hud")) {
        m_present.overlay_host.reset();
        return;
    }
    (void)m_present.overlay_host->LoadDefaultSystemFonts(options.font);
    m_present.overlay_viewport = m_session.window_size;
    if (!options.ui_document.empty()) {
        if (m_present.overlay_host->LoadDocument(options.ui_document)) return;
        Str markup;
        std::ifstream doc_file(PathFromUtf8(options.ui_document), std::ios::binary);
        if (doc_file.good()) {
            markup.assign((std::istreambuf_iterator<char>(doc_file)), std::istreambuf_iterator<char>());
        } else if (auto vfs_text = io::ReadText(m_core.vfs.Snapshot(), options.ui_document, kMaxOverlayDocBytes)) {
            markup = std::move(*vfs_text);
        }
        if (!markup.empty()) (void)m_present.overlay_host->LoadDocumentFromMemory(markup);
        return;
    }
    (void)m_present.overlay_host->LoadDefaultDocument();
}

void Client::OpenGame() {
    const auto& options = m_sim.options;
    auto& bridge = m_sim.bridge;
    if (options.disc.empty()) throw std::runtime_error("game disc is required");
    Str resolved_adapter = platform::os::ResolveModulePath(options.adapter);
    if (resolved_adapter.empty()) resolved_adapter = options.adapter;
    auto adapter_lib = std::make_shared<platform::os::DynLib>();
    if (!adapter_lib->Open(resolved_adapter)) {
        throw std::runtime_error("cannot open content adapter " + options.adapter);
    }
    ValidateAdapterCompatToken(*adapter_lib);
    using LoadContentC11 =
        bool (*)(cstr, const cstr*, usize, u64*, const void**, void**, void (**)(void*), char*, usize);
    const auto load_c11 = reinterpret_cast<LoadContentC11>(adapter_lib->Symbol("engine_adapter_load_content"));
    if (!load_c11) throw std::runtime_error("content adapter does not export engine_adapter_load_content");
    std::vector<cstr> mod_ptrs;
    if (!options.vanilla) {
        mod_ptrs.reserve(options.mods.size());
        for (const auto& m : options.mods) mod_ptrs.push_back(m.c_str());
    }
    u64 schema = 0u;
    const void* raw_data = nullptr;
    void* raw_handle = nullptr;
    void (*release_fn)(void*) = nullptr;
    constexpr usize kErrorBufBytes = 512u;
    char err_buf[kErrorBufBytes]{};
    if (!load_c11(options.disc.c_str(), mod_ptrs.empty() ? nullptr : mod_ptrs.data(), mod_ptrs.size(), &schema,
                  &raw_data, &raw_handle, &release_fn, err_buf, sizeof(err_buf))) {
        throw std::runtime_error("cannot load disc content: " + Str{err_buf});
    }
    if (raw_data == nullptr || raw_handle == nullptr || release_fn == nullptr || schema == 0u) {
        if (release_fn != nullptr && raw_handle != nullptr) release_fn(raw_handle);
        throw std::runtime_error("content adapter returned incomplete GameContent payload or schema");
    }
    try {
        ValidateAdapterContentSchema(*adapter_lib, schema);
    } catch (...) {
        release_fn(raw_handle);
        throw;
    }
    bridge.content.schema = schema;
    bridge.content.data = std::shared_ptr<const void>(
        raw_data, [adapter_pin = adapter_lib, raw_handle, release_fn](const void*) noexcept {
            release_fn(raw_handle);
            (void)adapter_pin;
        });
    m_adapter = std::move(adapter_lib);
    const bool shadow_copy = options.dev_mode || (bridge.perf.mod_live_reload && !bridge.perf.vanilla_mode);
    if (!m_sim.host.LoadDynamic(options.game, nullptr, shadow_copy))
        throw std::runtime_error("cannot start game: " + bridge.frame.status_banner);
}

void Client::Report(StrView reason) const {
    const auto& options = m_sim.options;
    const auto& bridge = m_sim.bridge;
    core::CrashReportInput data;
    data.app_name = PathToUtf8(PathFromUtf8(options.game).stem());
    data.reason = reason;
    data.summary_title = bridge.frame.active_mode;
    data.raw_log = bridge.frame.status_banner;
    data.private_roots = {options.profile};
    const auto result = core::CreateCrashBundle(PathToUtf8(PathFromUtf8(options.profile) / "reports"), data);
    if (!result) throw std::runtime_error(result.error());
    std::cerr << "Diagnostic bundle " << result->share_zip_path << '\n';
}

void Client::Screenshot() const try {
    const auto& options = m_sim.options;
    const auto& bridge = m_sim.bridge;
    const auto folder = PathFromUtf8(options.profile) / "screenshots";
    fs::create_directories(folder);
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto stamp = std::chrono::duration_cast<std::chrono::microseconds>(now).count();
    const auto path = PathToUtf8(folder / (std::to_string(stamp) + ".png"));
    const auto& frame = bridge.frame;
    if (frame.images.size() == 1 && frame.triangles.empty() && frame.quads.empty()) {
        const auto& image = frame.images.front();
        const auto bytes = image.view.empty() ? ByteSpan{image.rgba} : image.view;
        std::vector<byte> pixels(bytes.begin(), bytes.end());
        if (!SavePngRgba8(path.c_str(), image.width, image.height, pixels))
            throw std::runtime_error("native PNG write failed");
    } else {
        Renderer capture;
        if (!capture.Open(nullptr, options.font.empty() ? nullptr : options.font.c_str(), options.filter))
            throw std::runtime_error("scene PNG write failed");
        capture.SetDisplayConfig(options.display);
        if (!capture.Draw(frame, m_session.window_size.x, m_session.window_size.y, path.c_str(), &bridge))
            throw std::runtime_error("scene PNG write failed");
    }
    std::cerr << "Screenshot saved to " << path << '\n';
} catch (const std::exception& e) {
    std::cerr << "Screenshot failed: " << e.what() << '\n';
}

} // namespace client
