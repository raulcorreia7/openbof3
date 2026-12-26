#pragma once

// Generational entity and dense component store built on core::memory::SlotMap
// and ankerl::unordered_dense, with per-entity ModBag support, typed context singletons,
// lightweight views, and RAII lifecycle signals.

#include <engine/core/memory/mod_bag.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cassert>
#include <deque>
#include <functional>
#include <memory>
#include <tuple>
#include <type_traits>
#include <typeindex>
#include <vector>

namespace sim {

using core::f64;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

struct EntityTag {};
using Entity = core::memory::SlotHandle<EntityTag>;
inline constexpr Entity kNullEntity{};

[[nodiscard]] constexpr u64 EntityToRaw(Entity entity) noexcept {
    return entity.Raw();
}

[[nodiscard]] constexpr Entity EntityFromRaw(u64 raw) noexcept {
    return Entity::FromRaw(raw);
}

template <class... Ex> struct ExcludeTag {};
template <class... Ex> inline constexpr ExcludeTag<Ex...> kExclude{};

} // namespace sim

template <> struct std::hash<sim::Entity> {
    [[nodiscard]] constexpr core::usize operator()(sim::Entity entity) const noexcept {
        return static_cast<core::usize>(ankerl::unordered_dense::hash<sim::u64>{}(entity.Raw()));
    }
};

template <> struct ankerl::unordered_dense::hash<sim::Entity> {
    using is_avalanching = void;
    [[nodiscard]] constexpr core::u64 operator()(sim::Entity entity) const noexcept {
        return ankerl::unordered_dense::hash<core::u64>{}(entity.Raw());
    }
};

namespace sim {

class EntityStore;

class ScopedSignal {
public:
    ScopedSignal() noexcept = default;
    ~ScopedSignal() { Disconnect(); }
    ScopedSignal(const ScopedSignal&) = delete;
    ScopedSignal& operator=(const ScopedSignal&) = delete;

    ScopedSignal(ScopedSignal&& other) noexcept : m_disconnect(std::move(other.m_disconnect)) {
        other.m_disconnect = {};
    }

    ScopedSignal& operator=(ScopedSignal&& other) noexcept {
        if (this != &other) {
            Disconnect();
            m_disconnect = std::move(other.m_disconnect);
            other.m_disconnect = {};
        }
        return *this;
    }

    void Disconnect() noexcept {
        if (m_disconnect) {
            auto fn = std::move(m_disconnect);
            m_disconnect = {};
            fn();
        }
    }

    [[nodiscard]] bool Connected() const noexcept { return static_cast<bool>(m_disconnect); }

private:
    friend class SignalHub;
    explicit ScopedSignal(std::function<void()> disconnect) noexcept : m_disconnect(std::move(disconnect)) {}
    std::function<void()> m_disconnect{};
};

class SignalHub {
public:
    using Callback = std::function<void(EntityStore&, Entity)>;

    SignalHub() : m_state(std::make_shared<State>()) {}
    ~SignalHub() noexcept {
        if (m_state) m_state->alive = false;
    }
    SignalHub(const SignalHub&) = delete;
    SignalHub& operator=(const SignalHub&) = delete;
    SignalHub(SignalHub&&) noexcept = default;
    SignalHub& operator=(SignalHub&&) noexcept = default;

    [[nodiscard]] ScopedSignal Connect(Callback cb) {
        if (!cb || !m_state) return {};
        const u64 id = m_state->next_id++;
        m_state->slots.push_back(Slot{id, std::move(cb)});
        std::weak_ptr<State> weak = m_state;
        return ScopedSignal{[weak, id]() noexcept {
            if (auto locked = weak.lock(); locked && locked->alive) {
                std::erase_if(locked->slots, [id](const Slot& s) noexcept { return s.id == id; });
            }
        }};
    }

    template <auto Fn> [[nodiscard]] ScopedSignal Connect() {
        return Connect([](EntityStore& store, Entity entity) { Fn(store, entity); });
    }

    template <auto Fn, class Obj> [[nodiscard]] ScopedSignal Connect(Obj& obj) {
        return Connect([&obj](EntityStore& store, Entity entity) { std::invoke(Fn, obj, store, entity); });
    }

