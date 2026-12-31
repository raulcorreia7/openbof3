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
#include <engine/platform/zip/file_mount.hpp>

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
#include <stdexcept>
#include <vector>

namespace client {

using namespace core;
using namespace sim;

namespace {

using core::PathFromUtf8;
using core::PathToUtf8;
namespace fs = std::filesystem;

constexpr usize kMaxOverlayDocBytes = std::numeric_limits<usize>::max();
constexpr i32 kPrefixedModMountPriority = 200;
constexpr i32 kCookedOverlayMountPriority = -100;

// Exposes an existing read-only mount under a virtual root prefix (e.g. "mods/<pack_id>")
// so multi-pack stacks keep each pack's scripts and manifests addressable without root shadowing.
class PrefixedMount final : public io::Mount {
public:
    PrefixedMount(Str prefix, std::shared_ptr<const io::Mount> inner)
        : m_prefix(std::move(prefix)), m_inner(std::move(inner)) {}

    Expected<io::EntryInfo, io::VfsError> Stat(StrView path) const override {
        if (!m_inner) return std::unexpected(io::VfsError::NotFound);
        if (path == m_prefix || (m_prefix.starts_with(path) && !path.empty() && m_prefix[path.size()] == '/')) {
            return io::EntryInfo{.size = 0u, .directory = true};
        }
        const auto rel = StripPrefix(path);
        if (!rel) return std::unexpected(io::VfsError::NotFound);
        return m_inner->Stat(*rel);
    }

    Expected<std::unique_ptr<io::ByteSource>, io::VfsError> Open(StrView path) const override {
        if (!m_inner) return std::unexpected(io::VfsError::NotFound);
        const auto rel = StripPrefix(path);
        if (!rel || rel->empty()) return std::unexpected(io::VfsError::NotFound);
        return m_inner->Open(*rel);
    }

    Expected<std::vector<io::DirEntry>, io::VfsError> List(StrView directory) const override {
        if (!m_inner) return std::unexpected(io::VfsError::NotFound);
        if (directory.empty()) {
            const usize slash = m_prefix.find('/');
            const StrView top = slash == StrView::npos ? StrView{m_prefix} : StrView{m_prefix}.substr(0u, slash);
            return std::vector<io::DirEntry>{io::DirEntry{.name = Str{top}, .directory = true}};
        }
        if (directory == m_prefix) {
            return m_inner->List("");
        }
        if (m_prefix.starts_with(directory) && m_prefix[directory.size()] == '/') {
            const StrView rest = StrView{m_prefix}.substr(directory.size() + 1u);
            const usize slash = rest.find('/');
            const StrView child = slash == StrView::npos ? rest : rest.substr(0u, slash);
            return std::vector<io::DirEntry>{io::DirEntry{.name = Str{child}, .directory = true}};
        }
        const auto rel = StripPrefix(directory);
        if (!rel) return std::unexpected(io::VfsError::NotFound);
        return m_inner->List(*rel);
    }

private:
    [[nodiscard]] Opt<StrView> StripPrefix(StrView path) const noexcept {
        if (path == m_prefix) return StrView{};
        if (path.size() > m_prefix.size() && path.starts_with(m_prefix) && path[m_prefix.size()] == '/') {
            return path.substr(m_prefix.size() + 1u);
        }
        return std::nullopt;
    }

