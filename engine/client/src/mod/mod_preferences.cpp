#include <engine/base/paths/utf8.hpp>
#include <engine/client/mod_preferences.hpp>

#include <algorithm>
#include <utility>
#include <vector>

namespace client {
namespace {

std::vector<sim::ModSetting> OrderedSettings(Span<const sim::ModSetting> current) {
    std::vector<sim::ModSetting> out(current.begin(), current.end());
    std::ranges::sort(out, [](const sim::ModSetting& lhs, const sim::ModSetting& rhs) {
        if (lhs.mod_id != rhs.mod_id) return lhs.mod_id < rhs.mod_id;
        if (lhs.id != rhs.id) return lhs.id < rhs.id;
        return lhs.value < rhs.value;
    });
    return out;
}

} // namespace

Expected<ModPreferences, ModProfileError> ModPreferences::Open(StrView profile_dir, ModProfileLimits limits) {
    ModPreferences out;
    if (profile_dir.empty()) return out;

    const auto directory = core::PathFromUtf8(profile_dir);
    if (directory.empty()) return std::unexpected(ModProfileError::InvalidPath);

    auto store = ModProfileStore::Open(directory / "mods.bin", limits);
    if (!store) return std::unexpected(store.error());

    auto loaded = store->Load();
    if (!loaded) return std::unexpected(loaded.error());

    out.m_store.emplace(std::move(*store));
    out.m_baseline = std::move(*loaded);
    return out;
}

Expected<void, ModProfileError> ModPreferences::Save(Span<const sim::ModSetting> current) {
    if (!m_store) return {};

    auto ordered = OrderedSettings(current);
    if (ordered == m_baseline.settings) return {};

    auto persisted = m_store->Load();
    if (!persisted) return std::unexpected(persisted.error());

    if (persisted->settings != m_baseline.settings) return std::unexpected(ModProfileError::Conflict);
    persisted->settings = std::move(ordered);
    auto saved = m_store->Save(*persisted);
    if (!saved) return std::unexpected(saved.error());

    m_baseline.settings = std::move(persisted->settings);
    return {};
}

Expected<void, ModProfileError> ModPreferences::SaveBlobs(const sim::ModSaveStore& saves) {
    if (!m_store || saves.blobs == m_baseline.saves.blobs) return {};
    auto current = m_store->Load();
    if (!current) return std::unexpected(current.error());
    const auto& original = m_baseline.saves.blobs;
    auto& disk = current->saves.blobs;
    bool changed = false;
    for (const auto& [id, bytes] : saves.blobs) {
        const auto before = original.find(id);
        if (before != original.end() && before->second == bytes) continue;
        const auto existing = disk.find(id);
        if (existing != disk.end() && existing->second == bytes) continue;
        if ((before == original.end()) != (existing == disk.end()) ||
            (existing != disk.end() && existing->second != before->second))
            return std::unexpected(ModProfileError::Conflict);
        disk.insert_or_assign(id, bytes);
        changed = true;
    }
    if (changed) {
        if (auto result = m_store->Save(*current); !result) return result;
    }
    m_baseline.saves = saves;
    return {};
}

} // namespace client