    void Emit(EntityStore& store, Entity entity) const {
        if (!m_state || m_state->slots.empty()) return;
        if (m_state->slots.size() == 1u) {
            const Callback cb = m_state->slots[0].cb;
            if (cb) cb(store, entity);
            return;
        }
        const auto snapshot = m_state->slots;
        for (const auto& slot : snapshot) {
            if (slot.cb) slot.cb(store, entity);
        }
    }

    void Clear() noexcept {
        if (m_state) m_state->slots.clear();
    }

private:
    struct Slot {
        u64 id = 0u;
        Callback cb{};
    };
    struct State {
        bool alive = true;
        u64 next_id = 1u;
        std::vector<Slot> slots{};
    };

    std::shared_ptr<State> m_state;
};

} // namespace sim

namespace sim::detail {

class IComponentPool {
public:
    virtual ~IComponentPool() = default;
    [[nodiscard]] virtual bool ContainsEntity(Entity entity) const noexcept = 0;
    virtual bool RemoveEntity(EntityStore& store, Entity entity) = 0;
    virtual void ClearPool(EntityStore& store) = 0;
    [[nodiscard]] virtual usize PoolSize() const noexcept = 0;
};

} // namespace sim::detail

namespace sim {

template <class T> class ComponentPool final : public detail::IComponentPool {
public:
    static constexpr bool kIsEmpty = std::is_empty_v<T>;

    [[nodiscard]] bool contains(Entity entity) const noexcept { return m_sparse.contains(entity); }
    [[nodiscard]] bool ContainsEntity(Entity entity) const noexcept override { return contains(entity); }
    [[nodiscard]] usize size() const noexcept { return m_entities.size(); }
    [[nodiscard]] usize PoolSize() const noexcept override { return size(); }
    [[nodiscard]] bool empty() const noexcept { return m_entities.empty(); }

    [[nodiscard]] const std::vector<Entity>& Entities() const noexcept { return m_entities; }

    template <class... Args> decltype(auto) emplace(EntityStore& store, Entity entity, Args&&... args) {
        if (const auto it = m_sparse.find(entity); it != m_sparse.end()) {
            if constexpr (!kIsEmpty) {
                m_values[it->second] = T(std::forward<Args>(args)...);
                m_on_update.Emit(store, entity);
                return m_values[it->second];
            } else {
                m_on_update.Emit(store, entity);
                return;
            }
        }
        const usize dense_idx = m_entities.size();
        m_entities.push_back(entity);
        m_sparse.emplace(entity, dense_idx);
        if constexpr (!kIsEmpty) {
            m_values.emplace_back(std::forward<Args>(args)...);
            m_on_construct.Emit(store, entity);
            return m_values[dense_idx];
        } else {
            m_on_construct.Emit(store, entity);
        }
    }

    [[nodiscard]] T& get(Entity entity) noexcept
        requires(!kIsEmpty)
    {
        const auto it = m_sparse.find(entity);
        assert(it != m_sparse.end());
        return m_values[it->second];
    }

    [[nodiscard]] const T& get(Entity entity) const noexcept
        requires(!kIsEmpty)
    {
        const auto it = m_sparse.find(entity);
        assert(it != m_sparse.end());
        return m_values[it->second];
    }

    [[nodiscard]] T* try_get(Entity entity) noexcept
        requires(!kIsEmpty)
    {
        const auto it = m_sparse.find(entity);
        return it != m_sparse.end() ? &m_values[it->second] : nullptr;
    }

    [[nodiscard]] const T* try_get(Entity entity) const noexcept
        requires(!kIsEmpty)
    {
        const auto it = m_sparse.find(entity);
        return it != m_sparse.end() ? &m_values[it->second] : nullptr;
    }

    bool RemoveEntity(EntityStore& store, Entity entity) override {
        const auto it = m_sparse.find(entity);
        if (it == m_sparse.end()) return false;
        m_on_destroy.Emit(store, entity);
        const auto live_it = m_sparse.find(entity);
        if (live_it == m_sparse.end()) return true;
        const usize idx = live_it->second;
        const usize last = m_entities.size() - 1u;
        if (idx != last) {
            const Entity moved = m_entities[last];
            m_entities[idx] = moved;
            if constexpr (!kIsEmpty) {
                m_values[idx] = std::move(m_values[last]);
            }
            m_sparse[moved] = idx;
        }
        m_entities.pop_back();
        if constexpr (!kIsEmpty) m_values.pop_back();
        m_sparse.erase(entity);
        return true;
    }

    void ClearPool(EntityStore& store) override {
        if (m_entities.empty()) return;
        const auto copy = m_entities;
        for (const Entity entity : copy) {
            m_on_destroy.Emit(store, entity);
        }
        m_entities.clear();
        if constexpr (!kIsEmpty) m_values.clear();
        m_sparse.clear();
    }

    template <class Compare>
    void sort(Compare&& cmp)
        requires(!kIsEmpty)
    {
        const usize n = m_entities.size();
        if (n < 2u) return;
        std::vector<usize> order(n);
        for (usize i = 0u; i < n; ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](usize a, usize b) { return cmp(m_values[a], m_values[b]); });
        std::vector<Entity> sorted_entities;
        std::deque<T> sorted_values;
        sorted_entities.reserve(n);
        for (usize i = 0u; i < n; ++i) {
            const usize src = order[i];
            sorted_entities.push_back(m_entities[src]);
            sorted_values.push_back(std::move(m_values[src]));
            m_sparse[sorted_entities[i]] = i;
        }
        m_entities = std::move(sorted_entities);
        m_values = std::move(sorted_values);
    }

