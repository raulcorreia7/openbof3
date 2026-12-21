#include <engine/client/mod_preferences.hpp>
#include <foundation/paths/utf8.hpp>

#include <algorithm>
#include <utility>
#include <vector>

namespace engine::client {
namespace {

std::vector<sim::ModSetting> ordered_settings(Span<const sim::ModSetting> current) {
    std::vector<sim::ModSetting> out(current.begin(), current.end());
    std::ranges::sort(out, [](const sim::ModSetting& lhs, const sim::ModSetting& rhs) {
        if (lhs.mod_id != rhs.mod_id) return lhs.mod_id < rhs.mod_id;
        if (lhs.id != rhs.id) return lhs.id < rhs.id;
        return lhs.value < rhs.value;
    });
    return out;
}

} // namespace

Expected<ModPreferences, ModProfileError> ModPreferences::open(StrView profile_dir, ModProfileLimits limits) {
    ModPreferences out;
    if (profile_dir.empty()) return out;

    const auto directory = foundation::paths::path_from_utf8(profile_dir);
    if (directory.empty()) return std::unexpected(ModProfileError::invalid_path);

    auto store = ModProfileStore::open(directory / "mods.bin", limits);
    if (!store) return std::unexpected(store.error());

    auto loaded = store->load();
    if (!loaded) return std::unexpected(loaded.error());

    out.store_.emplace(std::move(*store));
    out.baseline_ = std::move(*loaded);
    return out;
}

Expected<void, ModProfileError> ModPreferences::save(Span<const sim::ModSetting> current) {
    if (!store_) return {};

    auto ordered = ordered_settings(current);
    if (ordered == baseline_.settings) return {};

    auto persisted = store_->load();
    if (!persisted) return std::unexpected(persisted.error());

    if (persisted->settings != baseline_.settings) return std::unexpected(ModProfileError::conflict);
    persisted->settings = std::move(ordered);
    auto saved = store_->save(*persisted);
    if (!saved) return std::unexpected(saved.error());

    baseline_.settings = std::move(persisted->settings);
    return {};
}

Expected<void, ModProfileError> ModPreferences::save_blobs(const sim::ModSaveStore& saves) {
    if (!store_ || saves.blobs == baseline_.saves.blobs) return {};
    auto current = store_->load();
    if (!current) return std::unexpected(current.error());
    const auto& original = baseline_.saves.blobs;
    auto& disk = current->saves.blobs;
    bool changed = false;
    for (const auto& [id, bytes] : saves.blobs) {
        const auto before = original.find(id);
        if (before != original.end() && before->second == bytes) continue;
        const auto existing = disk.find(id);
        if (existing != disk.end() && existing->second == bytes) continue;
        if ((before == original.end()) != (existing == disk.end()) ||
            (existing != disk.end() && existing->second != before->second))
            return std::unexpected(ModProfileError::conflict);
        disk.insert_or_assign(id, bytes);
        changed = true;
    }
    if (changed) {
        if (auto result = store_->save(*current); !result) return result;
    }
    baseline_.saves = saves;
    return {};
}

} // namespace engine::client
