#pragma once

#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>
#include <engine/client/mod_storage.hpp>
#include <engine/sim/mod_profile.hpp>

namespace client {

using namespace core;
using core::StrView;

class ModPreferences {
public:
    [[nodiscard]] static Expected<ModPreferences, ModProfileError> Open(StrView profile_dir,
                                                                        ModProfileLimits limits = {});
    [[nodiscard]] const sim::ModStateSnapshot& State() const noexcept { return m_baseline; }
    [[nodiscard]] Span<const sim::ModSetting> Settings() const noexcept { return m_baseline.settings; }
    [[nodiscard]] bool Persistent() const noexcept { return m_store.has_value(); }

    [[nodiscard]] Expected<void, ModProfileError> Save(Span<const sim::ModSetting> current);
    [[nodiscard]] Expected<void, ModProfileError> SaveBlobs(const sim::ModSaveStore& saves);

private:
    ModPreferences() = default;

    Opt<ModProfileStore> m_store;
    sim::ModStateSnapshot m_baseline;
};

} // namespace client
