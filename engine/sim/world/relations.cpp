#include <engine/sim/relations.hpp>

#include <algorithm>

namespace sim {

namespace {

template <class Vec, class T> void EraseValue(Vec& vec, const T& val) {
    vec.erase(std::remove(vec.begin(), vec.end(), val), vec.end());
}

template <class Vec, class T> void PushUnique(Vec& vec, const T& val) {
    if (std::find(vec.begin(), vec.end(), val) == vec.end()) {
        vec.push_back(val);
    }
}

template <class IndexMap, class Key> void DetachIndexKey(IndexMap& index, entt::entity entity, const Key& key) {
    if (auto it = index.find(entity); it != index.end()) {
        EraseValue(it->second, key);
        if (it->second.empty()) index.erase(it);
    }
}

template <class StoreMap, class IndexMap>
void RemoveOutgoingExclusive(StoreMap& exclusive, IndexMap& by_source, IndexMap& by_target, entt::entity entity) {
    auto src_it = by_source.find(entity);
    if (src_it == by_source.end()) return;
    const auto keys = std::move(src_it->second);
    by_source.erase(src_it);
    for (const auto& key : keys) {
        const auto it = exclusive.find(key);
        if (it == exclusive.end()) continue;
        const entt::entity tgt = it->second;
        exclusive.erase(it);
        DetachIndexKey(by_target, tgt, key);
    }
}

template <class StoreMap, class IndexMap>
void RemoveIncomingExclusive(StoreMap& exclusive, IndexMap& by_source, IndexMap& by_target, entt::entity entity) {
    auto tgt_it = by_target.find(entity);
    if (tgt_it == by_target.end()) return;
    const auto keys = std::move(tgt_it->second);
    by_target.erase(tgt_it);
    for (const auto& key : keys) {
        exclusive.erase(key);
        DetachIndexKey(by_source, key.source, key);
    }
}

template <class StoreMap, class IndexMap>
void RemoveOutgoingMulti(StoreMap& multi, IndexMap& by_source, IndexMap& by_target, entt::entity entity) {
    auto src_it = by_source.find(entity);
    if (src_it == by_source.end()) return;
    const auto keys = std::move(src_it->second);
    by_source.erase(src_it);
    for (const auto& key : keys) {
        const auto it = multi.find(key);
        if (it == multi.end()) continue;
        const auto targets = std::move(it->second);
        multi.erase(it);
        for (const entt::entity tgt : targets) {
            DetachIndexKey(by_target, tgt, key);
        }
    }
}

template <class StoreMap, class IndexMap>
void RemoveIncomingMulti(StoreMap& multi, IndexMap& by_source, IndexMap& by_target, entt::entity entity) {
    auto tgt_it = by_target.find(entity);
    if (tgt_it == by_target.end()) return;
    const auto keys = std::move(tgt_it->second);
    by_target.erase(tgt_it);
    for (const auto& key : keys) {
        const auto it = multi.find(key);
        if (it == multi.end()) continue;
        EraseValue(it->second, entity);
        if (it->second.empty()) {
            multi.erase(it);
            DetachIndexKey(by_source, key.source, key);
        }
    }
}

} // namespace

void RelationStore::SetExclusive(entt::entity source, StrID relation, entt::entity target, StrID slot) {
    if (source == entt::null || target == entt::null) return;

    const ExclusiveKey key{source, relation, slot};
    if (const auto it = m_exclusive.find(key); it != m_exclusive.end()) {
        const entt::entity old_target = it->second;
        if (old_target == target) return;
        if (auto rev_it = m_exclusive_by_target.find(old_target); rev_it != m_exclusive_by_target.end()) {
            EraseValue(rev_it->second, key);
            if (rev_it->second.empty()) m_exclusive_by_target.erase(rev_it);
        }
        it->second = target;
    } else {
        m_exclusive.emplace(key, target);
        PushUnique(m_exclusive_by_source[source], key);
    }

    PushUnique(m_exclusive_by_target[target], key);
}

bool RelationStore::ClearExclusive(entt::entity source, StrID relation, StrID slot) {
    const ExclusiveKey key{source, relation, slot};
    const auto it = m_exclusive.find(key);
    if (it == m_exclusive.end()) return false;

    const entt::entity old_target = it->second;
    m_exclusive.erase(it);

    if (auto src_it = m_exclusive_by_source.find(source); src_it != m_exclusive_by_source.end()) {
        EraseValue(src_it->second, key);
        if (src_it->second.empty()) m_exclusive_by_source.erase(src_it);
    }
    if (auto tgt_it = m_exclusive_by_target.find(old_target); tgt_it != m_exclusive_by_target.end()) {
        EraseValue(tgt_it->second, key);
        if (tgt_it->second.empty()) m_exclusive_by_target.erase(tgt_it);
    }
    return true;
}

entt::entity RelationStore::GetExclusive(entt::entity source, StrID relation, StrID slot) const noexcept {
    const ExclusiveKey key{source, relation, slot};
    const auto it = m_exclusive.find(key);
    return it != m_exclusive.end() ? it->second : entt::null;
}

std::vector<entt::entity> RelationStore::SourcesForExclusive(entt::entity target, StrID relation) const {
    std::vector<entt::entity> out;
    const auto it = m_exclusive_by_target.find(target);
    if (it == m_exclusive_by_target.end()) return out;
    for (const ExclusiveKey& k : it->second) {
        if (k.relation == relation) {
            out.push_back(k.source);
        }
    }
    return out;
}

void RelationStore::AddMulti(entt::entity source, StrID relation, entt::entity target) {
    if (source == entt::null || target == entt::null) return;
    const MultiKey key{source, relation};
    auto& targets = m_multi[key];
    if (std::ranges::find(targets, target) != targets.end()) return;

    targets.push_back(target);
    PushUnique(m_multi_by_source[source], key);
    PushUnique(m_multi_by_target[target], key);
}

bool RelationStore::RemoveMulti(entt::entity source, StrID relation, entt::entity target) {
    const MultiKey key{source, relation};
    const auto it = m_multi.find(key);
    if (it == m_multi.end()) return false;

    auto& targets = it->second;
    const usize before = targets.size();
    EraseValue(targets, target);
    if (targets.size() == before) return false;

    if (targets.empty()) {
        m_multi.erase(it);
        if (auto src_it = m_multi_by_source.find(source); src_it != m_multi_by_source.end()) {
            EraseValue(src_it->second, key);
            if (src_it->second.empty()) m_multi_by_source.erase(src_it);
        }
    }

    if (auto tgt_it = m_multi_by_target.find(target); tgt_it != m_multi_by_target.end()) {
        EraseValue(tgt_it->second, key);
        if (tgt_it->second.empty()) m_multi_by_target.erase(tgt_it);
    }
    return true;
}

std::vector<entt::entity> RelationStore::GetMulti(entt::entity source, StrID relation) const {
    const MultiKey key{source, relation};
    const auto it = m_multi.find(key);
    return it != m_multi.end() ? it->second : std::vector<entt::entity>{};
}

std::vector<entt::entity> RelationStore::SourcesForMulti(entt::entity target, StrID relation) const {
    std::vector<entt::entity> out;
    const auto it = m_multi_by_target.find(target);
    if (it == m_multi_by_target.end()) return out;
    for (const MultiKey& k : it->second) {
        if (k.relation == relation) {
            out.push_back(k.source);
        }
    }
    return out;
}

void RelationStore::OnEntityDestroyed(entt::entity entity) {
    RemoveOutgoingExclusive(m_exclusive, m_exclusive_by_source, m_exclusive_by_target, entity);
    RemoveIncomingExclusive(m_exclusive, m_exclusive_by_source, m_exclusive_by_target, entity);
    RemoveOutgoingMulti(m_multi, m_multi_by_source, m_multi_by_target, entity);
    RemoveIncomingMulti(m_multi, m_multi_by_source, m_multi_by_target, entity);
}

void RelationStore::clear() {
    m_exclusive.clear();
    m_exclusive_by_source.clear();
    m_exclusive_by_target.clear();
    m_multi.clear();
    m_multi_by_source.clear();
    m_multi_by_target.clear();
}

} // namespace sim
