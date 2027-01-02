#include <engine/core/blake3.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/cook/default_processors.hpp>
#include <engine/core/crash_report.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/remote_stream.hpp>
#include <engine/core/vfs/text.hpp>
#include <engine/modding/pack_planner.hpp>
#include <engine/modding/provider_mount.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/fs/source_mount.hpp>
#include <engine/platform/http/http_client.hpp>
#include <engine/platform/iso/mount.hpp>
#include <engine/platform/os.hpp>
#include <engine/platform/zip/file_mount.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>

#include "client.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <mutex>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace client {

using namespace core;
using namespace sim;

namespace {

using core::PathFromUtf8;
using core::PathToUtf8;
namespace fs = std::filesystem;

constexpr usize kMaxOverlayDocBytes = std::numeric_limits<usize>::max();
constexpr i32 kCookedOverlayMountPriority = -100;

void MountModuleDocuments(const GameHost& host, io::AsyncVFS& vfs, const Options& options) {
    const bool game_settings = !options.standalone && PathFromUtf8(options.game).filename() == DEFAULT_GAME_PATH;
    const bool module_documents =
        contract::ModuleUsesDocumentUi(host.ModuleApi()) && !options.disc.empty() && !options.standalone;
    if ((!game_settings && !module_documents) || vfs.Snapshot().Stat("ui/screens.toml")) return;

    // Installed documents are a fallback for local disc launches. Keep scripts and game rules opt-in.
    const auto bin = platform::os::ExecutableDir();
    if (bin.empty()) return;
    auto ui = platform::MakeDirectoryMount((PathFromUtf8(bin) / ".." / "packs/base/ui").lexically_normal());
    if (ui) (void)vfs.AddMount(modding::MakePrefixedMount("ui", std::move(*ui)), std::numeric_limits<i32>::lowest());
}

struct MountedChrome {
    Str path;
    Str encoded;
};

using ChromeImages = std::vector<MountedChrome>;

class ChromeImageEncoder final : public core::cook::IAssetPostProcessor {
public:
    explicit ChromeImageEncoder(std::weak_ptr<const ChromeImages> images) : m_images(std::move(images)) {}

    [[nodiscard]] StrView StageId() const noexcept override { return "chrome_image_encode"; }
    [[nodiscard]] StrView StageVersion() const noexcept override { return "1.0.0"; }
    [[nodiscard]] Str ConfigHash() const override { return core::Sha256Hex(StrView{"chrome_image_encode_v1"}); }
    [[nodiscard]] bool AppliesTo(core::cook::AssetKind kind) const noexcept override {
        return kind == core::cook::AssetKind::Texture2D;
    }
    [[nodiscard]] bool Process(const core::cook::RawExtractedAsset& input, core::cook::CookedAssetArtifact& artifact,
                               Str& err) const override {
        if (artifact.virtual_path.ends_with(".webp")) {
            if (input.raw_bytes == artifact.cooked_bytes && PreserveWebp(input.source_hash, artifact)) return true;
        } else if (!artifact.virtual_path.ends_with(".png")) {
            return true;
        }
        // The UI decoder sniffs the payload. Transformed pixels need a new lossless encoding.
        auto png = core::EncodePNG(input.width, input.height, ByteSpan{artifact.cooked_bytes});
        if (!png) {
            err = png.error();
            return false;
        }
        artifact.cooked_bytes = std::move(*png);
        artifact.output_format = "png";
        return true;
    }

private:
    [[nodiscard]] bool PreserveWebp(StrView source_hash, core::cook::CookedAssetArtifact& artifact) const {
        const auto images = m_images.lock();
        if (!images) return false;
        const auto image = std::ranges::lower_bound(*images, artifact.virtual_path, {}, &MountedChrome::path);
        if (image == images->end() || image->path != artifact.virtual_path) return false;
        constexpr usize kRiffHeaderBytes = 8u;
        const StrView payload = image->encoded;
        if (payload.size() < kRiffHeaderBytes || !payload.starts_with("RIFF") ||
            !payload.substr(kRiffHeaderBytes).starts_with("WEBP"))
            return false;
        // A rejected mount can share a path with a valid image from the adapter.
        if (core::Blake3Hex(payload) != source_hash) return false;
        const auto bytes = std::as_bytes(std::span{payload});
        artifact.cooked_bytes.assign(bytes.begin(), bytes.end());
        artifact.output_format = "webp";
        return true;
    }