    struct EachRange {
        const ComponentPool* pool = nullptr;

        struct Iterator {
            const ComponentPool* pool = nullptr;
            usize idx = 0u;
            bool operator==(const Iterator& o) const noexcept { return idx == o.idx; }
            Iterator& operator++() noexcept {
                ++idx;
                return *this;
            }
            [[nodiscard]] auto operator*() const noexcept {
                if constexpr (kIsEmpty) {
                    return std::tuple<Entity>{pool->m_entities[idx]};
                } else {
                    return std::tuple<Entity, const T&>{pool->m_entities[idx], pool->m_values[idx]};
                }
            }
        };

        [[nodiscard]] Iterator begin() const noexcept { return Iterator{pool, 0u}; }
        [[nodiscard]] Iterator end() const noexcept { return Iterator{pool, pool->m_entities.size()}; }
    };

    [[nodiscard]] EachRange each() const noexcept { return EachRange{this}; }

    [[nodiscard]] SignalHub& on_construct() noexcept { return m_on_construct; }
    [[nodiscard]] SignalHub& on_update() noexcept { return m_on_update; }
    [[nodiscard]] SignalHub& on_destroy() noexcept { return m_on_destroy; }

private:
    std::vector<Entity> m_entities{};
    std::deque<std::conditional_t<kIsEmpty, u8, T>> m_values{};
    ankerl::unordered_dense::map<Entity, usize> m_sparse{};
    SignalHub m_on_construct{};
    SignalHub m_on_update{};
    SignalHub m_on_destroy{};
};

class ContextStore {
public:
    ContextStore() = default;
    ~ContextStore() = default;
    ContextStore(const ContextStore&) = delete;
    ContextStore& operator=(const ContextStore&) = delete;
    ContextStore(ContextStore&&) noexcept = default;
    ContextStore& operator=(ContextStore&&) noexcept = default;

    template <class T, class... Args> decltype(auto) emplace(Args&&... args) {
        using BaseT = std::remove_reference_t<T>;
        if constexpr (std::is_lvalue_reference_v<T>) {
            auto holder = std::make_unique<RefHolder<BaseT>>(std::forward<Args>(args)...);
            BaseT& ref = *holder->ptr;
            m_items.insert_or_assign(std::type_index(typeid(BaseT)), std::move(holder));
            return ref;
        } else {
            auto holder = std::make_unique<Holder<BaseT>>(std::forward<Args>(args)...);
            BaseT& ref = holder->value;
            m_items.insert_or_assign(std::type_index(typeid(BaseT)), std::move(holder));
            return ref;
        }
    }

    template <class T> T& insert_or_assign(T value) { return emplace<T>(std::move(value)); }

    template <class T> [[nodiscard]] T* find() noexcept {
        const auto it = m_items.find(std::type_index(typeid(T)));
        if (it == m_items.end()) return nullptr;
        return static_cast<T*>(it->second->Ptr());
    }

