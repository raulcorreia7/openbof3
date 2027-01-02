#include <engine/core/asset_store.hpp>
#include <engine/core/vfs/mount.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/source.hpp>

#include "asset_store_internal.hpp"

#include <algorithm>
#include <array>
#include <mutex>
#include <shared_mutex>
#include <type_traits>
#include <utility>

namespace core {

namespace {

constexpr u8 kAsciiMinPrintable = 0x20u;
constexpr u8 kAsciiDel = 0x7Fu;

constexpr std::array<StrView, 3u> kTextureExts{".ktx2", ".png", ".webp"};
constexpr std::array<StrView, 3u> kSpriteExts{".ktx2", ".png", ".webp"};
constexpr std::array<StrView, 2u> kModelExts{".glb", ".gltf"};
constexpr std::array<StrView, 1u> kMaterialExts{".mat.toml"};
constexpr std::array<StrView, 6u> kShaderExts{".slang", ".glsl", ".vert", ".frag", ".comp", ".toml"};
constexpr std::array<StrView, 4u> kAudioExts{".opus", ".flac", ".ogg", ".wav"};
constexpr std::array<StrView, 6u> kFontExts{".ttf", ".otf", ".ttc", ".ktx2", ".png", ".toml"};
constexpr std::array<StrView, 1u> kMovieExts{".webm"};
constexpr std::array<StrView, 1u> kLocaleExts{".toml"};
constexpr std::array<StrView, 3u> kOverlayExts{".rml", ".rcss", ".toml"};
constexpr std::array<StrView, 3u> kDataExts{".toml", ".json", ".csv"};

constexpr std::array<SemanticNamespaceSpec, kSemanticNamespaceCount> kSemanticSpecs{{
    {SemanticNamespace::Textures, "textures", "assets/textures/", kTextureExts, detail::kMaxTextureAssetBytes},
    {SemanticNamespace::Sprites, "sprites", "assets/sprites/", kSpriteExts, detail::kMaxSpriteAssetBytes},
    {SemanticNamespace::Models, "models", "assets/models/", kModelExts, detail::kMaxModelAssetBytes},
    {SemanticNamespace::Materials, "materials", "assets/materials/", kMaterialExts, detail::kMaxMaterialAssetBytes},
    {SemanticNamespace::Shaders, "shaders", "assets/shaders/", kShaderExts, detail::kMaxShaderAssetBytes},
    {SemanticNamespace::Audio, "audio", "assets/audio/", kAudioExts, detail::kMaxAudioAssetBytes},
    {SemanticNamespace::Fonts, "fonts", "assets/fonts/", kFontExts, detail::kMaxFontAssetBytes},
    {SemanticNamespace::Movies, "movies", "assets/movies/", kMovieExts, detail::kMaxMovieAssetBytes},
    {SemanticNamespace::Locales, "locales", "assets/locales/", kLocaleExts, detail::kMaxLocaleAssetBytes},
    {SemanticNamespace::Overlays, "overlays", "assets/overlays/", kOverlayExts, detail::kMaxOverlayAssetBytes},
    {SemanticNamespace::Data, "data", "assets/data/", kDataExts, detail::kMaxDataAssetBytes},
}};

[[nodiscard]] Expected<std::vector<byte>, SemanticError> ReadSemanticBounded(const io::Mount& mount,
                                                                             StrView canonical_path, usize max_bytes) {
    auto bytes = io::ReadBoundedFromMount(mount, canonical_path, max_bytes);
    if (!bytes) {
        if (bytes.error() == io::VfsError::NotFound) return std::unexpected(SemanticError::NotFound);
        if (bytes.error() == io::VfsError::TooLarge) return std::unexpected(SemanticError::BudgetExceeded);
        return std::unexpected(SemanticError::IoFailed);
    }
    return std::move(*bytes);
}

template <typename MountSpan, typename GetPriority, typename GetProvider, typename MakeResult>
auto ResolveMountFirst(const MountSpan& mounts, Span<const SemanticCandidate> candidates, GetPriority&& get_priority,
                       GetProvider&& get_provider, MakeResult&& make_result)
    -> Expected<std::invoke_result_t<MakeResult, const typename MountSpan::value_type&, const SemanticCandidate&, u64>,
                SemanticError> {
    using ResultT =
        std::invoke_result_t<MakeResult, const typename MountSpan::value_type&, const SemanticCandidate&, u64>;
    for (usize level_begin = 0u; level_begin < mounts.size();) {
        const auto level_prio = get_priority(mounts[level_begin]);
        usize level_end = level_begin + 1u;
        while (level_end < mounts.size() && get_priority(mounts[level_end]) == level_prio) ++level_end;

        Opt<ResultT> winner;
        for (usize i = level_begin; i < level_end; ++i) {
            const auto& entry = mounts[i];
            const auto& provider = get_provider(entry);
            if (!provider) continue;
            for (const auto& cand : candidates) {
                const auto st = provider->Stat(cand.path);
                if (!st) {
                    if (st.error() != io::VfsError::NotFound) return std::unexpected(SemanticError::IoFailed);
                    continue;
                }
                if (st->directory) continue;
                if (winner.has_value()) return std::unexpected(SemanticError::Ambiguous);
                winner = make_result(entry, cand, st->size);
                break; // First supported format match in this winning mount wins.
            }
        }
        if (winner.has_value()) return std::move(*winner);
        level_begin = level_end;
    }
    return std::unexpected(SemanticError::NotFound);
}

[[nodiscard]] u64 FindMountGeneration(const auto& mounts, io::Vfs::mount_id id) noexcept {
    for (const auto& e : mounts) {
        if (e.id == id) return e.generation;
    }
    return 0u;
}

} // namespace

const SemanticNamespaceSpec& GetSemanticNamespaceSpec(SemanticNamespace ns) noexcept {
    const auto idx = static_cast<usize>(ns);
    return kSemanticSpecs[idx < kSemanticSpecs.size() ? idx : kSemanticSpecs.size() - 1u];
}

Span<const SemanticNamespaceSpec> AllSemanticNamespaceSpecs() noexcept {
    return kSemanticSpecs;
}

Opt<SemanticNamespace> ClassifySemanticPath(StrView virtual_path) noexcept {
    const Str lower = ToLowerAscii(detail::NormalizeMatchPath(virtual_path));
    for (const auto& spec : kSemanticSpecs) {
        if (lower.starts_with(spec.prefix)) return spec.ns;
    }
    return std::nullopt;
}

bool IsSafeConfinedRelativeRef(StrView ref) noexcept {
    if (ref.empty() || ref.front() == '/' || ref.front() == '\\') return false;
    for (const char ch : ref) {
        const auto uch = static_cast<u8>(ch);
        if (uch < kAsciiMinPrintable || uch == kAsciiDel || ch == '\\' || ch == ':' || ch == '%' || ch == '?' ||
            ch == '#') {
            return false;
        }
    }
    usize pos = 0u;
    while (pos <= ref.size()) {
        const usize next = ref.find('/', pos);
        const StrView seg = next == StrView::npos ? ref.substr(pos) : ref.substr(pos, next - pos);
        if (seg.empty() || seg == "." || seg == "..") return false;
        if (next == StrView::npos) break;
        pos = next + 1u;
    }
    return true;
}

Expected<Str, SemanticError> BuildSemanticPath(SemanticNamespace ns, StrView logical_id, StrView extension) {
    if (!IsSafeConfinedRelativeRef(logical_id)) return std::unexpected(SemanticError::InvalidPath);
    const auto& spec = GetSemanticNamespaceSpec(ns);
    Str joined;
    joined.reserve(spec.prefix.size() + logical_id.size() + extension.size());
    if (!detail::StartsWithIgnoreCaseAscii(logical_id, spec.prefix)) {
        joined.append(spec.prefix);
    }
    joined.append(logical_id);
    joined.append(extension);
    auto normalized = io::NormalizePath(joined);
    if (!normalized || !normalized->starts_with(spec.prefix)) {
        return std::unexpected(SemanticError::InvalidPath);
    }
    return std::move(*normalized);
}

Expected<std::vector<SemanticCandidate>, SemanticError>
BuildSemanticCandidates(SemanticNamespace ns, StrView logical_id, MovieResolveOptions movie_opts) {
    if (ns == SemanticNamespace::Movies && !movie_opts.av1_capable) {
        return std::unexpected(SemanticError::UnsupportedCapability);
    }
    if (!IsSafeConfinedRelativeRef(logical_id)) {
        return std::unexpected(SemanticError::InvalidPath);
    }
    const auto& spec = GetSemanticNamespaceSpec(ns);
    StrView id_body = logical_id;
    if (detail::StartsWithIgnoreCaseAscii(id_body, spec.prefix)) {
        id_body.remove_prefix(spec.prefix.size());
    }
    if (!IsSafeConfinedRelativeRef(id_body)) {
        return std::unexpected(SemanticError::InvalidPath);
    }

    for (const StrView ext : spec.extensions) {
        if (detail::EndsWithIgnoreCaseAscii(id_body, ext)) {
            auto built = BuildSemanticPath(ns, id_body);
            if (!built) return std::unexpected(built.error());
            return std::vector<SemanticCandidate>{SemanticCandidate{std::move(*built), ext}};
        }
    }

    std::vector<SemanticCandidate> out;
    out.reserve(spec.extensions.size());
    for (const StrView ext : spec.extensions) {
        auto built = BuildSemanticPath(ns, id_body, ext);
        if (!built) return std::unexpected(built.error());
        out.push_back(SemanticCandidate{std::move(*built), ext});
    }
    return out;
}

Expected<Str, SemanticError> ResolveConfinedSiblingPath(StrView parent_virtual_path, StrView sibling_ref) {
    if (!IsSafeConfinedRelativeRef(sibling_ref)) return std::unexpected(SemanticError::CrossMountEscape);
    const auto norm_parent = io::NormalizePath(parent_virtual_path);
    if (!norm_parent) return std::unexpected(SemanticError::InvalidPath);
    const usize slash = norm_parent->rfind('/');
    Str joined;
    if (slash != Str::npos) {
        joined.append(norm_parent->data(), slash + 1u);
    }
    joined.append(sibling_ref);
    auto norm_child = io::NormalizePath(joined);
    if (!norm_child) return std::unexpected(SemanticError::CrossMountEscape);
    return std::move(*norm_child);
}

struct SemanticVfs::Impl {
    struct MountEntry {
        io::Vfs::mount_id id = 0u;
        i32 priority = 0;
        u64 seq = 0u;
        u64 generation = 1u;
        Str pack_id;
        std::shared_ptr<const io::Mount> provider;
    };