    // The client keeps its cooker for inspection after the startup snapshot expires.
    std::weak_ptr<const ChromeImages> m_images;
};

enum class ChromeShape : u8 { Frame, Pointer, Panel, Solid };

struct DefaultChromeSpec {
    StrView path;
    u32 w;
    u32 h;
    ChromeShape shape;
    u8 shade;
    u8 alpha;
};

[[nodiscard]] std::vector<byte> BuildFallbackChrome(const DefaultChromeSpec& spec) {
    constexpr usize kRgbaChannels = 4u;
    constexpr u8 kOutline = 26u;
    constexpr u8 kHighlight = 242u;
    constexpr std::array<u8, 3> kBevel{kOutline, 180u, 132u};
    const auto [path, w, h, shape, shade, alpha] = spec;
    std::vector<byte> rgba(static_cast<usize>(w) * h * kRgbaChannels);
    const auto set_px = [&](u32 x, u32 y, u8 tone) {
        const usize idx = (static_cast<usize>(y) * w + x) * kRgbaChannels;
        rgba[idx] = rgba[idx + 1u] = rgba[idx + 2u] = static_cast<byte>(tone);
        rgba[idx + kRgbaChannels - 1u] = static_cast<byte>(alpha);
    };
    if (shape == ChromeShape::Pointer) {
        constexpr u32 kInset = 2u;
        const u32 mid = h / 2u;
        for (u32 y = kInset; y + kInset < h; ++y) {
            const u32 distance = std::max(y, mid) - std::min(y, mid);
            const u32 tip = w - std::min(w - kInset, kInset + distance * 2u);
            for (u32 x = kInset; x <= tip; ++x) {
                const bool edge = x == kInset || x == tip || y == kInset || y + kInset + 1u == h;
                set_px(x, y, edge ? kOutline : shade);
            }
        }
        return rgba;
    }
    for (u32 y = 0u; y < h; ++y) {
        for (u32 x = 0u; x < w; ++x) {
            const u32 edge = std::min({x, y, w - 1u - x, h - 1u - y});
            if (shape == ChromeShape::Frame) {
                if (edge < kBevel.size()) set_px(x, y, kBevel[edge]);
            } else {
                set_px(x, y, shape == ChromeShape::Panel && !edge ? kHighlight : shade);
            }
        }
    }
    return rgba;
}

using AdapterChrome = std::vector<core::cook::RawExtractedAsset>;

bool CollectAdapterChrome(void* ctx, cstr path, u32 width, u32 height, const u8* rgba, usize size) {
    if (!ctx || !path || !*path || !rgba || size == 0u) return false;
    auto& asset = static_cast<AdapterChrome*>(ctx)->emplace_back();
    asset.virtual_path = path;
    asset.kind = core::cook::AssetKind::Texture2D;
    asset.mime_or_format = "rgba8";
    asset.width = width;
    asset.height = height;
    const auto bytes = std::as_bytes(std::span{rgba, size});
    asset.raw_bytes.assign(bytes.begin(), bytes.end());
    core::SHA256Hasher hash;
    hash.Update(asset.virtual_path);
    hash.Update(StrView{"|"});
    hash.Update(bytes);
    asset.source_hash = hash.FinalizeHex();
    return true;
}

[[nodiscard]] AdapterChrome ReadAdapterChrome(const Options& options) {
    if (options.disc.empty() || options.standalone || options.adapter.empty()) return {};
    Str resolved_adapter = platform::os::ResolveModulePath(options.adapter);
    if (resolved_adapter.empty()) resolved_adapter = options.adapter;
    platform::os::DynLib adapter;
    if (!adapter.Open(resolved_adapter)) return {};
    using ExtractUiFn = bool (*)(cstr, const cstr*, usize, decltype(&CollectAdapterChrome), void*, char*, usize);
    const auto extract = reinterpret_cast<ExtractUiFn>(adapter.Symbol("engine_adapter_extract_ui_assets"));
    if (!extract) return {};

    std::vector<cstr> mods;
    if (!options.vanilla) {
        std::error_code ec;
        for (const auto& mod : options.mods) {
            if (fs::is_directory(PathFromUtf8(mod) / "emi", ec)) mods.push_back(mod.c_str());
        }
    }
    AdapterChrome images;
    constexpr usize kErrorCapacity = 256u;
    char error[kErrorCapacity]{};
    if (!extract(options.disc.c_str(), mods.empty() ? nullptr : mods.data(), mods.size(), &CollectAdapterChrome,
                 &images, error, sizeof(error)) &&
        error[0] != '\0') {
        ENGINE_LOG_CH_WARN(core::LogChannel::Engine, Str{"adapter UI chrome extraction skipped: "} + Str{error});
    }
    return images;
}

[[nodiscard]] std::vector<Str> ListChromePaths(const io::Vfs& vfs, StrView directory) {
    std::vector<Str> paths;
    if (auto list = vfs.List(directory)) {
        for (const auto& entry : *list) {
            if (!entry.directory) paths.push_back(Str{"ui/chrome/"} + entry.name);
        }
    }
    return paths;
}

class HostStartupAssetExtractor final : public core::cook::IGameAssetExtractor {
public:
    // A VFS snapshot pins mounts, but a directory's contents can change between fingerprint and cook.
    HostStartupAssetExtractor(const io::Vfs& vfs, const Options& options)
        : m_adapter(ReadAdapterChrome(options)), m_precooked(ListChromePaths(vfs, "legacy-cooked/ui/chrome")) {
        constexpr usize kMaxChromeBytes = 16u * 1024u * 1024u;
        for (auto& path : ListChromePaths(vfs, "ui/chrome")) {
            auto raw = io::ReadText(vfs, path, kMaxChromeBytes);
            if (raw && !raw->empty()) m_mounted->push_back({std::move(path), std::move(*raw)});
        }
    }