    template <class T> [[nodiscard]] const T* find() const noexcept {
        const auto it = m_items.find(std::type_index(typeid(T)));
        if (it == m_items.end()) return nullptr;
        return static_cast<const T*>(it->second->ConstPtr());
    }

    template <class T> [[nodiscard]] T& get() noexcept {
        T* ptr = find<T>();
        assert(ptr != nullptr);
        return *ptr;
    }

    template <class T> [[nodiscard]] const T& get() const noexcept {
        const T* ptr = find<T>();
        assert(ptr != nullptr);
        return *ptr;
    }

    template <class T> [[nodiscard]] bool contains() const noexcept {
        return m_items.contains(std::type_index(typeid(T)));
    }

    template <class T> bool erase() noexcept { return m_items.erase(std::type_index(typeid(T))) > 0u; }

    void clear() noexcept { m_items.clear(); }

private:
    struct IHolder {
        virtual ~IHolder() = default;
        [[nodiscard]] virtual void* Ptr() noexcept = 0;
        [[nodiscard]] virtual const void* ConstPtr() const noexcept = 0;
    };
    template <class T> struct Holder final : IHolder {
        template <class... Args> explicit Holder(Args&&... args) : value(std::forward<Args>(args)...) {}
        [[nodiscard]] void* Ptr() noexcept override { return &value; }
        [[nodiscard]] const void* ConstPtr() const noexcept override { return &value; }
        T value;
    };
    template <class T> struct RefHolder final : IHolder {
        explicit RefHolder(T& ref) noexcept : ptr(&ref) {}
        [[nodiscard]] void* Ptr() noexcept override { return ptr; }
        [[nodiscard]] const void* ConstPtr() const noexcept override { return ptr; }
        T* ptr = nullptr;
    };

    ankerl::unordered_dense::map<std::type_index, std::unique_ptr<IHolder>> m_items{};
};

template <class StoreT, class IncludeTuple, class ExcludeTuple> class EntityView;

