#pragma once

// Owning schema registry, (owner_pack_id, generation)-scoped dynamic settings,
// change subscriptions, assignment parser, and lossless TOML I/O contract.

#include <engine/client/settings/settings.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <functional>
#include <memory>
#include <vector>

namespace client::settings {

using core::Opt;
using core::Span;
using core::u16;

inline constexpr f32 kDefaultFloatStep = 0.05f;
inline constexpr u16 kDynamicSettingBinding = 0u;
inline constexpr u32 kBuiltinSettingOwnerPackId = 0u;
inline constexpr u64 kBuiltinSettingGeneration = 0u;

enum class SettingKind : u8 {
    Bool = 0,
    Choice,
    IntRange,
    FloatRange,
    String,
    StringList,
};

enum class IntNormalizerKind : u8 {
    Clamp = 0,
    FrameLimit,
};

struct SettingChoice {
    Str config_name{};
    Str label{};
    i32 value = 0;

    [[nodiscard]] bool operator==(const SettingChoice&) const noexcept = default;
};

// Fully owning setting descriptor (zero borrowed choice spans or DSO function pointers).
struct SettingSpec {
    Str id{};
    SettingKind kind = SettingKind::Bool;
    Str section{};
    Str key{};
    Str label{};
    Str help{};
    bool config_as_int = false;
    bool has_hard_int_bounds = false;
    i32 int_min = 0;
    i32 int_max = 0;
    i32 int_step = 1;
    i64 hard_int_min = 0;
    i64 hard_int_max = 0;
    f32 float_min = 0.0f;
    f32 float_max = 1.0f;
    f32 float_step = kDefaultFloatStep;
    IntNormalizerKind int_normalizer = IntNormalizerKind::Clamp;
    std::vector<SettingChoice> choices{};
    DynamicSettingValue default_value{};
    u32 owner_pack_id = kBuiltinSettingOwnerPackId;
    u64 generation = kBuiltinSettingGeneration;
    u16 builtin_binding = kDynamicSettingBinding;
};

struct ModSettingDescriptor {
    Str key{};
    SettingKind kind = SettingKind::Bool;
    Str section{};
    Str label{};
    Str help{};
    DynamicSettingValue default_value{};
    i32 min_int = 0;
    i32 max_int = 0;
    i32 step_int = 1;
    f32 min_float = 0.0f;
    f32 max_float = 1.0f;
    f32 step_float = kDefaultFloatStep;
    std::vector<SettingChoice> allowed_values{};
};

[[nodiscard]] constexpr u32 SettingOwnerPackId(StrView owner_pack) noexcept {
    if (owner_pack.empty()) return kBuiltinSettingOwnerPackId;
    const u32 hash = static_cast<u32>(core::HashStr64(owner_pack) & 0xFFFF'FFFFULL);
    return hash == kBuiltinSettingOwnerPackId ? 1u : hash;
}

[[nodiscard]] constexpr i64 SettingHardIntMin(const SettingSpec& spec) noexcept {
    return spec.has_hard_int_bounds ? spec.hard_int_min : static_cast<i64>(spec.int_min);
}

[[nodiscard]] constexpr i64 SettingHardIntMax(const SettingSpec& spec) noexcept {
    return spec.has_hard_int_bounds ? spec.hard_int_max : static_cast<i64>(spec.int_max);
}

[[nodiscard]] inline StrView SettingConfigSection(const SettingSpec& spec) noexcept {
    if (!spec.section.empty()) return spec.section;
    const StrView id_view{spec.id};
    const usize dot = id_view.find('.');
    return dot == StrView::npos ? StrView{} : id_view.substr(0u, dot);
}

[[nodiscard]] inline StrView SettingConfigKey(const SettingSpec& spec) noexcept {
    if (!spec.key.empty()) return spec.key;
    const StrView id_view{spec.id};
    const usize dot = id_view.find('.');
    return dot == StrView::npos ? id_view : id_view.substr(dot + 1u);
}

[[nodiscard]] i32 NormalizeSettingInt(const SettingSpec& spec, i64 raw) noexcept;
[[nodiscard]] Opt<i32> MatchChoiceToken(const SettingSpec& spec, StrView text) noexcept;
[[nodiscard]] Opt<i32> MatchChoiceValue(const SettingSpec& spec, i64 raw) noexcept;
[[nodiscard]] StrView ChoiceConfigName(const SettingSpec& spec, i32 value) noexcept;

[[nodiscard]] Opt<bool> ReadSettingBool(const SettingSpec& spec, const ClientSettings& settings);
bool WriteSettingBool(const SettingSpec& spec, ClientSettings& settings, bool value);
[[nodiscard]] Opt<i32> ReadSettingInt(const SettingSpec& spec, const ClientSettings& settings);
bool WriteSettingInt(const SettingSpec& spec, ClientSettings& settings, i32 value);
[[nodiscard]] Opt<f32> ReadSettingFloat(const SettingSpec& spec, const ClientSettings& settings);
bool WriteSettingFloat(const SettingSpec& spec, ClientSettings& settings, f32 value);
[[nodiscard]] Opt<Str> ReadSettingString(const SettingSpec& spec, const ClientSettings& settings);
bool WriteSettingString(const SettingSpec& spec, ClientSettings& settings, StrView value);
[[nodiscard]] Opt<std::vector<Str>> ReadSettingStringList(const SettingSpec& spec, const ClientSettings& settings);
bool WriteSettingStringList(const SettingSpec& spec, ClientSettings& settings, std::vector<Str> value);

using SettingChangedCallback = std::function<void(StrView setting_id)>;

class ISettingsRegistry {
public:
    virtual ~ISettingsRegistry() = default;

    [[nodiscard]] virtual const SettingSpec* Find(StrView id) const noexcept = 0;
    [[nodiscard]] virtual Span<const SettingSpec* const> RegisteredSpecs() const noexcept = 0;
    virtual bool RegisterSpec(const SettingSpec& spec) = 0;
    virtual bool RegisterOwnedSpec(SettingSpec spec, u32 owner_pack_id, u64 generation) = 0;
    virtual void RegisterSchema(Span<const SettingSpec> specs) = 0;
    virtual usize RemoveByOwner(u32 owner_pack_id, u64 generation) = 0;
    virtual u64 Subscribe(StrView prefix_or_id, SettingChangedCallback callback) = 0;
    virtual void Unsubscribe(u64 token) noexcept = 0;
    virtual void NotifyChanged(StrView setting_id) const = 0;
    virtual bool Apply(ClientSettings& settings, StrView assignment, Str* out_error = nullptr) const = 0;
};

class SettingsRegistry final : public ISettingsRegistry {
public:
    SettingsRegistry() = default;
    explicit SettingsRegistry(Span<const SettingSpec> initial_schema);
    SettingsRegistry(SettingsRegistry&&) noexcept = default;
    SettingsRegistry& operator=(SettingsRegistry&&) noexcept = default;
    SettingsRegistry(const SettingsRegistry&) = delete;
    SettingsRegistry& operator=(const SettingsRegistry&) = delete;

    [[nodiscard]] static SettingsRegistry WithBuiltins();

    [[nodiscard]] const SettingSpec* Find(StrView id) const noexcept override;
    [[nodiscard]] Span<const SettingSpec* const> RegisteredSpecs() const noexcept override;
    bool RegisterSpec(const SettingSpec& spec) override;
    bool RegisterOwnedSpec(SettingSpec spec, u32 owner_pack_id, u64 generation) override;
    bool SyncOwnedModSettings(StrView owner_pack, u64 generation, Span<const ModSettingDescriptor> specs,
                              ClientSettings* settings = nullptr);
    void RegisterSchema(Span<const SettingSpec> specs) override;
    usize RemoveByOwner(u32 owner_pack_id, u64 generation) override;
    u64 Subscribe(StrView prefix_or_id, SettingChangedCallback callback) override;
    u64 SubscribeOwned(StrView prefix_or_id, SettingChangedCallback callback, u32 owner_pack_id, u64 generation);
    void Unsubscribe(u64 token) noexcept override;
    void NotifyChanged(StrView setting_id) const override;
    bool Apply(ClientSettings& settings, StrView assignment, Str* out_error = nullptr) const override;

private:
    struct Observer {
        u64 token = 0u;
        Str prefix_or_id{};
        SettingChangedCallback callback{};
        u32 owner_pack_id = kBuiltinSettingOwnerPackId;
        u64 generation = kBuiltinSettingGeneration;
    };

    [[nodiscard]] SettingSpec* FindMutable(StrView id) noexcept;
    void RebuildSpecIndex();

    std::vector<std::unique_ptr<SettingSpec>> m_owned_specs{};
    std::vector<const SettingSpec*> m_specs{};
    std::vector<Observer> m_observers{};
    u64 m_next_token = 1u;
};

[[nodiscard]] Span<const SettingSpec> BuiltinSettingSpecs() noexcept;
[[nodiscard]] ISettingsRegistry& DefaultSettingsRegistry() noexcept;

[[nodiscard]] Span<const StrView> RetiredVideoKeys() noexcept;
[[nodiscard]] bool IsRetiredSettingKey(StrView key) noexcept;

[[nodiscard]] bool ParseSettingsToml(StrView toml_text, ClientSettings& out, Str* out_error = nullptr);
[[nodiscard]] bool ParseSettingsToml(StrView toml_text, const ISettingsRegistry& registry, ClientSettings& out,
                                     Str* out_error = nullptr, bool* has_video_tuning = nullptr);
[[nodiscard]] core::Expected<Str, Str> UpdateSettingsToml(StrView text, const ClientSettings& before,
                                                          const ClientSettings& after);
[[nodiscard]] Str SerializeSettingsToml(const ClientSettings& settings);
[[nodiscard]] Str SerializeSettingsToml(const ClientSettings& settings, const ISettingsRegistry& registry);

enum class LookPresetId : i32 {
    Vanilla = 0,
    Enhanced = 1,
    Smooth = 2,
    SteamDeck = 3,
    ModernHd = 4,
    Custom = 5,
};

void ApplyLookPreset(VideoSettings& v, LookPresetId id) noexcept;
[[nodiscard]] LookPresetId DetectLookPreset(const VideoSettings& v) noexcept;

enum class ScenePresetId : i32 {
    Vanilla = 0,
    CrispHd = 1,
    Hd2d = 2,
    Hd2dPlus = 3,
    Custom = 4,
    Diorama = 5,
};

void ApplyScenePreset(VideoSettings& v, ScenePresetId id) noexcept;
[[nodiscard]] ScenePresetId DetectScenePreset(const VideoSettings& v) noexcept;

enum class AudioPresetId : i32 {
    Vanilla = 0,
    ModernStudio = 1,
    WarmAnalog = 2,
    WideCinema = 3,
    HeadphonesNight = 4,
    Custom = 5,
};

void ApplyAudioPreset(AudioSettings& a, AudioPresetId id) noexcept;
[[nodiscard]] AudioPresetId DetectAudioPreset(const AudioSettings& a) noexcept;

enum class FeedbackPresetId : i32 {
    Off = 0,
    Subtle = 1,
    Modern = 2,
    Arcade = 3,
    HapticsOnly = 4,
    Custom = 5,
};

void ApplyFeedbackPreset(GameplaySettings& g, FeedbackPresetId id) noexcept;
[[nodiscard]] FeedbackPresetId DetectFeedbackPreset(const GameplaySettings& g) noexcept;

} // namespace client::settings
