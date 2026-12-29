#pragma once

// Declarative FrameGraph DAG (lifetime aliasing, barrier derivation, dead-pass culling)
// backed by FrameArena/VirtualArena + core::FnView for zero per-frame heap allocations,
// and baseline HD-2D render pipeline (3D terrain + depth-sorted billboards + HDR tone-mapping).

#include <engine/core/fn_view.hpp>
#include <engine/core/math/matrix.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/strings.hpp>
#include <engine/rhi/rhi.hpp>

#include <concepts>
#include <initializer_list>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

namespace client {

using core::f32;
using core::FnView;
using core::FrameArena;
using core::kBytesPerKiB;
using core::kBytesPerMiB;
using core::Mat4;
using core::Span;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::Vec2;
using core::Vec3;
using core::VirtualArena;

struct FGResourceHandle {
    u32 index = ~0u;

    [[nodiscard]] constexpr bool Valid() const noexcept { return index != ~0u; }
    constexpr auto operator<=>(const FGResourceHandle&) const noexcept = default;
};

enum class FGAccess : u8 {
    Read = 0,
    Write,
    ReadWrite,
};

struct FGResourceAccess {
    FGResourceHandle resource{};
    FGAccess access = FGAccess::Read;
};
using FGExecuteFn = core::FnView<void(rhi::Device&, rhi::CommandListHandle)>;

struct FGPassDesc {
    StrView name;
    Span<const FGResourceAccess> accesses{};
    bool side_effect = false;
    FGExecuteFn execute{};
};

struct FGCompileResult {
    Span<const u32> execution_order{};
    u32 culled_passes = 0;
    u32 derived_barriers = 0;
    u32 aliased_resources = 0;
    u32 total_passes = 0;
    u32 alive_passes = 0;
    u32 physical_slots = 0;
    u64 logical_bytes = 0;
    u64 aliased_bytes = 0;
    u64 saved_bytes = 0;
};

class FrameGraph {
public:
    static constexpr usize kDefaultOwnedArenaReserve = usize{4} * kBytesPerMiB;
    static constexpr usize kDefaultOwnedArenaCommit = usize{64} * kBytesPerKiB;

    explicit FrameGraph(core::VirtualArena* arena = nullptr) noexcept
        : m_bound_arena(arena),
          m_owned_arena(core::VirtualArenaConfig{kDefaultOwnedArenaReserve, kDefaultOwnedArenaCommit}) {}

    void BindArena(core::VirtualArena* arena) noexcept { m_bound_arena = arena; }
    void BindFrameArena(core::FrameArena& arena) noexcept { m_bound_arena = &arena.Current(); }
    [[nodiscard]] core::VirtualArena& ActiveArena() noexcept {
        return m_bound_arena != nullptr ? *m_bound_arena : m_owned_arena;
    }

    template <class F>
        requires(std::is_trivially_destructible_v<std::decay_t<F>> &&
                 std::invocable<std::decay_t<F>&, rhi::Device&, rhi::CommandListHandle>)
    [[nodiscard]] FGExecuteFn AllocCallback(F&& fn) noexcept {
        using FnT = std::decay_t<F>;
        FnT* slot = ActiveArena().AllocNoZero<FnT>(1u);
        if (slot == nullptr) return {};
        std::construct_at(slot, std::forward<F>(fn));
        return FGExecuteFn{*slot};
    }

    [[nodiscard]] FGResourceHandle CreateTexture(const rhi::TextureDesc& desc);
    [[nodiscard]] FGResourceHandle ImportTexture(rhi::TextureHandle external, const rhi::TextureDesc& desc,
                                                 rhi::ResourceState initial_state = rhi::ResourceState::Common);
    void AddPass(const FGPassDesc& pass);
    void AddPass(StrView name, std::initializer_list<FGResourceAccess> accesses, bool side_effect, FGExecuteFn execute);

    [[nodiscard]] FGCompileResult Compile();
    [[nodiscard]] rhi::FrameStats Execute(rhi::Device& device);
    void ExecuteInto(rhi::Device& device, rhi::CommandListHandle cmd);
    void ReleaseTransientTextures(rhi::Device& device) noexcept;
    [[nodiscard]] usize TransientPoolSize() const noexcept { return m_transient_pool.size(); }

    [[nodiscard]] rhi::TextureHandle PhysicalTexture(FGResourceHandle h) const noexcept;
    void Reset();

private:
    struct TexturePoolKey {
        u32 width = 1;
        u32 height = 1;
        u32 mip_levels = 1;
        rhi::TextureFormat format = rhi::TextureFormat::RGBA8Unorm;
        bool render_target = true;
        bool sampled = true;
        bool storage = false;
        bool storage_read = false;

        constexpr bool operator==(const TexturePoolKey&) const noexcept = default;
    };

    struct PooledTexture {
        TexturePoolKey key{};
        rhi::TextureHandle handle{};
        u64 last_used_frame = 0;
        bool in_use = false;
    };