template <class StoreT, class... Ts, class... Ex> class EntityView<StoreT, std::tuple<Ts...>, std::tuple<Ex...>> {
public:
    using BaseTypes = std::tuple<std::remove_const_t<Ts>...>;

    template <class T>
    using PoolPtr =
        std::conditional_t<std::is_const_v<StoreT> || std::is_const_v<T>, const ComponentPool<std::remove_const_t<T>>*,
                           ComponentPool<std::remove_const_t<T>>*>;

    explicit EntityView(StoreT& store) noexcept
        : m_pools(store.template FindPoolPtr<std::remove_const_t<Ts>>()...),
          m_excluded(store.template FindPoolPtr<std::remove_const_t<Ex>>()...) {
        SelectSmallestDriver();
    }

    template <class T> void use() noexcept {
        using RawT = std::remove_const_t<T>;
        const auto* pool = GetPoolByRaw<RawT>();
        m_driver = pool != nullptr ? &pool->Entities() : nullptr;
    }

    [[nodiscard]] bool Matches(Entity entity) const noexcept {
        const bool has_all = (PoolContains<Ts>(entity) && ...);
        if (!has_all) return false;
        if constexpr (sizeof...(Ex) > 0u) {
            if ((ExcludedContains<Ex>(entity) || ...)) return false;
        }
        return true;
    }

    struct Iterator {
        const EntityView* view = nullptr;
        usize idx = 0u;

        void SkipInvalid() noexcept {
            if (view == nullptr || view->m_driver == nullptr) return;
            const auto& ents = *view->m_driver;
            while (idx < ents.size() && !view->Matches(ents[idx])) ++idx;
        }

        bool operator==(const Iterator& o) const noexcept { return idx == o.idx; }
        Iterator& operator++() noexcept {
            ++idx;
            SkipInvalid();
            return *this;
        }
        [[nodiscard]] Entity operator*() const noexcept { return (*view->m_driver)[idx]; }
    };

    [[nodiscard]] Iterator begin() const noexcept {
        if (m_driver == nullptr) return Iterator{this, 0u};
        Iterator it{this, 0u};
        it.SkipInvalid();
        return it;
    }

    [[nodiscard]] Iterator end() const noexcept { return Iterator{this, m_driver != nullptr ? m_driver->size() : 0u}; }

    [[nodiscard]] bool empty() const noexcept { return begin() == end(); }

    [[nodiscard]] usize size() const noexcept {
        if (m_driver == nullptr) return 0u;
        if constexpr (sizeof...(Ts) == 1u && sizeof...(Ex) == 0u) return m_driver->size();
        usize count = 0u;
        for (const Entity entity : *m_driver) {
            if (Matches(entity)) ++count;
        }
        return count;
    }

    template <class T> [[nodiscard]] decltype(auto) get(Entity entity) const noexcept {
        auto* pool = GetPoolByRaw<std::remove_const_t<T>>();
        assert(pool != nullptr);
        return pool->get(entity);
    }

    struct EachRange {
        const EntityView* view = nullptr;

        struct EachIter {
            Iterator it{};
            bool operator==(const EachIter& o) const noexcept { return it == o.it; }
            EachIter& operator++() noexcept {
                ++it;
                return *this;
            }
            [[nodiscard]] auto operator*() const noexcept {
                const Entity e = *it;
                return std::tuple<Entity, Ts&...>{e, it.view->template get<Ts>(e)...};
            }
        };

        [[nodiscard]] EachIter begin() const noexcept { return EachIter{view->begin()}; }
        [[nodiscard]] EachIter end() const noexcept { return EachIter{view->end()}; }
    };

    [[nodiscard]] EachRange each() const noexcept { return EachRange{this}; }

    template <class Fn> void each(Fn&& fn) const {
        for (const Entity e : *this) {
            if constexpr (std::is_invocable_v<Fn, Entity, Ts&...>) {
                fn(e, get<Ts>(e)...);
            } else {
                fn(get<Ts>(e)...);
            }
        }
    }

private:
    template <class RawT, usize I = 0u> static consteval usize PoolIndex() noexcept {
        static_assert(I < sizeof...(Ts), "Component type not present in EntityView");
        if constexpr (std::is_same_v<RawT, std::remove_const_t<std::tuple_element_t<I, std::tuple<Ts...>>>>) {
            return I;
        } else {
            return PoolIndex<RawT, I + 1u>();
        }
    }

    template <class RawT> [[nodiscard]] auto GetPoolByRaw() const noexcept {
        return std::get<PoolIndex<RawT>()>(m_pools);
    }

    template <class T> [[nodiscard]] bool PoolContains(Entity entity) const noexcept {
        const auto* pool = GetPoolByRaw<std::remove_const_t<T>>();
        return pool != nullptr && pool->contains(entity);
    }

    template <class E> [[nodiscard]] bool ExcludedContains(Entity entity) const noexcept {
        const auto* pool = std::get<const ComponentPool<std::remove_const_t<E>>*>(m_excluded);
        return pool != nullptr && pool->contains(entity);
    }

    void SelectSmallestDriver() noexcept {
        m_driver = nullptr;
        usize best = std::numeric_limits<usize>::max();
        bool any_missing = false;
        std::apply(
            [&](auto*... pools) {
                (([&](auto* pool) {
                     if (pool == nullptr) {
                         any_missing = true;
                         return;
                     }
                     if (pool->size() < best) {
                         best = pool->size();
                         m_driver = &pool->Entities();
                     }
                 }(pools)),
                 ...);
            },
            m_pools);
        if (any_missing) m_driver = nullptr;
    }

    std::tuple<PoolPtr<Ts>...> m_pools{};
    std::tuple<const ComponentPool<std::remove_const_t<Ex>>*...> m_excluded{};
    const std::vector<Entity>* m_driver = nullptr;
};

class EntityStore {
public:
    EntityStore() = default;
    ~EntityStore() = default;
    EntityStore(const EntityStore&) = delete;
    EntityStore& operator=(const EntityStore&) = delete;
    EntityStore(EntityStore&&) noexcept = default;
    EntityStore& operator=(EntityStore&&) noexcept = default;

    [[nodiscard]] Entity create() { return m_entities.Emplace(u8{1u}); }

