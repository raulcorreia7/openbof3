#pragma once

// Native bof3-decomp runtime metadata, overlay slot activation registry, lifecycle
// dispatch, and real-memory telemetry snapshots (party/enemies/area/phase/save readiness).

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace bof3::bridge {

using ::core::i32;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kWorldPartyCapacity = 3u;
inline constexpr usize kWorldEnemyCapacity = 8u;

enum class ScenePhase : u8 {
    BootOrFrontend = 0,
    AttractDemo = 1,
    Loading = 2,
    Gameplay = 3,
    InGameMenu = 4,
    DevRoom = 5,
    Credits = 6,
};

enum class CardSaveReadiness : u8 {
    Ready = 0,
    SettleNeutral = 1,
    CloseFieldMenu = 2,
    DeferredBattle = 3,
    DeferredShop = 4,
    DeferredWorldMap = 5,
    DeferredCutscene = 6,
    DeferredMenu = 7,
    DeferredMinigame = 8,
    Unavailable = 9,
};

struct WorldPartyMember {
    u32 id = 0u;
    u32 level = 0u;
    u32 hp = 0u;
    u32 max_hp = 0u;
    u32 ap = 0u;
    u32 max_ap = 0u;
    u32 status = 0u;
};

struct WorldEnemy {
    u32 slot = 0u;
    u32 type = 0u;
    u32 hp = 0u;
    u32 max_hp = 0u;
    u32 status = 0u;
};

struct WorldState {
    i32 scenario_id = 0;
    i32 scenario_step = 0;
    u32 area_id = 0u;
    u32 game_mode = 0u;
    u32 zenny = 0u;
    u32 battle_count = 0u;
    u32 frame_count = 0u;
    i32 pos_x = 0;
    i32 pos_y = 0;
    i32 pos_z = 0;
    u32 rng_state = 0u;
    u32 play_frames = 0u;
    std::array<WorldPartyMember, kWorldPartyCapacity> party{};
    u32 party_count = 0u;
    u32 encounter = 0u;
    u32 round = 0u;
    bool has_battle = false;
    bool has_position = false;
    bool is_random = false;
    std::array<WorldEnemy, kWorldEnemyCapacity> enemies{};
    u32 enemy_count = 0u;
};

struct ProgramImage {
    const char* name = nullptr;
    const char* disc_id = nullptr;
    u32 load_address = 0u;
    u32 first_word = 0u;
    u32 code_begin = 0u;
    u32 code_end = 0u;
    bool is_resident = false;
    i32 emi_slot = -1;
    i32 entry_slot = -1;
    i32 image_index = -1;

    [[nodiscard]] bool HasCodeRange() const noexcept { return code_begin < code_end; }
};

struct StateRegion {
    void* ptr = nullptr;
    usize size = 0u;

    [[nodiscard]] void* ResolvedPtr() const noexcept { return ptr; }
    [[nodiscard]] usize ResolvedSize() const noexcept { return size; }
};

struct StatePointerSpan {
    u32 region_index = 0u;
    u32 base_offset = 0u;
    u32 stride = 0u;
    u32 count = 0u;
    bool gpu_tag = false;
};

class OverlayRegistry {
public:
    struct SlotHooks {
        void (*on_activate)(const ProgramImage& image) = nullptr;
        void (*on_forget)(const ProgramImage& image) = nullptr;
        void (*on_forget_all)() = nullptr;
    };

    void Init(std::span<const ProgramImage> catalog, SlotHooks hooks);
    void SetSlotHooks(SlotHooks hooks) noexcept { m_hooks = hooks; }
    void SetAfterRestore(void (*fn)()) noexcept { m_after_restore = fn; }
    void SetPendingTransferImage(std::optional<usize> index) noexcept { m_pending_index = index; }
    [[nodiscard]] std::optional<usize> PendingTransferImage() const noexcept { return m_pending_index; }

    [[nodiscard]] const ProgramImage* Named(StrView name) const noexcept;
    [[nodiscard]] const ProgramImage* Find(u32 load_arg, u32 first_word) const noexcept;
    [[nodiscard]] const ProgramImage* FindByEmi1Based(i32 emi_slot, i32 entry_slot) const noexcept;
    [[nodiscard]] usize ImageIndex(const ProgramImage& image) const noexcept;

    void Activate(const ProgramImage& image);
    void ForgetOverlapping(u32 start, u32 end);
    void ForgetAll();
    void NotifyAfterRestore();
    [[nodiscard]] std::span<const usize> Installed() const noexcept { return m_installed; }
    [[nodiscard]] bool WasActivated(StrView name) const noexcept;

private:
    void ResetImageTracking();
    std::span<const ProgramImage> m_catalog{};
    SlotHooks m_hooks{};
    void (*m_after_restore)() = nullptr;
    std::vector<usize> m_installed{};
    std::vector<bool> m_activated{};
    std::optional<usize> m_pending_index{};
};

enum class LifecycleEvent : u8 {
    GameLoaded = 0,
    SessionReset,
    BattleStart,
    BattleEnd,
    StateRestored,
};

struct LifecycleCallbacks {
    void (*on_game_loaded)() = nullptr;
    void (*on_session_reset)() = nullptr;
    void (*on_battle_start)() = nullptr;
    void (*on_battle_end)() = nullptr;
    void (*on_state_restored)() = nullptr;
};

class RuntimeLifecycleRegistry final {
public:
    bool Register(StrView name, const LifecycleCallbacks& callbacks) noexcept;
    void Unregister(StrView name) noexcept;
    void Dispatch(LifecycleEvent event) const noexcept;
    void Clear() noexcept;
    [[nodiscard]] usize Count() const noexcept { return m_entries.size(); }

private:
    struct Entry {
        StrView name{};
        LifecycleCallbacks callbacks{};
    };

    std::vector<Entry> m_entries{};
};

[[nodiscard]] RuntimeLifecycleRegistry& ActiveLifecycleRegistry() noexcept;

[[nodiscard]] std::span<const ProgramImage> NativeProgramImages();
[[nodiscard]] std::span<const StateRegion> NativeStateRegions();
[[nodiscard]] std::span<const StatePointerSpan> NativePointerSpans();
[[nodiscard]] OverlayRegistry::SlotHooks NativeSlotHooks();
[[nodiscard]] u32* NativeEmiStepPtr();
void NativeResetAll();
void ResetRestoredOrderingTables() noexcept;
void RebuildRestoredScenePackets() noexcept;

[[nodiscard]] WorldState ReadWorldState() noexcept;
[[nodiscard]] ::core::u64 HashNativeProgress(::core::u64 hash) noexcept;
[[nodiscard]] u16 ReadObservedArea() noexcept;
[[nodiscard]] ScenePhase ReadScenePhase() noexcept;
[[nodiscard]] bool AcceptsFieldInput() noexcept;
[[nodiscard]] bool ReadIsLoadingTransition() noexcept;
[[nodiscard]] CardSaveReadiness ReadCardSaveReadiness() noexcept;
[[nodiscard]] bool TryOpenCardSave() noexcept;

} // namespace bof3::bridge
