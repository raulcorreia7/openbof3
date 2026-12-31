#pragma once

// Data-driven UI screen registry supporting manifest-defined screens (ui/screens.toml),
// per-screen band/role/input-routing/native-UI-replacement policies, and pack teardown.

#include <engine/client/ui/overlay_stack.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace client::ui {

enum class ScreenRole : core::u8 {
    Hud = 0u,
    Overlay = 1u,
    Modal = 2u,
    FullscreenMenu = 3u,
    System = 4u,
};

enum class InputRoutingMode : core::u8 {
    GameOnly = 0u,
    GameAndUi = 1u,
    UiOnly = 2u,
};

enum class NativeUiPolicy : core::u8 {
    Coexist = 0u,
    ReplaceNativeUi = 1u,
};

enum class FocusRestorePolicy : core::u8 {
    RememberLast = 0u,
    ResetToDefault = 1u,
};

struct ScreenDescriptor {
    core::Str id{};
    core::Str document_path{};
    OverlayBand band = OverlayBand::BaseHud;
    ScreenRole role = ScreenRole::Hud;
    InputRoutingMode input_mode = InputRoutingMode::GameOnly;
    NativeUiPolicy native_policy = NativeUiPolicy::Coexist;
    FocusRestorePolicy focus_policy = FocusRestorePolicy::RememberLast;
    core::Str default_focus_id{};
    core::u32 screen_bit = 0u; // Optional bitmask value (e.g. 1u << bit_index) for ABI interop.
    core::u32 owner_pack_id = kBuiltinOverlayOwnerPackId;
    core::u64 generation = kBuiltinOverlayGeneration;
    bool pause_world_input = false;
    bool cancel_closes = false;
};

class ScreenRegistry {
public:
    bool Register(ScreenDescriptor desc);
    bool Unregister(core::StrView id);
    core::usize RemoveByOwner(core::u32 owner_pack_id, core::u64 generation);
    void Clear() noexcept;

    bool LoadManifestToml(core::StrView toml_text, core::u32 owner_pack_id = kBuiltinOverlayOwnerPackId,
                          core::u64 generation = kBuiltinOverlayGeneration, core::Str* out_error = nullptr);

    [[nodiscard]] const ScreenDescriptor* Find(core::StrView id) const noexcept;
    [[nodiscard]] const ScreenDescriptor* FindByDocumentPath(core::StrView path) const noexcept;
    [[nodiscard]] core::u32 MaskForScreen(core::StrView id) const noexcept;
    [[nodiscard]] core::Span<const ScreenDescriptor> All() const noexcept { return m_screens; }
    [[nodiscard]] core::usize Count() const noexcept { return m_screens.size(); }
    [[nodiscard]] bool Empty() const noexcept { return m_screens.empty(); }

private:
    std::vector<ScreenDescriptor> m_screens{};
};

} // namespace client::ui