    // Restores or allocates a specific entity handle (used by snapshots and transactional reload).
    [[nodiscard]] Entity create(Entity hint) {
        if (!hint.Valid()) return create();
        if (valid(hint)) return hint;
        // Allocate via SlotMap if index is next free, otherwise record in live set.
        if (m_entities.Contains(hint)) return hint;
        m_restored.insert(hint);
        return hint;
    }

    [[nodiscard]] bool valid(Entity entity) const noexcept {
        return entity.Valid() && (m_entities.Contains(entity) || m_restored.contains(entity));
    }

    void destroy(Entity entity) {
        if (!valid(entity)) return;
        for (auto& [_, pool] : m_pools) {
            (void)pool->RemoveEntity(*this, entity);
        }
        m_mod_bags.erase(entity);
        m_on_destroy_entity.Emit(*this, entity);
        if (!m_entities.Erase(entity)) {
            m_restored.erase(entity);
        }
    }

    template <class It> void destroy(It first, It last) {
        for (; first != last; ++first) destroy(*first);
    }

    [[nodiscard]] bool orphan(Entity entity) const noexcept {
        if (!valid(entity)) return false;
        for (const auto& [_, pool] : m_pools) {
            if (pool->ContainsEntity(entity)) return false;
        }
        return !m_mod_bags.contains(entity);
    }

    [[nodiscard]] usize EntityCount() const noexcept { return m_entities.Size() + m_restored.size(); }

    [[nodiscard]] std::vector<Entity> Entities() const {
        std::vector<Entity> out;
        out.reserve(EntityCount());
        for (usize i = 0u; i < m_entities.Size(); ++i) {
            out.push_back(m_entities.HandleAtDense(i));
        }
        for (const Entity entity : m_restored) {
            out.push_back(entity);
        }
        return out;
    }

    [[nodiscard]] EntityStore CloneEntitiesOnly() const {
        EntityStore copy;
        copy.m_entities = m_entities;
        copy.m_restored = m_restored;
        return copy;
    }

    void clear() {
        for (auto& [_, pool] : m_pools) {
            pool->ClearPool(*this);
        }
        m_mod_bags.clear();
        m_entities.Clear();
        m_restored.clear();
    }

    template <class T> void clear() {
        if (auto* pool = FindPoolPtr<T>()) pool->ClearPool(*this);
    }

    template <class T> [[nodiscard]] ComponentPool<T>& storage() { return EnsurePool<T>(); }
    template <class T> [[nodiscard]] const ComponentPool<T>* storage() const noexcept { return FindPoolPtr<T>(); }

    template <class T, class... Args> decltype(auto) emplace(Entity entity, Args&&... args) {
        assert(valid(entity));
        return EnsurePool<T>().emplace(*this, entity, std::forward<Args>(args)...);
    }

    template <class T, class... Args> decltype(auto) emplace_or_replace(Entity entity, Args&&... args) {
        return emplace<T>(entity, std::forward<Args>(args)...);
    }

    template <class T, class... Args> T& get_or_emplace(Entity entity, Args&&... args) {
        assert(valid(entity));
        auto& pool = EnsurePool<T>();
        if (T* existing = pool.try_get(entity)) return *existing;
        return pool.emplace(*this, entity, std::forward<Args>(args)...);
    }

    template <class T> [[nodiscard]] T& get(Entity entity) noexcept {
        auto* pool = FindPoolPtr<T>();
        assert(pool != nullptr);
        return pool->get(entity);
    }

    template <class T> [[nodiscard]] const T& get(Entity entity) const noexcept {
        const auto* pool = FindPoolPtr<T>();
        assert(pool != nullptr);
        return pool->get(entity);
    }

    template <class T> [[nodiscard]] T* try_get(Entity entity) noexcept {
        auto* pool = FindPoolPtr<T>();
        return pool != nullptr ? pool->try_get(entity) : nullptr;
    }

    template <class T> [[nodiscard]] const T* try_get(Entity entity) const noexcept {
        const auto* pool = FindPoolPtr<T>();
        return pool != nullptr ? pool->try_get(entity) : nullptr;
    }

    template <class... Ts> [[nodiscard]] bool all_of(Entity entity) const noexcept {
        return ((FindPoolPtr<std::remove_const_t<Ts>>() != nullptr &&
                 FindPoolPtr<std::remove_const_t<Ts>>()->contains(entity)) &&
                ...);
    }

