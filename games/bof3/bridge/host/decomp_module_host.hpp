#pragma once

// Authoritative GameModuleApi host coordinating the native bof3-decomp runtime
// across state/, scene/, ext/, and video/ domain modules.

#include <bof3/data/prototype_schema.hpp>
#include <engine/core/i18n/catalog.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/runtime.hpp>

#include "games/bof3/bridge/ext/enhancement_policy.hpp"
#include "games/bof3/bridge/ext/ui_action_router.hpp"
#include "games/bof3/bridge/ext/ui_rml_bridge.hpp"
#include "games/bof3/bridge/host/dev_bridge.hpp"
#include "games/bof3/bridge/state/native_runtime.hpp"

#include <array>
#include <memory>
#include <sdk/contract.hpp>
#include <span>
#include <vector>

namespace psx {
class IDiscSource;
} // namespace psx

namespace sim {
class LuauHost;
class PrototypeDb;
} // namespace sim

namespace bof3::bridge {

class VideoBridge;

using ::core::byte;
using ::core::ByteSpan;
using ::core::f64;
using ::core::i16;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

inline constexpr u32 kDecompStateSchemaVersion = 2u;
inline constexpr u32 kPodSnapshotMagic = 0x4F425033u; // "OBP3"
inline constexpr u32 kPodSnapshotVersion = 1u;
inline constexpr u32 kModernSessionSnapshotMagic = 0x4F424D33u; // "OBM3"
inline constexpr u32 kModernSessionSnapshotVersion = 1u;
inline constexpr usize kDecompPcmCapacityFrames = 2048u;
inline constexpr u32 kDefaultDecompViewportW = 1280u;
inline constexpr u32 kDefaultDecompViewportH = 720u;

[[nodiscard]] u16 MapInputMaskToPsxWireMask(u32 held_mask, ::core::f32 look_x = 0.0f,
                                            ::core::f32 look_y = 0.0f) noexcept;

// A frame can wait through a second vblank without reading the pad.
class PadPressLatch {
public:
    [[nodiscard]] u32 Sample(u32 held, u32 pressed, i32 pending_vblanks) noexcept;

private:
    u32 m_pending = 0u;
};

class DecompGameHost {
public:
    DecompGameHost();
    ~DecompGameHost();
    DecompGameHost(const DecompGameHost&) = delete;
    DecompGameHost& operator=(const DecompGameHost&) = delete;
    DecompGameHost(DecompGameHost&&) = delete;
    DecompGameHost& operator=(DecompGameHost&&) = delete;

    // Complete GameModuleApi lifecycle.
    bool Init(const sdk::HostServiceTable* services);
    bool Load(const sdk::HostServiceTable* services, bool is_reload);
    static void Quiesce(const sdk::HostServiceTable* services, bool is_reload) noexcept;
    void Tick(const sdk::HostServiceTable* services, f64 dt);
    void RenderExtract(const sdk::HostServiceTable* services, f64 alpha) const;
    bool ExecuteCommand(StrView command_line, char* out_reply, usize capacity, usize* out_size);
    [[nodiscard]] bool QueryDomainJson(StrView domain_name, char* out_json, usize capacity, usize* out_size) const;
    [[nodiscard]] bool SaveModuleState(std::vector<byte>& out_bytes) const;
    [[nodiscard]] bool LoadModuleState(ByteSpan bytes);
    void SetPodSnapshotFallback(bool enabled, bool prefer_pod_on_save = false) noexcept;
    [[nodiscard]] bool PodSnapshotFallbackEnabled() const noexcept { return m_pod_snapshot_fallback; }
    [[nodiscard]] bool PreferPodSnapshotOnSave() const noexcept { return m_prefer_pod_snapshot; }
    [[nodiscard]] bool SavePodFallbackSnapshot(std::vector<byte>& out_bytes) const;
    [[nodiscard]] bool LoadPodFallbackSnapshot(ByteSpan bytes);
    void SetModernPodStateBlob(std::vector<byte> blob) { m_modern_pod_blob = std::move(blob); }
    [[nodiscard]] ByteSpan ModernPodStateBlob() const noexcept { return m_modern_pod_blob; }
    [[nodiscard]] bool HasRestoredPodWorldState() const noexcept { return m_has_restored_pod_world; }
    [[nodiscard]] const WorldState& RestoredPodWorldState() const noexcept { return m_restored_pod_world; }
    bool ReloadMods(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths, usize mod_count);
    void Shutdown(const sdk::HostServiceTable* services, bool is_reload) noexcept;

