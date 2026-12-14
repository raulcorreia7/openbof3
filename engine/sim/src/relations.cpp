#include <engine/sim/relations.hpp>

#include <algorithm>

namespace engine::sim {

namespace {

template <class Vec, class T>
void erase_value(Vec& vec, const T& val) {
    vec.erase(std::remove(vec.begin(), vec.end(), val), vec.end());
}

template <class Vec, class T>
void push_unique(Vec& vec, const T& val) {
    if (std::find(vec.begin(), vec.end(), val) == vec.end()) {
        vec.push_back(val);
    }
}

} // namespace

void RelationStore::set_exclusive(entt::entity source, StrId relation, entt::entity target, StrId slot) {
    if (source == entt::null || target == entt::null) return;

    const ExclusiveKey key{source, relation, slot};
    if (const auto it = exclusive_.find(key); it != exclusive_.end()) {
        const entt::entity old_target = it->second;
        if (old_target == target) return;
        if (auto rev_it = exclusive_by_target_.find(old_target); rev_it != exclusive_by_target_.end()) {
            erase_value(rev_it->second, key);
            if (rev_it->second.empty()) exclusive_by_target_.erase(rev_it);
        }
        it->second = target;
    } else {
        exclusive_.emplace(key, target);
        push_unique(exclusive_by_source_[source], key);
    }

    push_unique(exclusive_by_target_[target], key);
}

bool RelationStore::clear_exclusive(entt::entity source, StrId relation, StrId slot) {
    const ExclusiveKey key{source, relation, slot};
    const auto it = exclusive_.find(key);
    if (it == exclusive_.end()) return false;

    const entt::entity old_target = it->second;
    exclusive_.erase(it);

    if (auto src_it = exclusive_by_source_.find(source); src_it != exclusive_by_source_.end()) {
        erase_value(src_it->second, key);
        if (src_it->second.empty()) exclusive_by_source_.erase(src_it);
    }
    if (auto tgt_it = exclusive_by_target_.find(old_target); tgt_it != exclusive_by_target_.end()) {
        erase_value(tgt_it->second, key);
        if (tgt_it->second.empty()) exclusive_by_target_.erase(tgt_it);
    }
    return true;
}

entt::entity RelationStore::get_exclusive(entt::entity source, StrId relation, StrId slot) const noexcept {
    const ExclusiveKey key{source, relation, slot};
    const auto it = exclusive_.find(key);
    return it != exclusive_.end() ? it->second : entt::null;
}

std::vector<entt::entity> RelationStore::sources_for_exclusive(entt::entity target, StrId relation) const {
    std::vector<entt::entity> out;
    const auto it = exclusive_by_target_.find(target);
    if (it == exclusive_by_target_.end()) return out;
    for (const ExclusiveKey& k : it->second) {
        if (k.relation == relation) {
            out.push_back(k.source);
        }
    }
    return out;
}

void RelationStore::add_multi(entt::entity source, StrId relation, entt::entity target) {
    if (source == entt::null || target == entt::null) return;
    const MultiKey key{source, relation};
    auto& targets = multi_[key];
    if (std::find(targets.begin(), targets.end(), target) != targets.end()) return;

    targets.push_back(target);
    push_unique(multi_by_source_[source], key);
    push_unique(multi_by_target_[target], key);
}

bool RelationStore::remove_multi(entt::entity source, StrId relation, entt::entity target) {
    const MultiKey key{source, relation};
    const auto it = multi_.find(key);
    if (it == multi_.end()) return false;

    auto& targets = it->second;
    const usize before = targets.size();
    erase_value(targets, target);
    if (targets.size() == before) return false;

    if (targets.empty()) {
        multi_.erase(it);
        if (auto src_it = multi_by_source_.find(source); src_it != multi_by_source_.end()) {
            erase_value(src_it->second, key);
            if (src_it->second.empty()) multi_by_source_.erase(src_it);
        }
    }

    if (auto tgt_it = multi_by_target_.find(target); tgt_it != multi_by_target_.end()) {
        erase_value(tgt_it->second, key);
        if (tgt_it->second.empty()) multi_by_target_.erase(tgt_it);
    }
    return true;
}

std::vector<entt::entity> RelationStore::get_multi(entt::entity source, StrId relation) const {
    const MultiKey key{source, relation};
    const auto it = multi_.find(key);
    return it != multi_.end() ? it->second : std::vector<entt::entity>{};
}

std::vector<entt::entity> RelationStore::sources_for_multi(entt::entity target, StrId relation) const {
    std::vector<entt::entity> out;
    const auto it = multi_by_target_.find(target);
    if (it == multi_by_target_.end()) return out;
    for (const MultiKey& k : it->second) {
        if (k.relation == relation) {
            out.push_back(k.source);
        }
    }
    return out;
}

void RelationStore::on_entity_destroyed(entt::entity entity) {
    // 1. Remove all outgoing exclusive links.
    if (auto src_it = exclusive_by_source_.find(entity); src_it != exclusive_by_source_.end()) {
        const auto keys = std::move(src_it->second);
        exclusive_by_source_.erase(src_it);
        for (const ExclusiveKey& key : keys) {
            const auto it = exclusive_.find(key);
            if (it == exclusive_.end()) continue;
            const entt::entity tgt = it->second;
            exclusive_.erase(it);
            if (auto tgt_it = exclusive_by_target_.find(tgt); tgt_it != exclusive_by_target_.end()) {
                erase_value(tgt_it->second, key);
                if (tgt_it->second.empty()) exclusive_by_target_.erase(tgt_it);
            }
        }
    }

    // 2. Remove all incoming exclusive links targeting `entity`.
    if (auto tgt_it = exclusive_by_target_.find(entity); tgt_it != exclusive_by_target_.end()) {
        const auto keys = std::move(tgt_it->second);
        exclusive_by_target_.erase(tgt_it);
        for (const ExclusiveKey& key : keys) {
            exclusive_.erase(key);
            if (auto src_it = exclusive_by_source_.find(key.source); src_it != exclusive_by_source_.end()) {
                erase_value(src_it->second, key);
                if (src_it->second.empty()) exclusive_by_source_.erase(src_it);
            }
        }
    }

    // 3. Remove all outgoing multi-target links.
    if (auto src_it = multi_by_source_.find(entity); src_it != multi_by_source_.end()) {
        const auto keys = std::move(src_it->second);
        multi_by_source_.erase(src_it);
        for (const MultiKey& key : keys) {
            const auto it = multi_.find(key);
            if (it == multi_.end()) continue;
            const auto targets = std::move(it->second);
            multi_.erase(it);
            for (const entt::entity tgt : targets) {
                if (auto tgt_it = multi_by_target_.find(tgt); tgt_it != multi_by_target_.end()) {
                    erase_value(tgt_it->second, key);
                    if (tgt_it->second.empty()) multi_by_target_.erase(tgt_it);
                }
            }
        }
    }

    // 4. Remove all incoming multi-target links targeting `entity`.
    if (auto tgt_it = multi_by_target_.find(entity); tgt_it != multi_by_target_.end()) {
        const auto keys = std::move(tgt_it->second);
        multi_by_target_.erase(tgt_it);
        for (const MultiKey& key : keys) {
            const auto it = multi_.find(key);
            if (it == multi_.end()) continue;
            erase_value(it->second, entity);
            if (it->second.empty()) {
                multi_.erase(it);
                if (auto src_it = multi_by_source_.find(key.source); src_it != multi_by_source_.end()) {
                    erase_value(src_it->second, key);
                    if (src_it->second.empty()) multi_by_source_.erase(src_it);
                }
            }
        }
    }
}

void RelationStore::clear() {
    exclusive_.clear();
    exclusive_by_source_.clear();
    exclusive_by_target_.clear();
    multi_.clear();
    multi_by_source_.clear();
    multi_by_target_.clear();
}

} // namespace engine::sim