    Str m_prefix{};
    std::shared_ptr<const io::Mount> m_inner{};
};

void PublishPackOrderMounts(io::AsyncVFS& vfs, const modding::StagedMountStack& staged,
                            std::vector<io::Vfs::mount_id>& out_ids, std::vector<Str>* out_mod_prefixes = nullptr) {
    Str order_manifest;
    if (out_mod_prefixes != nullptr) out_mod_prefixes->clear();
    for (const modding::StagedMountEntry& entry : staged.entries) {
        if (entry.layer_kind != modding::MountLayerKind::DeclaredPack || entry.mount == nullptr || entry.id.empty()) {
            continue;
        }
        const Str prefix = Str{"mods/"} + entry.id;
        auto wrapped = std::make_shared<PrefixedMount>(prefix, entry.mount);
        out_ids.push_back(vfs.AddMount(std::move(wrapped), kPrefixedModMountPriority, prefix));
        order_manifest += prefix;
        order_manifest.push_back('\n');
        if (out_mod_prefixes != nullptr) out_mod_prefixes->push_back(prefix);
    }
    if (!order_manifest.empty()) {
        std::vector<byte> bytes(order_manifest.size());
        for (usize i = 0u; i < order_manifest.size(); ++i) {
            bytes[i] = static_cast<byte>(order_manifest[i]);
        }
        if (auto mem = io::MakeMemoryMount({io::NamedBytes{"mods/.pack_order", std::move(bytes)}}); mem) {
            out_ids.push_back(vfs.AddMount(std::move(*mem), kPrefixedModMountPriority + 1, "mods/.pack_order"));
        }
    }
}

class PngEncodeTexturePostProcessor final : public core::cook::IAssetPostProcessor {
public:
    [[nodiscard]] StrView StageId() const noexcept override { return "png_encode_texture"; }
    [[nodiscard]] StrView StageVersion() const noexcept override { return "1.0.0"; }
    [[nodiscard]] Str ConfigHash() const override { return core::Sha256Hex(StrView{"png_encode_v1"}); }
    [[nodiscard]] bool AppliesTo(core::cook::AssetKind kind) const noexcept override {
        return kind == core::cook::AssetKind::Texture2D;
    }
    [[nodiscard]] bool Process(const core::cook::RawExtractedAsset& input, core::cook::CookedAssetArtifact& artifact,
                               Str& err) const override {
        if (!artifact.virtual_path.ends_with(".png")) return true;
        auto png = core::EncodePNG(input.width, input.height, ByteSpan{artifact.cooked_bytes});
        if (!png) {
            err = png.error();
            return false;
        }
        artifact.cooked_bytes = std::move(*png);
        artifact.output_format = "png";
        return true;
    }
};

[[nodiscard]] std::vector<byte> BuildBeveledFrameRgba(u32 w, u32 h) {
    std::vector<byte> rgba(static_cast<usize>(w) * h * 4u, byte{0});
    const auto set_px = [&](u32 x, u32 y, u8 r, u8 g, u8 b, u8 a) {
        const usize idx = (static_cast<usize>(y) * w + x) * 4u;
        rgba[idx] = static_cast<byte>(r);
        rgba[idx + 1u] = static_cast<byte>(g);
        rgba[idx + 2u] = static_cast<byte>(b);
        rgba[idx + 3u] = static_cast<byte>(a);
    };
    for (u32 y = 0u; y < h; ++y) {
        for (u32 x = 0u; x < w; ++x) {
            const u32 edge = std::min({x, y, w - 1u - x, h - 1u - y});
            if (edge == 0u) {
                set_px(x, y, 24u, 26u, 20u, 255u);
            } else if (edge == 1u) {
                set_px(x, y, 186u, 180u, 140u, 255u);
            } else if (edge == 2u) {
                set_px(x, y, 136u, 132u, 100u, 255u);
            } else {
                set_px(x, y, 0u, 0u, 0u, 0u);
            }
        }
    }
    return rgba;
}

[[nodiscard]] std::vector<byte> BuildSolidChromeRgba(u32 w, u32 h, u8 r, u8 g, u8 b, u8 a, bool border) {
    std::vector<byte> rgba(static_cast<usize>(w) * h * 4u, byte{0});
    for (u32 y = 0u; y < h; ++y) {
        for (u32 x = 0u; x < w; ++x) {
            const bool on_edge = border && (x == 0u || y == 0u || x + 1u == w || y + 1u == h);
            const usize idx = (static_cast<usize>(y) * w + x) * 4u;
            rgba[idx] = static_cast<byte>(on_edge ? 236u : r);
            rgba[idx + 1u] = static_cast<byte>(on_edge ? 242u : g);
            rgba[idx + 2u] = static_cast<byte>(on_edge ? 255u : b);
            rgba[idx + 3u] = static_cast<byte>(a);
        }
    }
    return rgba;
}

[[nodiscard]] std::vector<byte> BuildPointerCursorRgba(u32 w, u32 h) {
    std::vector<byte> rgba(static_cast<usize>(w) * h * 4u, byte{0});
    const auto set_px = [&](u32 x, u32 y, u8 r, u8 g, u8 b, u8 a) {
        const usize idx = (static_cast<usize>(y) * w + x) * 4u;
        rgba[idx] = static_cast<byte>(r);
        rgba[idx + 1u] = static_cast<byte>(g);
        rgba[idx + 2u] = static_cast<byte>(b);
        rgba[idx + 3u] = static_cast<byte>(a);
    };
    const i32 mid = static_cast<i32>(h) / 2;
    for (u32 y = 2u; y + 2u < h; ++y) {
        const i32 dist = std::abs(static_cast<i32>(y) - mid);
        const i32 max_x = std::max(2, static_cast<i32>(w) - 2 - dist * 2);
        for (i32 x = 2; x <= max_x; ++x) {
            const bool edge = (x == 2 || x == max_x || y == 2u || y + 3u == h);
            set_px(static_cast<u32>(x), y, edge ? 26u : 246u, edge ? 28u : 232u, edge ? 34u : 184u, 255u);
        }
    }
    return rgba;
}

class HostStartupAssetExtractor final : public core::cook::IGameAssetExtractor {
public:
    HostStartupAssetExtractor(const io::Vfs& vfs, const Options& options) : m_vfs(vfs), m_options(options) {}

