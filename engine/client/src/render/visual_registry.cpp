#include <engine/client/visual_registry.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace client {

StrView VisualKindName(VisualKind kind) noexcept {
    switch (kind) {
    case VisualKind::Sprite:
        return "sprite";
    case VisualKind::Rig2D:
        return "rig2d";
    case VisualKind::Mesh3D:
        return "mesh3d";
    case VisualKind::Particles:
        return "particles";
    }
    return "unknown";
}

StrView VisualErrorName(VisualError error) noexcept {
    switch (error) {
    case VisualError::NoBackends:
        return "no backends";
    case VisualError::AssetLoadFailed:
        return "asset load failed";
    case VisualError::AssetNotFound:
        return "asset not found";
    case VisualError::SocketNotFound:
        return "socket not found";
    }
    return "unknown";
}

f32 NormalizePhase(f32 phase) noexcept {
    if (!std::isfinite(phase)) return 0.0f;
    f32 wrapped = std::fmod(phase, 1.0f);
    if (wrapped < 0.0f) wrapped += 1.0f;
    // Guard against tiny negative floats rounding up to 1.0f on addition.
    if (wrapped >= 1.0f || wrapped == 0.0f) return 0.0f;
    return wrapped;
}

usize SampleFrameIndex(f32 normalized_phase, usize frame_count) noexcept {
    if (frame_count == 0u) return 0u;
    const f32 phase = NormalizePhase(normalized_phase);
    const auto index = static_cast<usize>(static_cast<core::f64>(phase) * static_cast<core::f64>(frame_count));
    return index >= frame_count ? (frame_count - 1u) : index;
}

bool VisualRegistry::RegisterBackend(std::shared_ptr<IVisualBackend> backend, i32 priority) {
    if (!backend) return false;
    const StrView id = backend->BackendId();
    if (id.empty()) return false;
    for (const auto& entry : m_backends) {
        if (entry.id == id) return false;
    }

    BackendEntry entry{
        Str(id),
        std::move(backend),
        priority,
        m_next_order++,
    };
    const auto before = [](const BackendEntry& a, const BackendEntry& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        return a.registration_order < b.registration_order;
    };
    const auto insert_at = std::ranges::lower_bound(m_backends, entry, before);
    m_backends.insert(insert_at, std::move(entry));
    return true;
}

bool VisualRegistry::UnregisterBackend(StrView backend_id) {
    const usize erased = std::erase_if(m_backends, [backend_id](const BackendEntry& e) { return e.id == backend_id; });
    if (erased == 0u) return false;
    std::erase_if(m_resolved, [backend_id](const ResolvedEntry& r) { return r.backend->BackendId() == backend_id; });
    return true;
}

void VisualRegistry::SetWarningCallback(std::move_only_function<void(StrView)> callback) {
    m_warning_callback = std::move(callback);
}

std::vector<usize> VisualRegistry::BuildCandidateOrder(std::span<const VisualKind> preferred_order) const {
    std::vector<usize> order;
    order.reserve(m_backends.size());
    std::vector<u8> visited(m_backends.size(), 0u);

    for (const VisualKind kind : preferred_order) {
        for (usize i = 0; i < m_backends.size(); ++i) {
            if (visited[i] == 0u && m_backends[i].backend->Kind() == kind) {
                visited[i] = 1u;
                order.push_back(i);
            }
        }
    }
    for (usize i = 0; i < m_backends.size(); ++i) {
        if (visited[i] == 0u) {
            order.push_back(i);
        }
    }
    return order;
}

IVisualBackend* VisualRegistry::FindResolved(StrID asset_id) const noexcept {
    const auto it =
        std::ranges::find_if(m_resolved, [asset_id](const ResolvedEntry& r) { return r.asset_id == asset_id; });
    return it == m_resolved.end() ? nullptr : it->backend.get();
}

void VisualRegistry::SetResolved(StrID asset_id, std::shared_ptr<IVisualBackend> backend) {
    const auto it =
        std::ranges::find_if(m_resolved, [asset_id](const ResolvedEntry& r) { return r.asset_id == asset_id; });
    if (it != m_resolved.end()) {
        it->backend = std::move(backend);
        return;
    }
    m_resolved.push_back(ResolvedEntry{asset_id, std::move(backend)});
}

void VisualRegistry::EraseResolved(StrID asset_id) {
    std::erase_if(m_resolved, [asset_id](const ResolvedEntry& r) { return r.asset_id == asset_id; });
}

Expected<IVisualBackend*, VisualError> VisualRegistry::ResolveAsset(StrID asset_id,
                                                                    std::span<const VisualKind> preferred_order) {
    if (m_backends.empty()) {
        EraseResolved(asset_id);
        return std::unexpected(VisualError::NoBackends);
    }

    const std::vector<usize> candidates = BuildCandidateOrder(preferred_order);
    for (const usize index : candidates) {
        const auto& backend = m_backends[index].backend;
        const auto loaded = backend->LoadAsset(asset_id);
        if (loaded) {
            IVisualBackend* raw = backend.get();
            SetResolved(asset_id, backend);
            return raw;
        }
        if (m_warning_callback) {
            Str message{"visual backend '"};
            message.append(backend->BackendId());
            message.append("' (");
            message.append(VisualKindName(backend->Kind()));
            message.append(") failed to load asset: ");
            message.append(VisualErrorName(loaded.error()));
            m_warning_callback(message);
        }
    }

    EraseResolved(asset_id);
    return std::unexpected(VisualError::AssetLoadFailed);
}

Expected<VisualClipSample, VisualError> VisualRegistry::SampleClip(StrID asset_id, StrID clip_id, f32 phase) const {
    const IVisualBackend* backend = FindResolved(asset_id);
    if (!backend) return std::unexpected(VisualError::AssetNotFound);
    return backend->SampleClip(asset_id, clip_id, NormalizePhase(phase));
}

Expected<SocketTransform, VisualError> VisualRegistry::SampleSocket(StrID asset_id, StrID socket_id, f32 phase) const {
    const IVisualBackend* backend = FindResolved(asset_id);
    if (!backend) return std::unexpected(VisualError::AssetNotFound);
    return backend->SampleSocket(asset_id, socket_id, NormalizePhase(phase));
}

IVisualBackend* VisualRegistry::ResolvedBackend(StrID asset_id) const noexcept {
    return FindResolved(asset_id);
}

} // namespace client
