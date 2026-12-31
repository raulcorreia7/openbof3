#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/modding/semantic_vfs.hpp>

#include <algorithm>
#include <array>
#include <mutex>
#include <shared_mutex>
#include <utility>

namespace modding {

using namespace core;

namespace internal {

[[nodiscard]] core::StringSet NormalizeMaskedSet(const core::StringSet& raw) {
    core::StringSet out;
    out.reserve(raw.size());
    for (const Str& p : raw) {
        if (auto norm = io::NormalizePath(p)) {
            out.emplace(std::move(*norm));
        }
    }
    return out;
}

[[nodiscard]] Expected<std::vector<byte>, Str> ReadMountFileBytes(const io::Mount& mount, StrView canonical_path,
                                                                  u64 expected_size, usize max_bytes) {
    auto bytes = io::ReadBoundedFromMount(mount, canonical_path, max_bytes, expected_size);
    if (!bytes) {
        if (bytes.error() == io::VfsError::TooLarge) {
            return std::unexpected(Str{"asset exceeds maximum size limit"});
        }
        return std::unexpected(Str{"failed reading asset: "} + Str{io::VfsErrorName(bytes.error())});
    }
    return std::move(*bytes);
}

struct PriorityClaim {
    const SemanticLayer* layer = nullptr;
    Str canonical_path{};
    bool masked = false;
    u64 file_size = 0u;
    Opt<Str> invalid_reason{};
};

[[nodiscard]] PriorityClaim ProbeLayer(const SemanticLayer& layer, StrView canonical_path) {
    if (layer.masked_paths.contains(canonical_path)) {
        return PriorityClaim{&layer, Str{canonical_path}, true, 0u, std::nullopt};
    }
    if (layer.mount == nullptr) {
        return PriorityClaim{};
    }
    const auto st = layer.mount->Stat(canonical_path);
    if (!st) {
        if (st.error() == io::VfsError::NotFound) return PriorityClaim{};
        return PriorityClaim{
            &layer,
            Str{canonical_path},
            false,
            0u,
            Str{"mount '"} + layer.pack_id + "' failed stat: " + Str{io::VfsErrorName(st.error())},
        };
    }
    if (st->directory) {
        return PriorityClaim{
            &layer,
            Str{canonical_path},
            false,
            0u,
            Str{"mount '"} + layer.pack_id + "' resolves path as directory, not file",
        };
    }
    return PriorityClaim{&layer, Str{canonical_path}, false, st->size, std::nullopt};
}

// Mount-first candidate probe within a single layer: prefers the first unmasked supported candidate;
// remembers any mask so a masking layer still blocks lower layers when no replacement file exists.
[[nodiscard]] PriorityClaim ProbeLayerCandidates(const SemanticLayer& layer, Span<const SemanticCandidate> candidates) {
    PriorityClaim masked_claim{};
    for (const auto& cand : candidates) {
        PriorityClaim claim = ProbeLayer(layer, cand.path);
        if (claim.layer == nullptr) continue;
        if (claim.masked) {
            if (masked_claim.layer == nullptr) masked_claim = std::move(claim);
            continue;
        }
        return claim;
    }
    return masked_claim;
}

[[nodiscard]] LookupResult FinalizeWinningClaim(const PriorityClaim& claim, const AssetValidatorFn& validator,
                                                usize max_bytes) {
    const SemanticLayer& layer = *claim.layer;
    const Str& canonical_path = claim.canonical_path;
    if (claim.invalid_reason.has_value()) {
        return LookupResult{LookupStatus::Invalid, canonical_path, layer.pack_id, layer.priority, {},
                            *claim.invalid_reason};
    }
    if (claim.masked) {
        return LookupResult{LookupStatus::Masked,
                            canonical_path,
                            layer.pack_id,
                            layer.priority,
                            {},
                            Str{"path masked by pack '"} + layer.pack_id + "'"};
    }
    auto bytes = ReadMountFileBytes(*layer.mount, canonical_path, claim.file_size, max_bytes);
    if (!bytes) {
        return LookupResult{LookupStatus::Invalid,
                            canonical_path,
                            layer.pack_id,
                            layer.priority,
                            {},
                            Str{"mount '"} + layer.pack_id + "': " + bytes.error()};
    }
    if (validator) {
        const AssetValidationVerdict verdict = validator(canonical_path, ByteSpan{*bytes});
        if (verdict.status != LookupStatus::Found) {
            return LookupResult{verdict.status,
                                canonical_path,
                                layer.pack_id,
                                layer.priority,
                                {},
                                verdict.diagnostic.empty() ? Str{LookupStatusName(verdict.status)}
                                                           : verdict.diagnostic};
        }
    }
    return LookupResult{LookupStatus::Found, canonical_path, layer.pack_id, layer.priority, std::move(*bytes), {}};
}

[[nodiscard]] LookupResult ResolveCandidatesAcrossLayers(const std::vector<SemanticLayer>& layers,
                                                         Span<const SemanticCandidate> candidates,
                                                         const AssetValidatorFn& validator, usize max_bytes) {
    usize i = 0u;
    while (i < layers.size()) {
        const i32 level_priority = layers[i].priority;
        std::vector<PriorityClaim> claims;
        while (i < layers.size() && layers[i].priority == level_priority) {
            PriorityClaim claim = ProbeLayerCandidates(layers[i], candidates);
            if (claim.layer != nullptr) claims.push_back(std::move(claim));
            ++i;
        }
        if (claims.empty()) continue;
        if (claims.size() > 1u) {
            return LookupResult{
                LookupStatus::Invalid,
                claims.front().canonical_path,
                claims.front().layer->pack_id,
                level_priority,
                {},
                Str{"ambiguous same-priority claim between '"} + claims[0].layer->pack_id + "' and '" +
                    claims[1].layer->pack_id + "'",
            };
        }
        return FinalizeWinningClaim(claims.front(), validator, max_bytes);
    }
    const Str fallback_path = candidates.empty() ? Str{} : candidates.front().path;
    return LookupResult{LookupStatus::Missing, fallback_path, {}, 0, {}, {}};
}

[[nodiscard]] LookupResult ResolveAcrossLayers(const std::vector<SemanticLayer>& layers, const Str& canonical_path,
                                               const AssetValidatorFn& validator, usize max_bytes) {
    const std::array<SemanticCandidate, 1u> single{SemanticCandidate{canonical_path, {}}};
    return ResolveCandidatesAcrossLayers(layers, single, validator, max_bytes);
}

[[nodiscard]] Opt<ConflictDiagnostic> BuildBlameForPath(const std::vector<SemanticLayer>& layers,
                                                        const Str& canonical_path) {
    Opt<ConflictDiagnostic> diag;
    for (const SemanticLayer& layer : layers) {
        const PriorityClaim claim = ProbeLayer(layer, canonical_path);
        if (claim.layer == nullptr || claim.invalid_reason.has_value()) continue;
        if (!diag.has_value()) {
            diag = ConflictDiagnostic{
                canonical_path,
                layer.pack_id,
                layer.priority,
                claim.masked ? LookupStatus::Masked : LookupStatus::Found,
                {},
            };
        } else {
            diag->overridden.push_back(OverriddenClaim{layer.pack_id, layer.priority, claim.masked});
        }
    }
    return diag;
}

} // namespace internal

void ApplyTotalConversionReset(const TotalConversionIsolation& isolation, const TotalConversionResetHooks& hooks) {
    if (!isolation.active) return;
    if (HasResetScope(isolation.reset_scopes, ResetScope::Catalogs) && hooks.reset_catalogs) hooks.reset_catalogs();
    if (HasResetScope(isolation.reset_scopes, ResetScope::Scripts) && hooks.reset_scripts) hooks.reset_scripts();
    if (HasResetScope(isolation.reset_scopes, ResetScope::Overlays) && hooks.reset_overlays) hooks.reset_overlays();
    if (HasResetScope(isolation.reset_scopes, ResetScope::Caches) && hooks.reset_caches) hooks.reset_caches();
    if (HasResetScope(isolation.reset_scopes, ResetScope::Locales) && hooks.reset_locales) hooks.reset_locales();
}

struct SemanticVfs::Impl {
    struct PublishedStack {
        core::u64 generation = 0u;
        std::vector<SemanticLayer> layers{};
        TotalConversionIsolation isolation{};
    };