    struct PublishedMounts {
        u64 published_generation = 0u;
        std::vector<MountEntry> mounts;
    };

    mutable std::shared_mutex mutex;
    std::shared_ptr<const PublishedMounts> published = std::make_shared<const PublishedMounts>();
    io::Vfs::mount_id next_id = 1u;
    u64 next_seq = 1u;

    [[nodiscard]] std::shared_ptr<const PublishedMounts> CurrentSnapshot() const noexcept {
        std::shared_lock lock(mutex);
        return published;
    }
};

SemanticVfs::SemanticVfs() : m_impl(MakeHeapBox<Impl>()) {}
SemanticVfs::~SemanticVfs() = default;

io::Vfs::mount_id SemanticVfs::AddMount(std::shared_ptr<const io::Mount> provider, i32 priority, Str pack_id) {
    std::unique_lock lock(m_impl->mutex);
    const io::Vfs::mount_id id = m_impl->next_id++;
    auto next = std::make_shared<Impl::PublishedMounts>(*m_impl->published);
    ++next->published_generation;
    next->mounts.push_back(
        Impl::MountEntry{id, priority, m_impl->next_seq++, 1u, std::move(pack_id), std::move(provider)});
    std::ranges::sort(next->mounts, [](const Impl::MountEntry& a, const Impl::MountEntry& b) noexcept {
        if (a.priority != b.priority) return a.priority > b.priority;
        return a.seq > b.seq;
    });
    m_impl->published = std::move(next);
    return id;
}

bool SemanticVfs::RemoveMount(io::Vfs::mount_id id) {
    std::unique_lock lock(m_impl->mutex);
    auto next = std::make_shared<Impl::PublishedMounts>(*m_impl->published);
    const usize removed = std::erase_if(next->mounts, [id](const Impl::MountEntry& e) noexcept { return e.id == id; });
    if (removed == 0u) return false;
    ++next->published_generation;
    m_impl->published = std::move(next);
    return true;
}

bool SemanticVfs::BumpGeneration(io::Vfs::mount_id id) {
    std::unique_lock lock(m_impl->mutex);
    auto next = std::make_shared<Impl::PublishedMounts>(*m_impl->published);
    bool updated = false;
    for (auto& e : next->mounts) {
        if (e.id == id) {
            ++e.generation;
            updated = true;
            break;
        }
    }
    if (!updated) return false;
    ++next->published_generation;
    m_impl->published = std::move(next);
    return true;
}

u64 SemanticVfs::Generation(io::Vfs::mount_id id) const noexcept {
    const auto snap = m_impl->CurrentSnapshot();
    return snap ? FindMountGeneration(snap->mounts, id) : 0u;
}

u64 SemanticVfs::PublishedGeneration() const noexcept {
    const auto snap = m_impl->CurrentSnapshot();
    return snap ? snap->published_generation : 0u;
}

io::Vfs SemanticVfs::BuildVfs() const {
    const auto snap = m_impl->CurrentSnapshot();
    io::Vfs out;
    if (!snap) return out;
    for (const auto& e : snap->mounts) {
        (void)out.Add(e.provider, e.priority);
    }
    return out;
}

Expected<SemanticResolution, SemanticError> SemanticVfs::Resolve(SemanticNamespace ns, StrView logical_id,
                                                                 MovieResolveOptions movie_opts) const {
    auto candidates = BuildSemanticCandidates(ns, logical_id, movie_opts);
    if (!candidates) return std::unexpected(candidates.error());
    const auto snap = m_impl->CurrentSnapshot();
    if (!snap) return std::unexpected(SemanticError::NotFound);

    return ResolveMountFirst(
        snap->mounts, Span<const SemanticCandidate>{*candidates},
        [](const Impl::MountEntry& e) noexcept { return e.priority; },
        [](const Impl::MountEntry& e) noexcept -> const std::shared_ptr<const io::Mount>& { return e.provider; },
        [ns](const Impl::MountEntry& e, const SemanticCandidate& cand, u64 size) {
            return SemanticResolution{ns, cand.path, cand.extension, e.id, e.generation, e.pack_id, size, e.provider};
        });
}

Expected<std::vector<byte>, SemanticError> SemanticVfs::ReadPrimary(const SemanticResolution& res,
                                                                    usize max_bytes) const {
    if (!res.owner || Generation(res.mount_id) != res.generation) {
        return std::unexpected(SemanticError::CrossMountEscape);
    }
    const usize limit = max_bytes == 0u ? GetSemanticNamespaceSpec(res.ns).max_asset_bytes : max_bytes;
    return ReadSemanticBounded(*res.owner, res.path, limit);
}

Expected<std::vector<byte>, SemanticError>
SemanticVfs::ReadConfinedSibling(const SemanticResolution& parent, StrView sibling_ref, usize max_bytes) const {
    const auto snap = m_impl->CurrentSnapshot();
    if (!parent.owner || !snap || FindMountGeneration(snap->mounts, parent.mount_id) != parent.generation) {
        return std::unexpected(SemanticError::CrossMountEscape);
    }
    if (!IsSafeConfinedRelativeRef(sibling_ref)) return std::unexpected(SemanticError::CrossMountEscape);

    Str target_path;
    if (detail::StartsWithIgnoreCaseAscii(sibling_ref, "assets/")) {
        auto norm = io::NormalizePath(sibling_ref);
        if (!norm || !ClassifySemanticPath(*norm).has_value()) {
            return std::unexpected(SemanticError::CrossMountEscape);
        }
        target_path = std::move(*norm);
    } else {
        auto resolved = ResolveConfinedSiblingPath(parent.path, sibling_ref);
        if (!resolved) return std::unexpected(resolved.error());
        target_path = std::move(*resolved);
    }

    const usize limit = max_bytes == 0u ? GetSemanticNamespaceSpec(parent.ns).max_asset_bytes : max_bytes;
    auto read = ReadSemanticBounded(*parent.owner, target_path, limit);
    if (!read && read.error() == SemanticError::NotFound) {
        for (const auto& m : snap->mounts) {
            if (m.id == parent.mount_id || !m.provider) continue;
            const auto other = m.provider->Stat(target_path);
            if (other && !other->directory) return std::unexpected(SemanticError::CrossMountEscape);
        }
    }
    return read;
}

Expected<SemanticResolution, SemanticError>
SemanticVfs::ResolveConfinedOverlayAsset(const SemanticResolution& overlay_doc, StrView ref_path,
                                         SemanticNamespace expected_ns) const {
    const auto snap = m_impl->CurrentSnapshot();
    if (overlay_doc.ns != SemanticNamespace::Overlays || !overlay_doc.owner || !snap ||
        FindMountGeneration(snap->mounts, overlay_doc.mount_id) != overlay_doc.generation) {
        return std::unexpected(SemanticError::CrossMountEscape);
    }
    if (!IsSafeConfinedRelativeRef(ref_path)) return std::unexpected(SemanticError::CrossMountEscape);

    Str target_path;
    if (detail::StartsWithIgnoreCaseAscii(ref_path, "assets/")) {
        auto norm = io::NormalizePath(ref_path);
        if (!norm || ClassifySemanticPath(*norm) != Opt<SemanticNamespace>{expected_ns}) {
            return std::unexpected(SemanticError::CrossMountEscape);
        }
        target_path = std::move(*norm);
    } else {
        auto resolved = ResolveConfinedSiblingPath(overlay_doc.path, ref_path);
        if (!resolved) return std::unexpected(resolved.error());
        target_path = std::move(*resolved);
    }

    const auto st = overlay_doc.owner->Stat(target_path);
    if (!st || st->directory) {
        for (const auto& m : snap->mounts) {
            if (m.id == overlay_doc.mount_id || !m.provider) continue;
            const auto other = m.provider->Stat(target_path);
            if (other && !other->directory) return std::unexpected(SemanticError::CrossMountEscape);
        }
        return std::unexpected(SemanticError::NotFound);
    }
    return SemanticResolution{
        expected_ns, std::move(target_path), {}, overlay_doc.mount_id, overlay_doc.generation, overlay_doc.pack_id,
        st->size,    overlay_doc.owner};
}

Expected<VfsSemanticHit, SemanticError> ResolveSemanticPath(const io::Vfs& vfs, SemanticNamespace ns,
                                                            StrView logical_id, MovieResolveOptions movie_opts) {
    auto candidates = BuildSemanticCandidates(ns, logical_id, movie_opts);
    return candidates.and_then([&](const auto& paths) { return ResolveSemanticPath(vfs, paths); });
}

Expected<VfsSemanticHit, SemanticError> ResolveSemanticPath(const io::Vfs& vfs,
                                                            Span<const SemanticCandidate> candidates) {
    for (const auto& candidate : candidates) {
        if (!IsSafeConfinedRelativeRef(candidate.path)) return std::unexpected(SemanticError::InvalidPath);
    }
    // Unified mount-first precedence: highest-priority mount wins regardless of extension;
    // within a winning mount, preferred extension order selects the asset.
    auto hit = ResolveMountFirst(
        vfs.Mounts(), candidates, [](const io::Vfs::Slot& s) noexcept { return s.priority; },
        [](const io::Vfs::Slot& s) noexcept -> const std::shared_ptr<const io::Mount>& { return s.provider; },
        [](const io::Vfs::Slot& s, const SemanticCandidate& cand, u64 size) {
            return VfsSemanticHit{cand.path, cand.extension, s.id, size};
        });
    if (!hit) return hit;

    // Respect io::Vfs ancestor-file hiding rules if a higher mount hides the winning path.
    const auto verified = vfs.Resolve(hit->path);
    if (!verified) {
        if (verified.error() == io::VfsError::Ambiguous) return std::unexpected(SemanticError::Ambiguous);
        if (verified.error() == io::VfsError::NotFound) return std::unexpected(SemanticError::NotFound);
        return std::unexpected(SemanticError::IoFailed);
    }
    if (verified->info.directory || verified->mount != hit->mount_id) {
        return std::unexpected(SemanticError::NotFound);
    }
    return hit;
}

} // namespace core