    [[nodiscard]] StrView ExtractorId() const noexcept override { return "host.startup_ui_chrome_v3"; }
    [[nodiscard]] StrView PipelineVersion() const noexcept override { return "1.0.0"; }

    [[nodiscard]] Expected<Str, Str> ComputeSourceFingerprint() const override {
        core::SHA256Hasher hasher;
        hasher.Update(StrView{"host_cook_v3|"});
        hasher.Update(m_options.disc);
        hasher.Update(StrView{"|adapter:"});
        hasher.Update(m_options.adapter);
        std::error_code ec;
        if (!m_options.disc.empty()) {
            const fs::path dp = PathFromUtf8(m_options.disc);
            if (fs::is_regular_file(dp, ec) && !ec) {
                const auto sz = fs::file_size(dp, ec);
                if (!ec) hasher.Update(IntToStr(sz));
            }
        }
        for (const Str& p : m_options.packs) {
            hasher.Update(StrView{"|pack:"});
            hasher.Update(p);
        }
        for (const Str& m : m_options.mods) {
            hasher.Update(StrView{"|mod:"});
            hasher.Update(m);
        }
        if (auto list = m_vfs.List("ui/chrome"); list) {
            for (const auto& entry : *list) {
                if (!entry.directory) {
                    hasher.Update(StrView{"|chrome:"});
                    hasher.Update(entry.name);
                }
            }
        }
        return hasher.FinalizeHex();
    }