    template <class... Ts> [[nodiscard]] bool any_of(Entity entity) const noexcept {
        return ((FindPoolPtr<std::remove_const_t<Ts>>() != nullptr &&
                 FindPoolPtr<std::remove_const_t<Ts>>()->contains(entity)) ||
                ...);
    }

    template <class T> usize remove(Entity entity) {
        auto* pool = FindPoolPtr<T>();
        return (pool != nullptr && pool->RemoveEntity(*this, entity)) ? 1u : 0u;
    }

    template <class T, class Fn> T& patch(Entity entity, Fn&& fn) {
        auto& pool = EnsurePool<T>();
        T& val = pool.get(entity);
        fn(val);
        pool.on_update().Emit(*this, entity);
        return val;
    }

    template <class T, class Compare> void sort(Compare&& cmp) {
        if (auto* pool = FindPoolPtr<T>()) pool->sort(std::forward<Compare>(cmp));
    }

    template <class... Ts, class... Ex>
    [[nodiscard]] EntityView<EntityStore, std::tuple<Ts...>, std::tuple<Ex...>> view(ExcludeTag<Ex...> = {}) noexcept {
        return EntityView<EntityStore, std::tuple<Ts...>, std::tuple<Ex...>>{*this};
    }

    template <class... Ts, class... Ex>
    [[nodiscard]] EntityView<const EntityStore, std::tuple<const std::remove_const_t<Ts>...>, std::tuple<Ex...>>
    view(ExcludeTag<Ex...> = {}) const noexcept {
        return EntityView<const EntityStore, std::tuple<const std::remove_const_t<Ts>...>, std::tuple<Ex...>>{*this};
    }

    template <class T> [[nodiscard]] SignalHub& on_construct() { return EnsurePool<T>().on_construct(); }
    template <class T> [[nodiscard]] SignalHub& on_update() { return EnsurePool<T>().on_update(); }
    template <class T> [[nodiscard]] SignalHub& on_destroy() { return EnsurePool<T>().on_destroy(); }
    [[nodiscard]] SignalHub& on_destroy_entity() noexcept { return m_on_destroy_entity; }

    [[nodiscard]] ContextStore& ctx() noexcept { return m_ctx; }
    [[nodiscard]] const ContextStore& ctx() const noexcept { return m_ctx; }

    [[nodiscard]] core::memory::ModBag& ModBagFor(Entity entity) {
        assert(valid(entity));
        return m_mod_bags[entity];
    }

    [[nodiscard]] const core::memory::ModBag* TryModBag(Entity entity) const noexcept {
        const auto it = m_mod_bags.find(entity);
        return it != m_mod_bags.end() ? &it->second : nullptr;
    }

    template <class T> [[nodiscard]] ComponentPool<T>* FindPoolPtr() noexcept {
        const auto it = m_pools.find(std::type_index(typeid(T)));
        return it != m_pools.end() ? static_cast<ComponentPool<T>*>(it->second.get()) : nullptr;
    }

    template <class T> [[nodiscard]] const ComponentPool<T>* FindPoolPtr() const noexcept {
        const auto it = m_pools.find(std::type_index(typeid(T)));
        return it != m_pools.end() ? static_cast<const ComponentPool<T>*>(it->second.get()) : nullptr;
    }

private:
    template <class T> [[nodiscard]] ComponentPool<T>& EnsurePool() {
        const auto key = std::type_index(typeid(T));
        if (const auto it = m_pools.find(key); it != m_pools.end()) {
            return *static_cast<ComponentPool<T>*>(it->second.get());
        }
        auto created = std::make_unique<ComponentPool<T>>();
        auto& ref = *created;
        m_pools.emplace(key, std::move(created));
        return ref;
    }

    core::memory::SlotMap<u8, EntityTag> m_entities{};
    ankerl::unordered_dense::set<Entity> m_restored{};
    ankerl::unordered_dense::map<std::type_index, std::unique_ptr<detail::IComponentPool>> m_pools{};
    ankerl::unordered_dense::map<Entity, core::memory::ModBag> m_mod_bags{};
    ContextStore m_ctx{};
    SignalHub m_on_destroy_entity{};
};

} // namespace sim