    struct NegativeEntry {
        LookupStatus status = LookupStatus::Missing;
        core::Str owner_pack_id{};
        core::i32 owner_priority = 0;
        core::Str diagnostic{};
    };

    mutable std::shared_mutex mutex{};
    std::shared_ptr<const PublishedStack> stack = std::make_shared<const PublishedStack>();
    mutable core::StringMap<NegativeEntry> negative_cache{};

    [[nodiscard]] std::shared_ptr<const PublishedStack> CurrentStack() const {
        std::shared_lock lock(mutex);
        return stack;
    }
};

SemanticVfs::SemanticVfs() : m_impl(core::MakeHeapBox<Impl>()) {}
SemanticVfs::~SemanticVfs() = default;

u64 SemanticVfs::Publish(std::vector<SemanticLayer> layers, TotalConversionIsolation isolation) {
    if (isolation.active) {
        isolation.block_host_content_fallback = true;
        std::erase_if(layers, [](const SemanticLayer& layer) { return layer.is_base_or_provider; });
    }
    for (SemanticLayer& layer : layers) {
        layer.masked_paths = internal::NormalizeMaskedSet(layer.masked_paths);
    }
    std::ranges::stable_sort(layers,
                             [](const SemanticLayer& a, const SemanticLayer& b) { return a.priority > b.priority; });

    std::unique_lock lock(m_impl->mutex);
    const u64 next_gen = (m_impl->stack != nullptr ? m_impl->stack->generation : 0u) + 1u;
    auto next = std::make_shared<Impl::PublishedStack>();
    next->generation = next_gen;
    next->layers = std::move(layers);
    next->isolation = std::move(isolation);
    m_impl->stack = std::move(next);
    m_impl->negative_cache.clear();
    return next_gen;
}

LookupResult SemanticVfs::Resolve(StrView virtual_path, const AssetValidatorFn& validator, usize max_bytes) const {
    auto normalized = io::NormalizePath(virtual_path);
    if (!normalized) {
        return LookupResult{LookupStatus::Invalid, Str{virtual_path}, {}, 0, {}, Str{"invalid virtual path"}};
    }
    const Str canonical = std::move(*normalized);

    std::shared_ptr<const Impl::PublishedStack> snap;
    {
        std::shared_lock lock(m_impl->mutex);
        snap = m_impl->stack;
        if (!validator) {
            if (const auto it = m_impl->negative_cache.find(canonical); it != m_impl->negative_cache.end()) {
                return LookupResult{it->second.status,         canonical, it->second.owner_pack_id,
                                    it->second.owner_priority, {},        it->second.diagnostic};
            }
        }
    }

    LookupResult res = internal::ResolveAcrossLayers(snap->layers, canonical, validator, max_bytes);
    if (!validator && (res.status == LookupStatus::Missing || res.status == LookupStatus::Masked)) {
        std::unique_lock lock(m_impl->mutex);
        if (m_impl->stack == snap) {
            m_impl->negative_cache.insert_or_assign(
                canonical, Impl::NegativeEntry{res.status, res.owner_pack_id, res.owner_priority, res.diagnostic});
        }
    }
    return res;
}

LookupResult SemanticVfs::ResolveWithFallback(StrView virtual_path, const HostFallbackFn& fallback,
                                              const AssetValidatorFn& validator, usize max_bytes) const {
    LookupResult res = Resolve(virtual_path, validator, max_bytes);
    if (res.status != LookupStatus::Missing) {
        return res;
    }
    const auto snap = m_impl->CurrentStack();
    if (snap != nullptr && (snap->isolation.active || snap->isolation.block_host_content_fallback)) {
        return LookupResult{
            LookupStatus::Masked,
            res.canonical_path,
            snap->isolation.total_conversion_id,
            0,
            {},
            Str{"total conversion '"} + snap->isolation.total_conversion_id + "' blocks host content fallback",
        };
    }
    if (!fallback) return res;
    if (auto host_bytes = fallback(res.canonical_path)) {
        return LookupResult{
            LookupStatus::Found, res.canonical_path, Str{"<host_content>"}, 0, std::move(*host_bytes), {}};
    }
    return res;
}

LookupResult SemanticVfs::ResolveSemantic(SemanticNamespace ns, StrView logical_id, MovieResolveOptions movie_opts,
                                          const AssetValidatorFn& validator, usize max_bytes) const {
    auto candidates = BuildSemanticCandidates(ns, logical_id, movie_opts);
    if (!candidates) {
        const LookupStatus status = candidates.error() == SemanticError::UnsupportedCapability
                                        ? LookupStatus::Unsupported
                                        : LookupStatus::Invalid;
        const Str reason = candidates.error() == SemanticError::UnsupportedCapability
                               ? Str{"unsupported capability for semantic namespace"}
                               : Str{"invalid semantic path"};
        return LookupResult{status, Str{logical_id}, {}, 0, {}, reason};
    }
    const usize limit = max_bytes == 0u ? GetSemanticNamespaceSpec(ns).max_asset_bytes : max_bytes;

    std::shared_ptr<const Impl::PublishedStack> snap;
    {
        std::shared_lock lock(m_impl->mutex);
        snap = m_impl->stack;
        if (!validator && !candidates->empty()) {
            bool all_missing = true;
            for (const auto& cand : *candidates) {
                const auto it = m_impl->negative_cache.find(cand.path);
                if (it == m_impl->negative_cache.end() || it->second.status != LookupStatus::Missing) {
                    all_missing = false;
                    break;
                }
            }
            if (all_missing) {
                return LookupResult{LookupStatus::Missing, candidates->front().path, {}, 0, {}, {}};
            }
        }
    }

    LookupResult res = internal::ResolveCandidatesAcrossLayers(snap->layers, *candidates, validator, limit);
    if (!validator && (res.status == LookupStatus::Missing || res.status == LookupStatus::Masked)) {
        std::unique_lock lock(m_impl->mutex);
        if (m_impl->stack == snap) {
            if (res.status == LookupStatus::Missing) {
                for (const auto& cand : *candidates) {
                    m_impl->negative_cache.insert_or_assign(
                        cand.path, Impl::NegativeEntry{LookupStatus::Missing, {}, 0, res.diagnostic});
                }
            } else {
                m_impl->negative_cache.insert_or_assign(
                    res.canonical_path,
                    Impl::NegativeEntry{res.status, res.owner_pack_id, res.owner_priority, res.diagnostic});
            }
        }
    }
    return res;
}

LookupResult SemanticVfs::ResolveSemanticWithFallback(SemanticNamespace ns, StrView logical_id,
                                                      const HostFallbackFn& fallback, MovieResolveOptions movie_opts,
                                                      const AssetValidatorFn& validator, usize max_bytes) const {
    LookupResult res = ResolveSemantic(ns, logical_id, movie_opts, validator, max_bytes);
    if (res.status != LookupStatus::Missing) {
        return res;
    }
    const auto snap = m_impl->CurrentStack();
    if (snap != nullptr && (snap->isolation.active || snap->isolation.block_host_content_fallback)) {
        return LookupResult{
            LookupStatus::Masked,
            res.canonical_path,
            snap->isolation.total_conversion_id,
            0,
            {},
            Str{"total conversion '"} + snap->isolation.total_conversion_id + "' blocks host content fallback",
        };
    }
    if (!fallback) return res;
    auto candidates = BuildSemanticCandidates(ns, logical_id, movie_opts);
    if (!candidates) return res;
    for (const auto& cand : *candidates) {
        if (auto host_bytes = fallback(cand.path)) {
            return LookupResult{LookupStatus::Found, cand.path, Str{"<host_content>"}, 0, std::move(*host_bytes), {}};
        }
    }
    return res;
}

Opt<ConflictDiagnostic> SemanticVfs::Blame(StrView virtual_path) const {
    auto normalized = io::NormalizePath(virtual_path);
    if (!normalized) return std::nullopt;
    const auto snap = m_impl->CurrentStack();
    if (snap == nullptr) return std::nullopt;
    return internal::BuildBlameForPath(snap->layers, *normalized);
}

std::vector<ConflictDiagnostic> SemanticVfs::CollectConflicts() const {
    const auto snap = m_impl->CurrentStack();
    if (snap == nullptr || snap->layers.empty()) return {};

    // Fast path: a single unmasked layer can never produce an override conflict.
    if (snap->layers.size() == 1u && snap->layers.front().masked_paths.empty()) return {};

    // Count layer presence per normalized path using directory listing only (zero Stat() calls),
    // and only invoke BuildBlameForPath for paths that are masked or present in >= 2 layers.
    struct PathPresence {
        u32 layer_count = 0u;
        bool masked = false;
    };
    core::StringMap<PathPresence> presence{};
    for (const SemanticLayer& layer : snap->layers) {
        core::StringSet seen_in_layer{};
        for (const Str& masked : layer.masked_paths) {
            auto& entry = presence[masked];
            entry.masked = true;
            if (seen_in_layer.insert(masked).second) ++entry.layer_count;
        }
        if (layer.mount == nullptr) continue;
        if (auto files = layer.mount->ListFiles()) {
            for (const Str& path : *files) {
                if (seen_in_layer.insert(path).second) ++presence[path].layer_count;
            }
        }
    }

    std::vector<Str> candidate_paths;
    for (const auto& [path, info] : presence) {
        if (info.masked || info.layer_count >= 2u) {
            candidate_paths.push_back(path);
        }
    }
    std::ranges::sort(candidate_paths);

    std::vector<ConflictDiagnostic> conflicts;
    for (const Str& path : candidate_paths) {
        auto blame = internal::BuildBlameForPath(snap->layers, path);
        if (blame.has_value() && !blame->overridden.empty()) {
            conflicts.push_back(std::move(*blame));
        }
    }
    return conflicts;
}

void SemanticVfs::InvalidatePaths(Span<const StrView> paths) {
    std::unique_lock lock(m_impl->mutex);
    for (const StrView raw : paths) {
        if (auto norm = io::NormalizePath(raw)) {
            m_impl->negative_cache.erase(*norm);
        } else {
            m_impl->negative_cache.erase(raw);
        }
    }
}

void SemanticVfs::InvalidateAll() {
    std::unique_lock lock(m_impl->mutex);
    m_impl->negative_cache.clear();
}

usize SemanticVfs::NegativeCacheSize() const {
    std::shared_lock lock(m_impl->mutex);
    return m_impl->negative_cache.size();
}

TotalConversionIsolation SemanticVfs::Isolation() const {
    const auto snap = m_impl->CurrentStack();
    return snap != nullptr ? snap->isolation : TotalConversionIsolation{};
}

bool SemanticVfs::IsTotalConversionActive() const {
    const auto snap = m_impl->CurrentStack();
    return snap != nullptr && snap->isolation.active;
}

u64 SemanticVfs::Generation() const {
    const auto snap = m_impl->CurrentStack();
    return snap != nullptr ? snap->generation : 0u;
}

} // namespace modding