    [[nodiscard]] Expected<void, Str> ExtractAssets(const AssetCallback& on_asset,
                                                    const ProgressCallback& /*on_progress*/) const override {
        constexpr usize kMaxChromeBytes = 16u * 1024u * 1024u;
        ankerl::unordered_dense::set<Str> emitted;

        // First cook any raw UI chrome PNG/WebP assets present in mounted packs.
        if (auto list = m_vfs.List("ui/chrome"); list) {
            for (const auto& entry : *list) {
                if (entry.directory) continue;
                const Str vpath = Str{"ui/chrome/"} + entry.name;
                auto raw = io::ReadText(m_vfs, vpath, kMaxChromeBytes);
                if (!raw || raw->empty()) continue;
                auto decoded = core::DecodeImage(ByteSpan{reinterpret_cast<const byte*>(raw->data()), raw->size()});
                if (!decoded) continue;
                core::cook::RawExtractedAsset asset{};
                asset.virtual_path = vpath;
                asset.kind = core::cook::AssetKind::Texture2D;
                asset.mime_or_format = "rgba8";
                asset.width = decoded->width;
                asset.height = decoded->height;
                asset.raw_bytes = std::move(decoded->rgba8);
                asset.source_hash = core::Sha256Hex(asset.raw_bytes);
                emitted.insert(vpath);
                if (auto res = on_asset(std::move(asset)); !res) return res;
            }
        }

        // Extract real disc UI chrome and portrait textures via the optional content adapter C11 hook.
        if (!m_options.disc.empty() && !m_options.standalone && !m_options.adapter.empty()) {
            Str resolved_adapter = platform::os::ResolveModulePath(m_options.adapter);
            if (resolved_adapter.empty()) resolved_adapter = m_options.adapter;
            platform::os::DynLib adapter_lib;
            if (adapter_lib.Open(resolved_adapter)) {
                using ExtractUiFn = bool (*)(cstr, const cstr*, usize,
                                             bool (*)(void*, cstr, u32, u32, const u8*, usize), void*, char*, usize);
                if (const auto extract_fn =
                        reinterpret_cast<ExtractUiFn>(adapter_lib.Symbol("engine_adapter_extract_ui_assets"));
                    extract_fn != nullptr) {
                    struct CallbackCtx {
                        const AssetCallback* on_asset = nullptr;
                        ankerl::unordered_dense::set<Str>* emitted = nullptr;
                        Expected<void, Str> status{};
                    } cb_ctx{&on_asset, &emitted, {}};
                    const auto sink = [](void* raw_ctx, cstr virtual_path, u32 width, u32 height, const u8* rgba,
                                         usize rgba_bytes) -> bool {
                        auto* ctx = static_cast<CallbackCtx*>(raw_ctx);
                        if (!ctx || !virtual_path || !*virtual_path || !rgba || rgba_bytes == 0u) return false;
                        Str vpath{virtual_path};
                        if (ctx->emitted->contains(vpath)) return true;
                        core::cook::RawExtractedAsset asset{};
                        asset.virtual_path = vpath;
                        asset.kind = core::cook::AssetKind::Texture2D;
                        asset.mime_or_format = "rgba8";
                        asset.width = width;
                        asset.height = height;
                        asset.raw_bytes.resize(rgba_bytes);
                        for (usize i = 0u; i < rgba_bytes; ++i) asset.raw_bytes[i] = static_cast<byte>(rgba[i]);
                        core::SHA256Hasher h;
                        h.Update(vpath);
                        h.Update(StrView{"|"});
                        h.Update(asset.raw_bytes);
                        asset.source_hash = h.FinalizeHex();
                        ctx->emitted->insert(std::move(vpath));
                        ctx->status = (*ctx->on_asset)(std::move(asset));
                        return ctx->status.has_value();
                    };
                    std::vector<cstr> mod_ptrs;
                    if (!m_options.vanilla) {
                        std::error_code ec;
                        for (const auto& m : m_options.mods) {
                            if (fs::is_directory(PathFromUtf8(m) / "emi", ec) && !ec) mod_ptrs.push_back(m.c_str());
                        }
                    }
                    constexpr usize kErrBuf = 256u;
                    char err_buf[kErrBuf]{};
                    const bool ok = extract_fn(m_options.disc.c_str(), mod_ptrs.empty() ? nullptr : mod_ptrs.data(),
                                               mod_ptrs.size(), sink, &cb_ctx, err_buf, sizeof(err_buf));
                    if (!cb_ctx.status) return cb_ctx.status;
                    if (!ok && err_buf[0] != '\0') {
                        ENGINE_LOG_CH_WARN(core::LogChannel::Engine,
                                           Str{"adapter UI chrome extraction skipped: "} + Str{err_buf});
                    }
                }
            }
        }

        // Skip synthetic fallbacks for any real disc-extracted textures already mounted in legacy-cooked/ui/chrome/.
        if (auto cooked_list = m_vfs.List("legacy-cooked/ui/chrome"); cooked_list) {
            for (const auto& entry : *cooked_list) {
                if (!entry.directory) emitted.insert(Str{"ui/chrome/"} + entry.name);
            }
        }

        // Supply clean pixel-faithful beveled UI chrome defaults for any missing spritesheet targets.
        struct DefaultChromeSpec {
            StrView path;
            u32 w;
            u32 h;
            bool beveled;
            bool pointer;
            u8 r;
            u8 g;
            u8 b;
            u8 a;
            bool border;
        };
        constexpr std::array<DefaultChromeSpec, 6u> kDefaults{{
            {"ui/chrome/window_frame_9slice.png", 40u, 40u, true, false, 28u, 30u, 24u, 242u, true},
            {"ui/chrome/corner_ornaments.png", 32u, 32u, false, false, 186u, 180u, 140u, 235u, true},
            {"ui/chrome/icons_8x8.png", 16u, 16u, false, false, 243u, 221u, 94u, 255u, true},
            {"ui/chrome/cursor_hand.png", 16u, 16u, false, true, 246u, 232u, 184u, 255u, true},
            {"ui/chrome/hp_ap_gauge.png", 16u, 12u, false, false, 14u, 16u, 12u, 235u, true},
            {"ui/chrome/dividers.png", 16u, 4u, false, false, 136u, 132u, 100u, 255u, false},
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
            asset.raw_bytes = spec.beveled ? BuildBeveledFrameRgba(spec.w, spec.h)
                                           : (spec.pointer ? BuildPointerCursorRgba(spec.w, spec.h)
                                                           : BuildSolidChromeRgba(spec.w, spec.h, spec.r, spec.g,
                                                                                  spec.b, spec.a, spec.border));
            asset.source_hash = core::Sha256Hex(asset.raw_bytes);
            if (auto res = on_asset(std::move(asset)); !res) return res;
        }
        return {};
    }

private:
    const io::Vfs& m_vfs;
    const Options& m_options;
};

struct ActiveHostMountState {
    modding::StagedMountStack staged{};
    std::vector<io::Vfs::mount_id> mount_ids{};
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

[[nodiscard]] Expected<std::vector<modding::MountStageInput>, Str>
CollectHostMountInputs(const Options& options, std::vector<Str>* out_effective_mods = nullptr) {
    const bool allow_mods = !options.vanilla && options.launch_policy.allow_mods;
    const bool allow_loose = !options.vanilla && options.launch_policy.allow_loose_overrides;
    std::vector<modding::MountStageInput> inputs;
    if (auto ok = CollectProviderStageInputs(options.providers, options.disc, options.standalone, allow_mods, inputs);
        !ok) {
        return std::unexpected(std::move(ok.error()));
    }
    if (!options.disc.empty() && !options.standalone) {
        if (auto source_mount = platform::MakeSourceMount(PathFromUtf8(options.disc)); source_mount) {
            auto prefixed = std::make_shared<PrefixedMount>("disc", std::move(*source_mount));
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
        if (out_effective_mods != nullptr) *out_effective_mods = std::move(effective_mods);
    } else if (out_effective_mods != nullptr) {
        out_effective_mods->clear();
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

void StageAndPublishHostMounts(io::AsyncVFS& vfs, const Options& options) {
    auto inputs = CollectHostMountInputs(options);
    if (!inputs) {
        throw std::runtime_error(inputs.error());
    }
    if (inputs->empty()) return;

    auto staged = modding::PackPlanner::StageMountStack(*inputs, modding::SemVer{1, 0, 0}, true);
    if (!staged) {
        throw std::runtime_error("pack/mod staging failed for '" + staged.error().pack_id +
                                 "': " + staged.error().detail);
    }
    std::scoped_lock lock{GlobalHostMountTracker().mutex};
    ActiveHostMountState& state = GlobalHostMountTracker().by_vfs[&vfs];
    (void)modding::PackPlanner::PublishMountStack(vfs, *staged, &state.mount_ids);
    PublishPackOrderMounts(vfs, *staged, state.mount_ids);
    state.staged = std::move(*staged);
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
    cooker.ClearPostProcessors();
    cooker.AddPostProcessor(std::make_unique<core::cook::PixelFaithfulTexturePostProcessor>());
    cooker.AddPostProcessor(std::make_unique<PngEncodeTexturePostProcessor>());
    cooker.AddPostProcessor(std::make_unique<core::cook::SurfaceMaterialDescriptorPostProcessor>());
    cooker.AddPostProcessor(std::make_unique<core::cook::AudioNormalizationPostProcessor>());
    cooker.AddPostProcessor(std::make_unique<core::cook::SchemaDataTablePostProcessor>());

    const fs::path cache_dir = PathFromUtf8(options.profile) / "cook_cache";
    const bool cache_loaded = LoadStartupCookCache(cooker, cache_dir);

    const io::Vfs snap = vfs.Snapshot();
    HostStartupAssetExtractor extractor{snap, options};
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
    if (options.vanilla || !options.launch_policy.allow_mods) {
        return std::unexpected(Str{"mod reload is disabled under --vanilla or locked launch policy"});
    }
    std::vector<Str> effective_mods;
    auto inputs = CollectHostMountInputs(options, &effective_mods);
    if (!inputs) {
        return std::unexpected(std::move(inputs.error()));
    }
    auto staged = modding::PackPlanner::StageMountStack(*inputs, modding::SemVer{1, 0, 0}, true);
    if (!staged) {
        return std::unexpected(Str{"pack/mod staging failed for '"} + staged.error().pack_id +
                               "': " + staged.error().detail);
    }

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
    std::vector<Str> mod_prefixes;
    PublishPackOrderMounts(vfs, *staged, active_ids, &mod_prefixes);

    std::vector<StrView> mod_views;
    const auto& selected_mods = !mod_prefixes.empty() ? mod_prefixes : effective_mods;
    mod_views.reserve(selected_mods.size());
    for (const Str& path : selected_mods) {
        mod_views.emplace_back(path);
    }

    if (!host.ReloadMods(mod_views)) {
        // Restore the previous mount stack so both AsyncVFS and module state remain untouched on failure.
        for (const io::Vfs::mount_id new_id : active_ids) {
            (void)vfs.RemoveMount(new_id);
        }
        std::vector<io::Vfs::mount_id> restored_ids;
        restored_ids.reserve(previous.staged.entries.size());
        for (const modding::StagedMountEntry& entry : previous.staged.entries) {
            if (entry.mount != nullptr) {
                restored_ids.push_back(vfs.AddMount(entry.mount, entry.priority, entry.id));
            }
        }
        PublishPackOrderMounts(vfs, previous.staged, restored_ids);
        std::scoped_lock lock{GlobalHostMountTracker().mutex};
        GlobalHostMountTracker().by_vfs[&vfs] =
            ActiveHostMountState{std::move(previous.staged), std::move(restored_ids)};
        return std::unexpected(Str{"game module rejected mod reload"});
    }

    const u64 generation = staged->generation;
    {
        std::scoped_lock lock{GlobalHostMountTracker().mutex};
        GlobalHostMountTracker().by_vfs[&vfs] = ActiveHostMountState{std::move(*staged), std::move(active_ids)};
    }
    return generation;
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

void Client::OpenOverlay() {
    const auto& options = m_sim.options;
    const bool vanilla_locked = options.vanilla || m_sim.bridge.perf.vanilla_mode || options.preset == "classic";
    m_present.document_ui_enabled =
        !vanilla_locked && (options.ui_backend == "document" || !options.ui_document.empty());
    m_present.settings_ui.Initialize(&m_present.settings, m_session.window_size, m_present.document_ui_enabled,
                                     vanilla_locked);
    if (vanilla_locked || !OverlayHost::IsAvailable()) return;
    if (!m_present.document_ui_enabled && options.ui_document.empty() && options.offscreen) return;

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
