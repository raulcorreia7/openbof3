#include <engine/client/visual_registry.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace client {

StrView visual_kind_name(VisualKind kind) noexcept {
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

StrView visual_error_name(VisualError error) noexcept {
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

f32 normalize_phase(f32 phase) noexcept {
    if (!std::isfinite(phase)) return 0.0f;
    f32 wrapped = std::fmod(phase, 1.0f);
    if (wrapped < 0.0f) wrapped += 1.0f;
    // Guard against tiny negative floats rounding up to 1.0f on addition.
    if (wrapped >= 1.0f || wrapped == 0.0f) return 0.0f;
    return wrapped;
}

usize sample_frame_index(f32 normalized_phase, usize frame_count) noexcept {
    if (frame_count == 0u) return 0u;
    const f32 phase = normalize_phase(normalized_phase);
    const auto index = static_cast<usize>(static_cast<core::f64>(phase) * static_cast<core::f64>(frame_count));
    return index >= frame_count ? (frame_count - 1u) : index;
}

bool VisualRegistry::register_backend(std::shared_ptr<IVisualBackend> backend, i32 priority) {
    if (!backend) return false;
    const StrView id = backend->backend_id();
    if (id.empty()) return false;
    for (const auto& entry : backends_) {
        if (entry.id == id) return false;
    }

    BackendEntry entry{
        Str(id),
        std::move(backend),
        priority,
        next_order_++,
    };
    const auto before = [](const BackendEntry& a, const BackendEntry& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        return a.registration_order < b.registration_order;
    };
    const auto insert_at = std::ranges::lower_bound(backends_, entry, before);
    backends_.insert(insert_at, std::move(entry));
    return true;
}

bool VisualRegistry::unregister_backend(StrView backend_id) {
    const usize erased = std::erase_if(backends_, [backend_id](const BackendEntry& e) { return e.id == backend_id; });
    if (erased == 0u) return false;
    std::erase_if(resolved_, [backend_id](const ResolvedEntry& r) { return r.backend->backend_id() == backend_id; });
    return true;
}

void VisualRegistry::set_warning_callback(std::move_only_function<void(StrView)> callback) {
    warning_callback_ = std::move(callback);
}

std::vector<usize> VisualRegistry::build_candidate_order(std::span<const VisualKind> preferred_order) const {
    std::vector<usize> order;
    order.reserve(backends_.size());
    std::vector<u8> visited(backends_.size(), 0u);

    for (const VisualKind kind : preferred_order) {
        for (usize i = 0; i < backends_.size(); ++i) {
            if (visited[i] == 0u && backends_[i].backend->kind() == kind) {
                visited[i] = 1u;
                order.push_back(i);
            }
        }
    }
    for (usize i = 0; i < backends_.size(); ++i) {
        if (visited[i] == 0u) {
            order.push_back(i);
        }
    }
    return order;
}

IVisualBackend* VisualRegistry::find_resolved(StrID asset_id) const noexcept {
    const auto it =
        std::ranges::find_if(resolved_, [asset_id](const ResolvedEntry& r) { return r.asset_id == asset_id; });
    return it == resolved_.end() ? nullptr : it->backend.get();
}

void VisualRegistry::set_resolved(StrID asset_id, std::shared_ptr<IVisualBackend> backend) {
    const auto it =
        std::ranges::find_if(resolved_, [asset_id](const ResolvedEntry& r) { return r.asset_id == asset_id; });
    if (it != resolved_.end()) {
        it->backend = std::move(backend);
        return;
    }
    resolved_.push_back(ResolvedEntry{asset_id, std::move(backend)});
}

void VisualRegistry::erase_resolved(StrID asset_id) {
    std::erase_if(resolved_, [asset_id](const ResolvedEntry& r) { return r.asset_id == asset_id; });
}

Expected<IVisualBackend*, VisualError> VisualRegistry::resolve_asset(StrID asset_id,
                                                                     std::span<const VisualKind> preferred_order) {
    if (backends_.empty()) {
        erase_resolved(asset_id);
        return std::unexpected(VisualError::NoBackends);
    }

    const std::vector<usize> candidates = build_candidate_order(preferred_order);
    for (const usize index : candidates) {
        const auto& backend = backends_[index].backend;
        const auto loaded = backend->load_asset(asset_id);
        if (loaded) {
            IVisualBackend* raw = backend.get();
            set_resolved(asset_id, backend);
            return raw;
        }
        if (warning_callback_) {
            Str message{"visual backend '"};
            message.append(backend->backend_id());
            message.append("' (");
            message.append(visual_kind_name(backend->kind()));
            message.append(") failed to load asset: ");
            message.append(visual_error_name(loaded.error()));
            warning_callback_(message);
        }
    }

    erase_resolved(asset_id);
    return std::unexpected(VisualError::AssetLoadFailed);
}

Expected<VisualClipSample, VisualError> VisualRegistry::sample_clip(StrID asset_id, StrID clip_id, f32 phase) const {
    const IVisualBackend* backend = find_resolved(asset_id);
    if (!backend) return std::unexpected(VisualError::AssetNotFound);
    return backend->sample_clip(asset_id, clip_id, normalize_phase(phase));
}

Expected<SocketTransform, VisualError> VisualRegistry::socket_transform(StrID asset_id, StrID socket_id,
                                                                        f32 phase) const {
    const IVisualBackend* backend = find_resolved(asset_id);
    if (!backend) return std::unexpected(VisualError::AssetNotFound);
    return backend->socket_transform(asset_id, socket_id, normalize_phase(phase));
}

IVisualBackend* VisualRegistry::resolved_backend(StrID asset_id) const noexcept {
    return find_resolved(asset_id);
}

} // namespace client
