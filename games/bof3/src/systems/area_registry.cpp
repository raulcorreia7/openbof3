#include <bof3/systems/area_registry.hpp>

namespace bof3::systems {

void DomainRegistry::RegisterArea(AreaEntry entry) {
    if (entry.key.empty()) return;
    if (entry.id.empty()) entry.id = AreaId{entry.key};
    m_area_keys.insert_or_assign(entry.id.value.hash, entry.key);
    m_areas.insert_or_assign(entry.key, std::move(entry));
}

void DomainRegistry::RegisterChapter(ChapterEntry entry) {
    if (entry.key.empty()) return;
    if (entry.id.empty()) entry.id = ChapterId{entry.key};
    m_chapters.insert_or_assign(entry.key, std::move(entry));
}

void DomainRegistry::RegisterBoss(BossEntry entry) {
    if (entry.key.empty()) return;
    if (entry.id.empty()) entry.id = BossId{entry.key};
    m_bosses.insert_or_assign(entry.key, std::move(entry));
}

void DomainRegistry::RegisterMagic(MagicEntry entry) {
    if (entry.key.empty()) return;
    if (entry.id.empty()) entry.id = MagicId{entry.key};
    m_magics.insert_or_assign(entry.key, std::move(entry));
}

void DomainRegistry::RegisterCommu(CommuEntry entry) {
    if (entry.key.empty()) return;
    if (entry.id.empty()) entry.id = CommuId{entry.key};
    m_commus.insert_or_assign(entry.key, std::move(entry));
}

const AreaEntry* DomainRegistry::FindArea(StrView key) const noexcept {
    const auto it = m_areas.find(key);
    return it == m_areas.end() ? nullptr : &it->second;
}

const AreaEntry* DomainRegistry::FindArea(AreaId id) const noexcept {
    const auto key_it = m_area_keys.find(id.value.hash);
    if (key_it == m_area_keys.end()) return nullptr;
    return FindArea(key_it->second);
}

const ChapterEntry* DomainRegistry::FindChapter(StrView key) const noexcept {
    const auto it = m_chapters.find(key);
    return it == m_chapters.end() ? nullptr : &it->second;
}

const BossEntry* DomainRegistry::FindBoss(StrView key) const noexcept {
    const auto it = m_bosses.find(key);
    return it == m_bosses.end() ? nullptr : &it->second;
}

const MagicEntry* DomainRegistry::FindMagic(StrView key) const noexcept {
    const auto it = m_magics.find(key);
    return it == m_magics.end() ? nullptr : &it->second;
}

const CommuEntry* DomainRegistry::FindCommu(StrView key) const noexcept {
    const auto it = m_commus.find(key);
    return it == m_commus.end() ? nullptr : &it->second;
}

void DomainRegistry::BindAreaHook(AreaId id, AreaHookFn hook) {
    if (id.empty() || !hook) return;
    m_area_hooks[id.value.hash].push_back(std::move(hook));
}

void DomainRegistry::BindChapterHook(ChapterId id, ChapterHookFn hook) {
    if (id.empty() || !hook) return;
    m_chapter_hooks[id.value.hash].push_back(std::move(hook));
}

void DomainRegistry::BindBossHook(BossId id, BossHookFn hook) {
    if (id.empty() || !hook) return;
    m_boss_hooks[id.value.hash].push_back(std::move(hook));
}

void DomainRegistry::BindMagicHook(MagicId id, MagicHookFn hook) {
    if (id.empty() || !hook) return;
    m_magic_hooks[id.value.hash].push_back(std::move(hook));
}

usize DomainRegistry::DispatchAreaEnter(entt::registry& reg, AreaId id) const {
    const auto it = m_area_hooks.find(id.value.hash);
    if (it == m_area_hooks.end()) return 0u;
    for (const AreaHookFn& hook : it->second) {
        hook(reg, id);
    }
    return it->second.size();
}

usize DomainRegistry::DispatchChapterStart(entt::registry& reg, ChapterId id) const {
    const auto it = m_chapter_hooks.find(id.value.hash);
    if (it == m_chapter_hooks.end()) return 0u;
    for (const ChapterHookFn& hook : it->second) {
        hook(reg, id);
    }
    return it->second.size();
}

usize DomainRegistry::DispatchBossSpawn(entt::registry& reg, BossId id, entt::entity boss) const {
    const auto it = m_boss_hooks.find(id.value.hash);
    if (it == m_boss_hooks.end()) return 0u;
    for (const BossHookFn& hook : it->second) {
        hook(reg, id, boss);
    }
    return it->second.size();
}

usize DomainRegistry::DispatchMagicCast(entt::registry& reg, MagicId id, entt::entity caster) const {
    const auto it = m_magic_hooks.find(id.value.hash);
    if (it == m_magic_hooks.end()) return 0u;
    for (const MagicHookFn& hook : it->second) {
        hook(reg, id, caster);
    }
    return it->second.size();
}

} // namespace bof3::systems