    struct ResourceNode {
        rhi::TextureDesc desc;
        u32 first_pass = ~0u;
        u32 last_pass = 0;
        u32 physical_slot = ~0u;
        rhi::ResourceState initial_state = rhi::ResourceState::Undefined;
        rhi::ResourceState tracked_state = rhi::ResourceState::Undefined;
        rhi::TextureHandle imported_texture{};
    };

    struct PassBarrier {
        u32 pass_idx = 0;
        u32 resource_idx = 0;
        rhi::ResourceState before = rhi::ResourceState::Undefined;
        rhi::ResourceState after = rhi::ResourceState::Common;
    };

    void AcquirePhysicalTextures(rhi::Device& device);
    void ReleaseSlotReservations(rhi::Device& device) noexcept;

    core::VirtualArena* m_bound_arena = nullptr;
    core::VirtualArena m_owned_arena;
    std::vector<ResourceNode> m_resources;
    std::vector<FGPassDesc> m_passes;
    std::vector<u32> m_execution_order;
    FGCompileResult m_compiled{};
    std::vector<PassBarrier> m_barriers;
    std::vector<rhi::TextureHandle> m_physical_textures;
    std::vector<PooledTexture> m_transient_pool;
    rhi::Device* m_pool_device = nullptr;
    u64 m_execute_frame = 0;
    bool m_is_compiled = false;
};

// Baseline HD-2D submission structures (zero fixed caps).
struct MeshInstance {
    Mat4 world{1.0f};
    u32 vertex_count = 0;
    rhi::PipelineHandle pipeline{};
};

struct SpriteInstance {
    Vec3 world_pos{0.0f};
    Vec2 size{1.0f, 1.0f};
    f32 camera_depth = 0.0f;
    u32 bindless_texture = 0;
};

inline constexpr u32 kDefaultHd2dTargetWidth = 1920u;
inline constexpr u32 kDefaultHd2dTargetHeight = 1080u;
inline constexpr f32 kDefaultPaperWhiteNits = 203.0f;
inline constexpr f32 kDefaultMaxLuminanceNits = 1000.0f;

struct Hd2dSceneSubmission {
    std::vector<MeshInstance> terrain_meshes;
    std::vector<SpriteInstance> billboard_sprites;
    rhi::PipelineHandle sprite_pipeline{};
    rhi::PipelineHandle agx_pipeline{};
    u32 target_width = kDefaultHd2dTargetWidth;
    u32 target_height = kDefaultHd2dTargetHeight;
    rhi::PipelineHandle mod_post_pipeline{};
    rhi::PipelineHandle present_pipeline{};
    rhi::TextureHandle swapchain_target{};
    rhi::TextureFormat swapchain_format = rhi::TextureFormat::RGBA8Unorm;
};

enum class TonemapOperator : u8 {
    Bypass = 0,
    KhronosPbrNeutral = 1,
    AgX = 2,
    Aces20 = 3,
};

struct TonemapParams {
    TonemapOperator op = TonemapOperator::AgX;
    f32 exposure = 1.0f;
    f32 paper_white_nits = kDefaultPaperWhiteNits;
    f32 max_luminance_nits = kDefaultMaxLuminanceNits;
    bool hdr_output = false;
};

struct SwapchainHdrNegotiation {
    rhi::SwapchainComposition composition = rhi::SwapchainComposition::SDR;
    rhi::TextureFormat format = rhi::TextureFormat::RGBA8Unorm;
    bool hdr_extended_linear = false;
};

// Khronos PBR Neutral tone-mapping curve (hue-preserving highlight compression in [0, 1]).
[[nodiscard]] Vec3 KhronosPbrNeutralTonemap(Vec3 hdr_rgb) noexcept;

// AgX HDR tone-mapping curve (smooth desaturation & highlight roll-off in [0, 1]).
[[nodiscard]] Vec3 AgxTonemap(Vec3 hdr_rgb) noexcept;

// Fitted ACES 2.0 filmic tone-mapping curve (monotonic, non-finite safe, [0, 1] SDR output).
[[nodiscard]] Vec3 Aces20Tonemap(Vec3 hdr_rgb) noexcept;

// Applies exposure and the selected tone-mapping operator.
// Handles non-finite/negative inputs safely and scales HDR extended-linear headroom when hdr_output is true.
[[nodiscard]] Vec3 ApplyTonemap(Vec3 hdr_rgb, const TonemapParams& params) noexcept;

// Negotiates SDL_GPU HDR extended-linear swapchain composition when supported by the window,
// falling back cleanly to SDR.
[[nodiscard]] SwapchainHdrNegotiation NegotiateSwapchainHdr(rhi::Device& device, void* native_window,
                                                            bool prefer_hdr = true,
                                                            rhi::PresentMode present = rhi::PresentMode::VSync);

// Builds the baseline HD-2D FrameGraph (3D terrain -> depth-sorted billboards -> HDR tonemap -> offscreen capture).
void BuildHd2dPipeline(FrameGraph& fg, const Hd2dSceneSubmission& scene);

} // namespace client
