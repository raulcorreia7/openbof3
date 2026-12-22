#include <bof3/systems/area_registry.hpp>

namespace bof3::systems {

void DomainRegistry::register_area(AreaEntry entry) {
    if (entry.key.empty()) return;
    if (entry.id.empty()) entry.id = AreaId{entry.key};
    area_keys_.insert_or_assign(entry.id.value.hash, entry.key);
    areas_.insert_or_assign(entry.key, std::move(entry));
}

void DomainRegistry::register_chapter(ChapterEntry entry) {
    if (entry.key.empty()) return;
    if (entry.id.empty()) entry.id = ChapterId{entry.key};
    chapters_.insert_or_assign(entry.key, std::move(entry));
}

void DomainRegistry::register_boss(BossEntry entry) {
    if (entry.key.empty()) return;
    if (entry.id.empty()) entry.id = BossId{entry.key};
    bosses_.insert_or_assign(entry.key, std::move(entry));
}

void DomainRegistry::register_magic(MagicEntry entry) {
    if (entry.key.empty()) return;
    if (entry.id.empty()) entry.id = MagicId{entry.key};
    magics_.insert_or_assign(entry.key, std::move(entry));
}

void DomainRegistry::register_commu(CommuEntry entry) {
    if (entry.key.empty()) return;
    if (entry.id.empty()) entry.id = CommuId{entry.key};
    commus_.insert_or_assign(entry.key, std::move(entry));
}

const AreaEntry* DomainRegistry::find_area(StrView key) const noexcept {
    const auto it = areas_.find(key);
    return it == areas_.end() ? nullptr : &it->second;
}

const AreaEntry* DomainRegistry::find_area(AreaId id) const noexcept {
    const auto key_it = area_keys_.find(id.value.hash);
    if (key_it == area_keys_.end()) return nullptr;
    return find_area(key_it->second);
}

const ChapterEntry* DomainRegistry::find_chapter(StrView key) const noexcept {
    const auto it = chapters_.find(key);
    return it == chapters_.end() ? nullptr : &it->second;
}

const BossEntry* DomainRegistry::find_boss(StrView key) const noexcept {
    const auto it = bosses_.find(key);
    return it == bosses_.end() ? nullptr : &it->second;
}

const MagicEntry* DomainRegistry::find_magic(StrView key) const noexcept {
    const auto it = magics_.find(key);
    return it == magics_.end() ? nullptr : &it->second;
}

const CommuEntry* DomainRegistry::find_commu(StrView key) const noexcept {
    const auto it = commus_.find(key);
    return it == commus_.end() ? nullptr : &it->second;
}

void DomainRegistry::bind_area_hook(AreaId id, AreaHookFn hook) {
    if (id.empty() || !hook) return;
    area_hooks_[id.value.hash].push_back(std::move(hook));
}

void DomainRegistry::bind_chapter_hook(ChapterId id, ChapterHookFn hook) {
    if (id.empty() || !hook) return;
    chapter_hooks_[id.value.hash].push_back(std::move(hook));
}

void DomainRegistry::bind_boss_hook(BossId id, BossHookFn hook) {
    if (id.empty() || !hook) return;
    boss_hooks_[id.value.hash].push_back(std::move(hook));
}

void DomainRegistry::bind_magic_hook(MagicId id, MagicHookFn hook) {
    if (id.empty() || !hook) return;
    magic_hooks_[id.value.hash].push_back(std::move(hook));
}

usize DomainRegistry::dispatch_area_enter(entt::registry& reg, AreaId id) const {
    const auto it = area_hooks_.find(id.value.hash);
    if (it == area_hooks_.end()) return 0u;
    for (const AreaHookFn& hook : it->second) {
        hook(reg, id);
    }
    return it->second.size();
}

usize DomainRegistry::dispatch_chapter_start(entt::registry& reg, ChapterId id) const {
    const auto it = chapter_hooks_.find(id.value.hash);
    if (it == chapter_hooks_.end()) return 0u;
    for (const ChapterHookFn& hook : it->second) {
        hook(reg, id);
    }
    return it->second.size();
}

usize DomainRegistry::dispatch_boss_spawn(entt::registry& reg, BossId id, entt::entity boss) const {
    const auto it = boss_hooks_.find(id.value.hash);
    if (it == boss_hooks_.end()) return 0u;
    for (const BossHookFn& hook : it->second) {
        hook(reg, id, boss);
    }
    return it->second.size();
}

usize DomainRegistry::dispatch_magic_cast(entt::registry& reg, MagicId id, entt::entity caster) const {
    const auto it = magic_hooks_.find(id.value.hash);
    if (it == magic_hooks_.end()) return 0u;
    for (const MagicHookFn& hook : it->second) {
        hook(reg, id, caster);
    }
    return it->second.size();
}

} // namespace bof3::systems
