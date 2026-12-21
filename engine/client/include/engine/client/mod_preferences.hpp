#pragma once

#include <engine/client/mod_storage.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/mod_profile.hpp>

namespace engine::client {

using namespace engine::types;
using engine::core::StrView;

class ModPreferences {
public:
    [[nodiscard]] static Expected<ModPreferences, ModProfileError> open(StrView profile_dir,
                                                                        ModProfileLimits limits = {});
    [[nodiscard]] const sim::ModStateSnapshot& state() const noexcept { return baseline_; }
    [[nodiscard]] Span<const sim::ModSetting> settings() const noexcept { return baseline_.settings; }
    [[nodiscard]] bool persistent() const noexcept { return store_.has_value(); }

    [[nodiscard]] Expected<void, ModProfileError> save(Span<const sim::ModSetting> current);
    [[nodiscard]] Expected<void, ModProfileError> save_blobs(const sim::ModSaveStore& saves);

private:
    ModPreferences() = default;

    Opt<ModProfileStore> store_;
    sim::ModStateSnapshot baseline_;
};

} // namespace engine::client