    [[nodiscard]] auto MakeImageEncoder() const { return std::make_unique<ChromeImageEncoder>(m_mounted); }

    [[nodiscard]] StrView ExtractorId() const noexcept override { return "host.startup_ui_chrome_v4"; }
    [[nodiscard]] StrView PipelineVersion() const noexcept override { return "1.2.5"; }

    [[nodiscard]] Expected<Str, Str> ComputeSourceFingerprint() const override {
        core::Blake3 hash;
        const auto field = [&](StrView value) {
            std::array<byte, sizeof(u64)> length{};
            core::StoreLe(length.data(), static_cast<u64>(value.size()));
            hash.Update(length);
            hash.Update(value);
        };
        for (const auto& [path, encoded] : *m_mounted) {
            field("mounted");
            field(path);
            field(encoded);
        }
        for (const auto& image : m_adapter) {
            field("adapter");
            field(image.virtual_path);
            field(IntToStr(image.width));
            field(IntToStr(image.height));
            field(image.source_hash);
        }
        // Pre-cooked paths suppress fallbacks. Their payloads are served directly from the original mount.
        for (const auto& path : m_precooked) {
            field("precooked");
            field(path);
        }
        return hash.FinalizeHex();
    }

    [[nodiscard]] Expected<void, Str> ExtractAssets(const AssetCallback& on_asset,
                                                    const ProgressCallback& /*on_progress*/) const override {
        ankerl::unordered_dense::set<Str> emitted;
        for (const auto& [path, encoded] : *m_mounted) {
            auto decoded = core::DecodeImage(std::as_bytes(std::span{encoded}));
            if (!decoded) continue;
            core::cook::RawExtractedAsset asset{};
            asset.virtual_path = path;
            asset.kind = core::cook::AssetKind::Texture2D;
            asset.mime_or_format = "rgba8";
            asset.width = decoded->width;
            asset.height = decoded->height;
            asset.raw_bytes = std::move(decoded->rgba8);
            asset.source_hash = path.ends_with(".webp") ? core::Blake3Hex(encoded) : core::Sha256Hex(asset.raw_bytes);
            emitted.insert(path);
            if (auto result = on_asset(std::move(asset)); !result) return result;
        }
        for (const auto& image : m_adapter) {
            if (!emitted.insert(image.virtual_path).second) continue;
            if (auto result = on_asset(image); !result) return result;
        }
        emitted.insert(m_precooked.begin(), m_precooked.end());

        constexpr std::array<DefaultChromeSpec, 6u> kDefaults{{
            {"ui/chrome/window_frame_9slice.png", 40u, 40u, ChromeShape::Frame, 0u, 255u},
            {"ui/chrome/corner_ornaments.png", 32u, 32u, ChromeShape::Panel, 180u, 235u},
            {"ui/chrome/icons_8x8.png", 16u, 16u, ChromeShape::Panel, 220u, 255u},
            {"ui/chrome/cursor_hand.png", 16u, 16u, ChromeShape::Pointer, 232u, 255u},
            {"ui/chrome/hp_ap_gauge.png", 16u, 12u, ChromeShape::Panel, 16u, 235u},
            {"ui/chrome/dividers.png", 16u, 4u, ChromeShape::Solid, 132u, 255u},
        }};
        for (const auto& spec : kDefaults) {
            const Str path_str{spec.path};
            if (emitted.contains(path_str)) continue;
            core::cook::RawExtractedAsset asset{};
            asset.virtual_path = path_str;
            asset.kind = core::cook::AssetKind::Texture2D;
            asset.mime_or_format = "rgba8";
            asset.width = spec.w;
            asset.height = spec.h;
            asset.raw_bytes = BuildFallbackChrome(spec);
            asset.source_hash = core::Sha256Hex(asset.raw_bytes);
            if (auto res = on_asset(std::move(asset)); !res) return res;
        }
        return {};
    }

private:
    AdapterChrome m_adapter;
    std::shared_ptr<ChromeImages> m_mounted = std::make_shared<ChromeImages>();
    std::vector<Str> m_precooked;
};

struct ActiveHostMountState {
    modding::StagedMountStack staged{};
    std::vector<io::Vfs::mount_id> mount_ids{};
    modding::ScriptPacks scripts{};
};

struct HostMountTracker {
    std::mutex mutex{};
    ankerl::unordered_dense::map<const io::AsyncVFS*, ActiveHostMountState> by_vfs{};
};

HostMountTracker& GlobalHostMountTracker() {
    static HostMountTracker tracker{};
    return tracker;
}

[[nodiscard]] Expected<void, Str> CollectProviderStageInputs(Span<const Str> specs, StrView disc_path, bool standalone,
                                                             bool allow_custom_providers,
                                                             std::vector<modding::MountStageInput>& out) {
    if (allow_custom_providers && !specs.empty()) {
        for (const StrView spec : specs) {
            const usize eq = spec.find('=');
            if (eq == StrView::npos || eq == 0u || eq + 1u >= spec.size()) {
                return std::unexpected(Str{"malformed --provider spec: "} + Str{spec});
            }
            const StrView lib = spec.substr(0u, eq);
            const StrView src = spec.substr(eq + 1u);
            auto mount = modding::LoadMountProvider(lib, src);
            if (!mount) {
                return std::unexpected(Str{"failed to mount provider "} + Str{lib} + ": " + mount.error());
            }
            out.push_back(modding::MountStageInput{modding::MountLayerKind::Provider, Str{"provider:"} + Str{lib},
                                                   std::move(*mount)});
        }
        return {};
    }
#ifdef DEFAULT_PROVIDER_PATH
    constexpr StrView kDefaultProvider = DEFAULT_PROVIDER_PATH;
    if (standalone || kDefaultProvider.empty() || disc_path.empty()) return {};
    const auto probed = modding::ProbeMountProvider(kDefaultProvider, disc_path);
    if (!probed || !probed->probed) return {};
    if (auto mount = modding::LoadMountProvider(kDefaultProvider, disc_path)) {
        out.push_back(
            modding::MountStageInput{modding::MountLayerKind::Provider, Str{"provider:default"}, std::move(*mount)});
    }
#else
    (void)disc_path;
    (void)standalone;
#endif
    return {};
}

[[nodiscard]] Expected<void, Str> CollectPathStageInputs(Span<const Str> paths, modding::MountLayerKind kind,
                                                         std::vector<modding::MountStageInput>& out) {
    for (const Str& path : paths) {
        const fs::path fs_path = PathFromUtf8(path);
        std::error_code ec;
        auto raw = fs::is_directory(fs_path, ec) ? platform::MakeDirectoryMount(fs_path)
                                                 : platform::MakeZipMount(fs_path, platform::ZipLimits::ModArchive());
        if (!raw) {
            return std::unexpected(Str{"failed to open mount '"} + path + "': " + Str{io::VfsErrorName(raw.error())});
        }
        out.push_back(modding::MountStageInput{kind, path, std::move(*raw)});
    }
    return {};
}

[[nodiscard]] Expected<std::vector<modding::MountStageInput>, Str> CollectHostMountInputs(const Options& options) {
    const bool allow_mods = !options.vanilla && options.launch_policy.allow_mods;
    const bool allow_loose = !options.vanilla && options.launch_policy.allow_loose_overrides;
    std::vector<modding::MountStageInput> inputs;
    if (auto ok = CollectProviderStageInputs(options.providers, options.disc, options.standalone, allow_mods, inputs);
        !ok) {
        return std::unexpected(std::move(ok.error()));
    }
    if (!options.disc.empty() && !options.standalone) {
        if (auto source_mount = platform::MakeSourceMount(PathFromUtf8(options.disc)); source_mount) {
            auto prefixed = modding::MakePrefixedMount("disc", std::move(*source_mount));
            inputs.push_back(modding::MountStageInput{modding::MountLayerKind::Provider, "provider:source-disc",
                                                      std::move(prefixed)});
        }
    }
    if (!options.disc_url.empty()) {
        auto source = io::RemoteRangeDiscSource::ConnectConditional(options.disc_url, platform::HttpGetConditional);
        if (!source) return std::unexpected(Str{"cannot open remote disc: "} + Str{io::VfsErrorName(source.error())});
        auto mount = platform::MakeIsoMount(std::move(*source));
        if (!mount) return std::unexpected(Str{"cannot mount remote disc: "} + Str{io::VfsErrorName(mount.error())});
        inputs.push_back({modding::MountLayerKind::Provider, "provider:remote-disc", std::move(*mount)});
    }
    if (!options.vfs_url.empty()) {
        auto mount = io::RemoteVfsMount::ConnectConditional(options.vfs_url, platform::HttpGetConditional);
        if (!mount) return std::unexpected(Str{"cannot mount remote VFS: "} + Str{io::VfsErrorName(mount.error())});
        inputs.push_back({modding::MountLayerKind::Provider, "provider:remote-vfs", std::move(*mount)});
    }
    std::vector<Str> effective_packs = modding::FilterSupersededLegacyArchives(options.packs);
    if (allow_mods && !options.mods.empty() && effective_packs.empty()) {
        // When a mod pack is launched standalone via --mod, auto-include a sibling base pack if present
        // so declared pack dependencies resolve cleanly without requiring an explicit --pack flag.
        std::error_code ec;
        for (const Str& mod_path : options.mods) {
            const fs::path mp = PathFromUtf8(mod_path);
            const fs::path sibling_base = mp.parent_path() / "base";
            if (fs::is_regular_file(sibling_base / "pack.toml", ec) && !ec) {
                const Str base_utf8 = PathToUtf8(sibling_base);
                const bool already_mod = std::ranges::any_of(options.mods, [&](const Str& existing) {
                    std::error_code eq_ec;
                    return fs::equivalent(PathFromUtf8(existing), sibling_base, eq_ec) && !eq_ec;
                });
                if (!already_mod) {
                    effective_packs.push_back(base_utf8);
                    break;
                }
            }
        }
    }
    if (auto ok = CollectPathStageInputs(effective_packs, modding::MountLayerKind::DeclaredPack, inputs); !ok) {
        return std::unexpected(std::move(ok.error()));
    }
    if (allow_mods) {
        std::vector<Str> effective_mods = modding::FilterSupersededLegacyArchives(options.mods);
        if (auto ok = CollectPathStageInputs(effective_mods, modding::MountLayerKind::DeclaredPack, inputs); !ok) {
            return std::unexpected(std::move(ok.error()));
        }
    }
    if (allow_loose) {
        if (auto ok = CollectPathStageInputs(options.asset_dirs, modding::MountLayerKind::LooseDirectory, inputs);
            !ok) {
            return std::unexpected(std::move(ok.error()));
        }
    }
    return inputs;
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

io::Vfs StageAndPublishHostMounts(io::AsyncVFS& vfs, const Options& options) {
    auto inputs = CollectHostMountInputs(options);
    if (!inputs) {
        throw std::runtime_error(inputs.error());
    }
    if (inputs->empty()) return {};

    auto staged = modding::PackPlanner::StageMountStack(*inputs, modding::SemVer{1, 0, 0}, true);
    if (!staged) {
        throw std::runtime_error("pack/mod staging failed for '" + staged.error().pack_id +
                                 "': " + staged.error().detail);
    }
    auto scripts = modding::PrepareScriptPacks(*staged, !options.vanilla && options.launch_policy.allow_scripts);
    if (!scripts) throw std::runtime_error(scripts.error());
    std::scoped_lock lock{GlobalHostMountTracker().mutex};
    ActiveHostMountState& state = GlobalHostMountTracker().by_vfs[&vfs];
    (void)modding::PackPlanner::PublishMountStack(vfs, *staged, &state.mount_ids);
    state.scripts = std::move(*scripts);
    state.staged = std::move(*staged);
    return modding::PublishPackOrderMounts(vfs, state.scripts, &state.mount_ids);
}

namespace {

constexpr StrView kCookCacheBinaryIndex = "index.obck";
constexpr StrView kCookCacheLegacyIndex = "index.json";

[[nodiscard]] Opt<Str> ReadCookCacheFile(const fs::path& path) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec) || ec) return std::nullopt;
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    return Str((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// Prefers the BLAKE3-sealed 'OBCK' binary index and falls back to a legacy JSON index once.
[[nodiscard]] bool LoadStartupCookCache(core::cook::StartupAssetCooker& cooker, const fs::path& cache_dir) {
    if (const auto blob = ReadCookCacheFile(cache_dir / kCookCacheBinaryIndex)) {
        auto loaded = cooker.LoadCacheIndexBinary(std::as_bytes(std::span{*blob}));
        if (loaded) return true;
        ENGINE_LOG_CH_WARN(core::LogChannel::Engine, Str{"startup cook cache load skipped: "} + loaded.error());
    }
    const auto legacy = ReadCookCacheFile(cache_dir / kCookCacheLegacyIndex);
    if (!legacy) return false;
    if (auto loaded = cooker.LoadCacheIndexJson(*legacy); !loaded) {
        ENGINE_LOG_CH_WARN(core::LogChannel::Engine, Str{"startup cook legacy cache load skipped: "} + loaded.error());
    }
    return false;
}

void PersistStartupCookCache(const core::cook::StartupAssetCooker& cooker, const fs::path& cache_dir) {
    std::error_code ec;
    fs::create_directories(cache_dir, ec);
    const std::vector<byte> serialized = cooker.SerializeCacheIndexBinaryCompressed();
    std::ofstream out(cache_dir / kCookCacheBinaryIndex, std::ios::binary | std::ios::trunc);
    if (!out.write(reinterpret_cast<const char*>(serialized.data()), static_cast<std::streamsize>(serialized.size()))) {
        return;
    }
    out.close();
    fs::remove(cache_dir / kCookCacheLegacyIndex, ec);
}

} // namespace

void RunClientStartupAssetCook(io::AsyncVFS& vfs, core::cook::StartupAssetCooker& cooker, const Options& options,
                               core::cook::CookRunSummary& out_summary) {
    HostStartupAssetExtractor extractor{vfs.Snapshot(), options};
    cooker.ClearPostProcessors();
    cooker.AddPostProcessor(std::make_unique<core::cook::PixelFaithfulTexturePostProcessor>());
    cooker.AddPostProcessor(extractor.MakeImageEncoder());
    cooker.AddPostProcessor(std::make_unique<core::cook::SurfaceMaterialDescriptorPostProcessor>());
    cooker.AddPostProcessor(std::make_unique<core::cook::AudioNormalizationPostProcessor>());
    cooker.AddPostProcessor(std::make_unique<core::cook::SchemaDataTablePostProcessor>());

    const fs::path cache_dir = PathFromUtf8(options.profile) / "cook_cache";
    const bool cache_loaded = LoadStartupCookCache(cooker, cache_dir);

    auto cooked = cooker.RunStartupCook(extractor);
    if (!cooked) {
        ENGINE_LOG_CH_WARN(core::LogChannel::Engine, Str{"startup asset cook failed: "} + cooked.error());
        out_summary = {};
        return;
    }
    out_summary = *cooked;
    if (!out_summary.warm_boot_fast_path || !cache_loaded) PersistStartupCookCache(cooker, cache_dir);
    if (auto cooked_mount = cooker.BuildReadOnlyMount(); cooked_mount != nullptr) {
        (void)vfs.AddMount(std::move(cooked_mount), kCookedOverlayMountPriority, "legacy_cooked");
    }
}

Expected<u64, Str> ReloadHostMountsAndMods(io::AsyncVFS& vfs, sim::GameHost& host, const Options& options) {
    if (options.vanilla || !options.launch_policy.allow_mods || !options.launch_policy.allow_scripts) {
        return std::unexpected(Str{"mod reload is disabled under --vanilla or locked launch policy"});
    }
    auto inputs = CollectHostMountInputs(options);
    if (!inputs) {
        return std::unexpected(std::move(inputs.error()));
    }
    auto staged = modding::PackPlanner::StageMountStack(*inputs, modding::SemVer{1, 0, 0}, true);
    if (!staged) {
        return std::unexpected(Str{"pack/mod staging failed for '"} + staged.error().pack_id +
                               "': " + staged.error().detail);
    }

    auto scripts = modding::PrepareScriptPacks(*staged, !options.vanilla && options.launch_policy.allow_scripts);
    if (!scripts) return std::unexpected(std::move(scripts.error()));
    ActiveHostMountState previous{};
    std::vector<io::Vfs::mount_id> active_ids;
    {
        std::scoped_lock lock{GlobalHostMountTracker().mutex};
        if (const auto it = GlobalHostMountTracker().by_vfs.find(&vfs); it != GlobalHostMountTracker().by_vfs.end()) {
            previous = it->second;
            active_ids = previous.mount_ids;
        }
    }

    (void)modding::PackPlanner::PublishMountStack(vfs, *staged, &active_ids);
    host.SetPackVfs(modding::PublishPackOrderMounts(vfs, *scripts, &active_ids));

    std::vector<StrView> mod_views;
    mod_views.reserve(scripts->packs.size());
    for (const auto& pack : scripts->packs) mod_views.emplace_back(pack.first);

    if (!host.ReloadMods(mod_views)) {
        // Restore the previous mount stack so both AsyncVFS and module state remain untouched on failure.
        (void)modding::PackPlanner::PublishMountStack(vfs, std::as_const(previous.staged), &active_ids);
        host.SetPackVfs(modding::PublishPackOrderMounts(vfs, previous.scripts, &active_ids));
        previous.mount_ids = std::move(active_ids);
        std::scoped_lock lock{GlobalHostMountTracker().mutex};
        GlobalHostMountTracker().by_vfs[&vfs] = std::move(previous);
        return std::unexpected(Str{"game module rejected mod reload"});
    }

    const u64 generation = staged->generation;
    {
        std::scoped_lock lock{GlobalHostMountTracker().mutex};
        GlobalHostMountTracker().by_vfs[&vfs] =
            ActiveHostMountState{std::move(*staged), std::move(active_ids), std::move(*scripts)};
    }
    return generation;
}

void Client::ApplySettingsBodyClasses() const {
    auto* host = m_present.overlay_host.get();
    if (host == nullptr || !host->IsInitialized()) return;
    host->SetBodyClass("high-contrast", m_present.settings_ui.HighContrastEnabled());
    host->SetBodyClass("reduced-motion", m_present.settings_ui.ReducedMotionEnabled());
    host->SetBodyClass("safe-clamp-16x9", m_present.settings_ui.SafeClamp16x9Enabled());
}

void Client::LoadPackOverlayScreens() {
    if (!m_present.overlay_host) return;
    m_present.overlay_host->UnloadAllDocuments();
    m_present.component_registry.Clear();
    m_present.screen_registry.Clear();
    m_present.ui_router.Clear();

    const io::Vfs snap = m_core.vfs.Snapshot();

    // 1. Register reusable pack components from ui/components/*.rml before loading screens.
    if (const auto comp_entries = snap.List("ui/components"); comp_entries) {
        std::vector<Str> comp_files;
        for (const io::DirEntry& entry : *comp_entries) {
            if (!entry.directory && entry.name.ends_with(".rml")) comp_files.push_back(entry.name);
        }
        std::ranges::sort(comp_files);
        for (const Str& file : comp_files) {
            if (auto markup = io::ReadText(snap, Str{"ui/components/"} + file, kMaxOverlayDocBytes);
                markup && !markup->empty()) {
                const StrView stem = StrView{file}.substr(0u, file.size() - 4u);
                (void)m_present.component_registry.RegisterFromMarkup(stem, *markup);
            }
        }
    }

    // 2. Load data-driven screen manifest ui/screens.toml when present.
    if (auto manifest = io::ReadText(snap, "ui/screens.toml", kMaxOverlayDocBytes); manifest && !manifest->empty()) {
        Str manifest_err{};
        if (!m_present.screen_registry.LoadManifestToml(*manifest, ui::kBuiltinOverlayOwnerPackId,
                                                        ui::kBuiltinOverlayGeneration, &manifest_err)) {
            ENGINE_LOG_CH_WARN(core::LogChannel::Engine, "ui/screens.toml parse warning: " + manifest_err);
        }
    }

    m_present.overlay_host->SetComponentRegistry(&m_present.component_registry);
    m_present.overlay_host->SetScreenRegistry(&m_present.screen_registry);
    m_present.ui_router.BindRegistry(&m_present.screen_registry);

    // 3. Preload all pack screens hidden so they stay zero-cost until activated via UiRouter.
    const auto entries = snap.List("ui/screens");
    if (!entries) return;
    std::vector<Str> rml_files;
    for (const io::DirEntry& entry : *entries) {
        if (!entry.directory && entry.name.ends_with(".rml")) {
            rml_files.push_back(entry.name);
        }
    }
    std::ranges::sort(rml_files);
    for (const Str& file : rml_files) {
        (void)m_present.overlay_host->LoadDocumentHidden(Str{"ui/screens/"} + file);
    }
    ApplySettingsBodyClasses();
}

void Client::LoadSettingsTranslations() {
    const auto& options = m_sim.options;
    const auto& services = m_sim.host.Services();
    if (!options.lang.empty() && (services.capability_flags & contract::kServiceCapPackVFS)) {
        if (const auto order = sim::ReadScriptPackOrder(&services, {}); order) {
            auto strings = sim::ReadPackTranslations(&services, *order, options.lang);
            if (strings)
                m_present.settings_ui.SetTranslations(std::move(*strings));
            else
                ENGINE_LOG_CH_WARN(core::LogChannel::Mods, strings.error());
        }
    }
}

void Client::OpenOverlay() {
    const auto& options = m_sim.options;
    const bool vanilla_locked = options.vanilla || m_sim.bridge.perf.vanilla_mode || options.preset == "classic";
    const auto backend = static_cast<settings::MenuBackend>(m_present.settings.ui.menu_backend);
    bool documents = contract::ModuleUsesDocumentUi(m_sim.host.ModuleApi());
    if (backend != settings::MenuBackend::Auto) documents = backend == settings::MenuBackend::Modern;
    if (!options.ui_backend.empty()) documents = options.ui_backend == "document";
    m_present.document_ui_enabled = !vanilla_locked && (documents || !options.ui_document.empty());
    m_present.settings_ui.Initialize(&m_present.settings, m_session.window_size, m_present.document_ui_enabled,
                                     vanilla_locked);
    if (vanilla_locked || !OverlayHost::IsAvailable()) return;
    LoadSettingsTranslations();
    MountModuleDocuments(m_sim.host, m_core.vfs, options);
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
    // Bind settings before parsing the pack or an explicit preview document.
    m_present.settings_ui.SyncViewModel(*m_present.overlay_host);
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
    if (m_present.document_ui_enabled) {
        (void)m_present.overlay_host->LoadDefaultDocument();
    }
}

void Client::OpenGame() {
    const auto& options = m_sim.options;
    auto& bridge = m_sim.bridge;
    const bool shadow_copy = options.dev_mode || (bridge.perf.mod_live_reload && !bridge.perf.vanilla_mode);
    // Remote VFS packs and remote HTTP optical discs stream directly through AsyncVFS without a local disc adapter.
    if (options.disc.empty() && (!options.disc_url.empty() || !options.vfs_url.empty())) {
        if (!m_sim.host.LoadDynamic(options.game, nullptr, shadow_copy))
            throw std::runtime_error("cannot start game: " + bridge.frame.status_banner);
        return;
    }
    const Str& content_source = !options.disc.empty() ? options.disc : options.disc_url;
    if (content_source.empty()) throw std::runtime_error("game disc is required");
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
    // Mod packs mount strictly into AsyncVFS; only legacy raw disc-override directories containing
    // an emi/ subdirectory are passed to the disc content adapter.
    std::vector<cstr> mod_ptrs;
    if (!options.vanilla) {
        std::error_code ec;
        mod_ptrs.reserve(options.mods.size());
        for (const auto& m : options.mods) {
            if (fs::is_directory(PathFromUtf8(m) / "emi", ec) && !ec) {
                mod_ptrs.push_back(m.c_str());
            }
        }
    }
    u64 schema = 0u;
    const void* raw_data = nullptr;
    void* raw_handle = nullptr;
    void (*release_fn)(void*) = nullptr;
    constexpr usize kErrorBufBytes = 512u;
    char err_buf[kErrorBufBytes]{};
    if (!load_c11(content_source.c_str(), mod_ptrs.empty() ? nullptr : mod_ptrs.data(), mod_ptrs.size(), &schema,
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
