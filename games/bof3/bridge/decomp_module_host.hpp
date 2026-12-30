#pragma once

// Authoritative GameModuleApi host wrapping real 1:1 bof3-decomp (native_game_widescreen),
// wired to OpenBOF3's VFS-backed CD-ROM source, OpenBofVideoBackend, SPU/XA PCM audio sink,
// 1:1 PS1 pad input, live Luau modding, core::i18n localization, single-skin document UI chrome,
// dev console commands, deterministic telemetry, and binary handover snapshots.

#include <engine/core/i18n/catalog.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/runtime.hpp>

#include "games/bof3/bridge/dev_bridge.hpp"
#include "games/bof3/bridge/native_runtime.hpp"
#include "games/bof3/bridge/ui_rml_bridge.hpp"

#include <array>
#include <memory>
#include <sdk/contract.hpp>
#include <vector>

namespace psx {
class IDiscSource;
} // namespace psx

namespace sim {
class LuauHost;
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
inline constexpr usize kDecompPcmCapacityFrames = 2048u;
inline constexpr u32 kDefaultDecompViewportW = 1280u;
inline constexpr u32 kDefaultDecompViewportH = 720u;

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
    void Quiesce(const sdk::HostServiceTable* services, bool is_reload) noexcept;
    void Tick(const sdk::HostServiceTable* services, f64 dt);
    void RenderExtract(const sdk::HostServiceTable* services, f64 alpha) const;
    bool ExecuteCommand(StrView command_line, char* out_reply, usize capacity, usize* out_size);
    [[nodiscard]] bool QueryDomainJson(StrView domain_name, char* out_json, usize capacity, usize* out_size) const;
    [[nodiscard]] bool SaveModuleState(std::vector<byte>& out_bytes) const;
    [[nodiscard]] bool LoadModuleState(ByteSpan bytes);
    bool ReloadMods(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths, usize mod_count);
    void Shutdown(const sdk::HostServiceTable* services, bool is_reload) noexcept;

    bool PlayLogoMovie();
    void SetVanillaMode(bool vanilla) noexcept;
    bool SetLocaleTag(StrView bcp47);

    [[nodiscard]] bool IsBooted() const noexcept { return m_booted; }
    [[nodiscard]] bool IsVanillaMode() const noexcept { return m_vanilla; }
    [[nodiscard]] u64 TickCount() const noexcept { return m_tick_count; }
    [[nodiscard]] StrView ActiveLocale() const noexcept { return m_active_locale; }
    [[nodiscard]] sim::SimRuntime& Runtime() noexcept { return m_runtime; }
    [[nodiscard]] ::core::i18n::LocalizationCatalog& I18n() noexcept { return m_i18n; }

    // Returns the exported GameModuleApi table backed by DecompGameHost.
    [[nodiscard]] static const sdk::GameModuleContract* GetModuleApi() noexcept;

private:
    bool MountDiscFromVfs(const sdk::HostServiceTable* services);
    bool BootDecompRuntime();
    void ApplyPadInput(const sdk::GameInput& input);
    void DrainAndSubmitAudio(const sdk::HostServiceTable* services);
    void BootstrapModsFromVfs(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths, usize mod_count);
    void LoadLocaleTomlsFromVfs(const sdk::HostServiceTable* services);
    [[nodiscard]] Str ActiveModeName(const WorldState& world) const;
    [[nodiscard]] u64 ComputeStateCrc() const;

    const sdk::HostServiceTable* m_services = nullptr;
    sim::SimRuntime m_runtime{};
    std::unique_ptr<sim::LuauHost> m_luau{};
    ::core::i18n::LocalizationCatalog m_i18n{};
    OverlayRegistry m_overlays{};
    UiRmlBridge m_ui_bridge{};
    DevBridge m_dev_bridge{};
    std::unique_ptr<psx::IDiscSource> m_disc{};
    std::unique_ptr<VideoBridge> m_video{};
    std::vector<u8> m_psx_arenas{};
    std::vector<u8> m_psx_scratchpad{};
    std::array<i16, kDecompPcmCapacityFrames * 2u> m_pcm_scratch{};
    std::array<char, 34u> m_pad_buf{};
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
    bool m_vanilla = false;
};

} // namespace bof3::bridge
