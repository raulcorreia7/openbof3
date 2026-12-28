#pragma once

// Internal generational freelist handle table for RHI backend resources.

#include <engine/core/types.hpp>

#include <limits>
#include <utility>
#include <vector>

namespace rhi::internal {

template <class T> class ResourcePool {
public:
    using HandleType = core::Handle<T>;

    ResourcePool() = default;
    ~ResourcePool() noexcept { clear(); }

    ResourcePool(const ResourcePool&) = delete;
    ResourcePool& operator=(const ResourcePool&) = delete;
    ResourcePool(ResourcePool&&) noexcept = default;
    ResourcePool& operator=(ResourcePool&&) noexcept = default;

    template <class... Args> [[nodiscard]] HandleType Create(Args&&... args) {
        core::u32 idx = 0u;
        if (!m_free_list.empty()) {
            idx = m_free_list.back();
            m_free_list.pop_back();
        } else {
            idx = static_cast<core::u32>(m_slots.size());
            m_slots.emplace_back();
        }
        Slot& slot = m_slots[idx];
        slot.value.emplace(std::forward<Args>(args)...);
        ++m_alive_count;
        return HandleType{idx, slot.generation};
    }

    bool destroy(HandleType handle) noexcept {
        Slot* slot = FindSlot(handle);
        if (!slot) return false;
        slot->value.reset();
        slot->generation = NextGeneration(slot->generation);
        m_free_list.push_back(handle.index);
        --m_alive_count;
        return true;
    }

    [[nodiscard]] T* get(HandleType handle) noexcept {
        Slot* slot = FindSlot(handle);
        return slot ? &(*slot->value) : nullptr;
    }

    [[nodiscard]] const T* get(HandleType handle) const noexcept {
        const Slot* slot = FindSlot(handle);
        return slot ? &(*slot->value) : nullptr;
    }

    [[nodiscard]] bool Alive(HandleType handle) const noexcept { return FindSlot(handle) != nullptr; }
    [[nodiscard]] core::usize AliveCount() const noexcept { return m_alive_count; }

    void clear() noexcept {
        m_free_list.clear();
        for (core::u32 i = 0u; i < static_cast<core::u32>(m_slots.size()); ++i) {
            Slot& slot = m_slots[i];
            slot.value.reset();
            slot.generation = NextGeneration(slot.generation);
            m_free_list.push_back(i);
        }
        m_alive_count = 0u;
    }

private:
    struct Slot {
        core::Opt<T> value{};
        core::u32 generation = 1u;
    };

    template <class Self>
    [[nodiscard]] auto FindSlot(this Self& self, HandleType handle) noexcept
        -> std::conditional_t<std::is_const_v<Self>, const Slot*, Slot*> {
        if (!handle.Valid() || handle.index >= self.m_slots.size()) return nullptr;
        auto& slot = self.m_slots[handle.index];
        if (!slot.value.has_value() || slot.generation != handle.generation) return nullptr;
        return &slot;
    }

    [[nodiscard]] static constexpr core::u32 NextGeneration(core::u32 gen) noexcept {
        return gen == std::numeric_limits<core::u32>::max() ? 1u : gen + 1u;
    }

    std::vector<Slot> m_slots;
    std::vector<core::u32> m_free_list;
    core::usize m_alive_count = 0u;
};

} // namespace rhi::internal
