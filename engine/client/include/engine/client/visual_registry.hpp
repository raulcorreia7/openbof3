#pragma once

// Visual backend registry with normalized animation phase sampling,
// socket transform dispatch, and ordered fallback across visual kinds.

#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace client {

using core::Expected;
using core::f32;
using core::i32;
using core::Mat4;
using core::Str;
using core::StrID;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::Vec3;

enum class VisualKind : u8 {
    Sprite,
    Rig2D,
    Mesh3D,
    Particles,
};

[[nodiscard]] StrView visual_kind_name(VisualKind kind) noexcept;

// Wraps any finite phase into [0.0f, 1.0f). Non-finite values map to 0.0f.
[[nodiscard]] f32 normalize_phase(f32 phase) noexcept;

// Maps a normalized [0.0f, 1.0f) phase to a discrete frame index.
// Returns 0 when frame_count is 0.
[[nodiscard]] usize sample_frame_index(f32 normalized_phase, usize frame_count) noexcept;

struct SocketTransform {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 rotation_euler{0.0f, 0.0f, 0.0f};
    Vec3 scale{1.0f, 1.0f, 1.0f};
    Mat4 matrix{1.0f};
};

struct VisualClipSample {
    StrID clip_id{};
    f32 normalized_phase = 0.0f;
    usize resolved_frame = 0u;
    u32 frame_count = 1u;
};

enum class VisualError : u8 {
    NoBackends,
    AssetLoadFailed,
    AssetNotFound,
    SocketNotFound,
};

[[nodiscard]] StrView visual_error_name(VisualError error) noexcept;

class IVisualBackend {
public:
    virtual ~IVisualBackend() = default;

    [[nodiscard]] virtual VisualKind kind() const noexcept = 0;
    [[nodiscard]] virtual StrView backend_id() const noexcept = 0;
    [[nodiscard]] virtual Expected<void, VisualError> load_asset(StrID asset_id) = 0;
    [[nodiscard]] virtual Expected<VisualClipSample, VisualError> sample_clip(StrID asset_id, StrID clip_id,
                                                                              f32 normalized_phase) const = 0;
    [[nodiscard]] virtual Expected<SocketTransform, VisualError> socket_transform(StrID asset_id, StrID socket_id,
                                                                                  f32 normalized_phase) const = 0;
};

class VisualRegistry {
public:
    bool register_backend(std::shared_ptr<IVisualBackend> backend, i32 priority = 0);
    bool unregister_backend(StrView backend_id);

    void set_warning_callback(std::move_only_function<void(StrView)> callback);

    // Tries preferred_order first (if non-empty), then remaining backends in
    // descending priority order. Emits warnings for each failed attempt.
    [[nodiscard]] Expected<IVisualBackend*, VisualError>
    resolve_asset(StrID asset_id, std::span<const VisualKind> preferred_order = {});

    [[nodiscard]] Expected<VisualClipSample, VisualError> sample_clip(StrID asset_id, StrID clip_id, f32 phase) const;

    [[nodiscard]] Expected<SocketTransform, VisualError> socket_transform(StrID asset_id, StrID socket_id,
                                                                          f32 phase) const;

    [[nodiscard]] IVisualBackend* resolved_backend(StrID asset_id) const noexcept;

private:
    struct BackendEntry {
        Str id;
        std::shared_ptr<IVisualBackend> backend;
        i32 priority = 0;
        u64 registration_order = 0u;
    };

    struct ResolvedEntry {
        StrID asset_id{};
        std::shared_ptr<IVisualBackend> backend;
    };

    [[nodiscard]] std::vector<usize> build_candidate_order(std::span<const VisualKind> preferred_order) const;
    [[nodiscard]] IVisualBackend* find_resolved(StrID asset_id) const noexcept;
    void set_resolved(StrID asset_id, std::shared_ptr<IVisualBackend> backend);
    void erase_resolved(StrID asset_id);

    std::vector<BackendEntry> backends_; // sorted by priority desc, registration_order asc
    std::vector<ResolvedEntry> resolved_;
    std::move_only_function<void(StrView)> warning_callback_;
    u64 next_order_ = 1u;
};

} // namespace client