    bool PlayLogoMovie();
    void SetEnhancementPolicy(const EnhancementPolicy& policy) noexcept;
    void SetVanillaMode(bool vanilla) noexcept;
    void ApplyVisualDiagnostics(const VisualDiagnosticsConfig& cfg) noexcept;
    bool SetLocaleTag(StrView bcp47);

    [[nodiscard]] bool IsBooted() const noexcept { return m_booted; }
    [[nodiscard]] bool WasImageActivated(StrView name) const noexcept {
        return m_booted && m_overlays.WasActivated(name);
    }
    [[nodiscard]] const EnhancementPolicy& Policy() const noexcept { return m_policy; }
    [[nodiscard]] bool IsVanillaMode() const noexcept { return m_policy.IsVanilla(); }
    [[nodiscard]] u64 TickCount() const noexcept { return m_tick_count; }
    [[nodiscard]] StrView ActiveLocale() const noexcept { return m_active_locale; }
    [[nodiscard]] sim::SimRuntime& Runtime() noexcept { return m_runtime; }
    [[nodiscard]] ::core::i18n::LocalizationCatalog& I18n() noexcept { return m_i18n; }
    [[nodiscard]] const data::PrototypeCatalog& Catalog() const noexcept;
    [[nodiscard]] sim::LuauHost* Luau() noexcept;

    [[nodiscard]] static const sdk::GameModuleContract* GetModuleApi() noexcept;

private:
    bool StartCampaignFromVfs(const sdk::HostServiceTable* services);
    bool ResetCampaignDevices();
    bool BootDecompRuntime();
    void ApplyPadInput(const sdk::GameInput& input);
    void DrainAndSubmitAudio(const sdk::HostServiceTable* services);
    bool ActivatePinnedPacks(const sdk::HostServiceTable* services, std::span<const sdk::StrView> requested);
    bool BootstrapModsFromVfs(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths, usize mod_count);
    void CompileDiscCatalogIntoLuau() const;
    void SyncDiscCatalog(const sim::PrototypeDb* previous = nullptr) const;
    void LoadLocaleTomlsFromVfs(const sdk::HostServiceTable* services);
    [[nodiscard]] Str ActiveModeName(const WorldState& world) const;
    [[nodiscard]] u64 ComputeStateCrc() const;

    const sdk::HostServiceTable* m_services = nullptr;
    sim::SimRuntime m_runtime{};
    std::unique_ptr<sim::LuauHost> m_luau{};
    std::unique_ptr<sim::PrototypeDb> m_pack_base;
    mutable data::PrototypeCatalog m_catalog{};
    mutable bool m_disc_catalog_pending = false;
    ::core::i18n::LocalizationCatalog m_i18n{};
    OverlayRegistry m_overlays{};
    UiActionRouter m_ui_actions{};
    UiRmlBridge m_ui_bridge{};
    DevBridge m_dev_bridge{};
    std::unique_ptr<psx::IDiscSource> m_disc{};
    struct ProfileCardStore;
    std::unique_ptr<ProfileCardStore> m_card_store{};
    std::unique_ptr<VideoBridge> m_video{};
    struct ArenaBacking;
    std::unique_ptr<ArenaBacking> m_backing;
    std::array<i16, kDecompPcmCapacityFrames * 2u> m_pcm_scratch{};
    std::array<char, 34u> m_pad_buf{};
    PadPressLatch m_pad_presses{};
    Str m_status_banner{};
    Str m_active_locale{"en"};
    u32 m_viewport_w = kDefaultDecompViewportW;
    u32 m_viewport_h = kDefaultDecompViewportH;
    u64 m_tick_count = 0u;
    u64 m_reload_count = 0u;
    f64 m_play_seconds = 0.0;
    bool m_initialized = false;
    bool m_booted = false;
    bool m_skip_logo_movie = false;
    bool m_rules_registered = false;
    bool m_pod_snapshot_fallback = false;
    bool m_prefer_pod_snapshot = false;
    bool m_has_restored_pod_world = false;
    WorldState m_restored_pod_world{};
    std::vector<byte> m_modern_pod_blob{};
    EnhancementPolicy m_policy = kEnhancedPolicy;
};

} // namespace bof3::bridge
