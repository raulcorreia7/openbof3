#include "scene_stack.hpp"

#include <utility>

namespace bof3::scene {

isize SceneFactory::FindIndex(StrView scene_id) const noexcept {
    for (usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i].scene_id == scene_id) return static_cast<isize>(i);
    }
    return -1;
}

bool SceneFactory::Register(StrView scene_id, PackId owner, u64 generation, SceneCreatorFn creator) {
    if (scene_id.empty() || !creator) return false;
    if (FindIndex(scene_id) >= 0) return false;
    m_entries.push_back(Entry{
        .scene_id = Str{scene_id},
        .owner = owner,
        .generation = generation,
        .creator = std::move(creator),
    });
    return true;
}

bool SceneFactory::Upsert(StrView scene_id, PackId owner, u64 generation, SceneCreatorFn creator) {
    if (scene_id.empty() || !creator) return false;
    const isize idx = FindIndex(scene_id);
    if (idx >= 0) {
        auto& entry = m_entries[static_cast<usize>(idx)];
        entry.owner = owner;
        entry.generation = generation;
        entry.creator = std::move(creator);
        return false;
    }
    m_entries.push_back(Entry{
        .scene_id = Str{scene_id},
        .owner = owner,
        .generation = generation,
        .creator = std::move(creator),
    });
    return true;
}

bool SceneFactory::Unregister(StrView scene_id) {
    const isize idx = FindIndex(scene_id);
    if (idx < 0) return false;
    m_entries.erase(m_entries.begin() + idx);
    return true;
}

usize SceneFactory::RemoveByOwner(PackId owner, u64 generation) {
    usize removed = 0u;
    usize write_idx = 0u;
    for (usize read_idx = 0u; read_idx < m_entries.size(); ++read_idx) {
        if (m_entries[read_idx].owner == owner && m_entries[read_idx].generation == generation) {
            ++removed;
            continue;
        }
        if (write_idx != read_idx) {
            m_entries[write_idx] = std::move(m_entries[read_idx]);
        }
        ++write_idx;
    }
    m_entries.resize(write_idx);
    return removed;
}

std::unique_ptr<IScene> SceneFactory::Create(StrView scene_id) const {
    const isize idx = FindIndex(scene_id);
    if (idx < 0) return nullptr;
    return m_entries[static_cast<usize>(idx)].creator();
}

bool SceneFactory::Contains(StrView scene_id) const noexcept {
    return FindIndex(scene_id) >= 0;
}

bool SceneStack::Push(SceneHost& host, std::unique_ptr<IScene> scene) {
    if (!scene) return false;
    if (!m_frames.empty()) {
        m_frames.back()->OnSuspend(host);
    }
    ++m_epoch;
    m_frames.push_back(std::move(scene));
    m_frames.back()->OnEnter(host);
    return true;
}

bool SceneStack::Pop(SceneHost& host) {
    if (m_frames.empty()) return false;
    ++m_epoch;
    std::unique_ptr<IScene> exiting = std::move(m_frames.back());
    m_frames.pop_back();
    exiting->OnExit(host);
    exiting.reset();
    if (!m_frames.empty()) {
        m_frames.back()->OnResume(host);
    }
    return true;
}

bool SceneStack::ReplaceTop(SceneHost& host, std::unique_ptr<IScene> scene) {
    if (!scene) return false;
    ++m_epoch;
    if (!m_frames.empty()) {
        std::unique_ptr<IScene> exiting = std::move(m_frames.back());
        m_frames.pop_back();
        exiting->OnExit(host);
    }
    m_frames.push_back(std::move(scene));
    m_frames.back()->OnEnter(host);
    return true;
}

bool SceneStack::ReplaceAll(SceneHost& host, std::unique_ptr<IScene> scene) {
    if (!scene) return false;
    Clear(host);
    ++m_epoch;
    m_frames.push_back(std::move(scene));
    m_frames.back()->OnEnter(host);
    return true;
}

void SceneStack::Clear(SceneHost& host) {
    ++m_epoch;
    while (!m_frames.empty()) {
        std::unique_ptr<IScene> exiting = std::move(m_frames.back());
        m_frames.pop_back();
        exiting->OnExit(host);
    }
}

void SceneStack::Tick(SceneHost& host, const SceneTickInput& input) {
    if (m_frames.empty()) return;
    const u64 start_epoch = m_epoch;
    for (usize i = m_frames.size(); i > 0u; --i) {
        IScene* frame = m_frames[i - 1u].get();
        const bool blocks = frame->BlocksLowerInput();
        frame->Tick(host, input);
        if (m_epoch != start_epoch || blocks) {
            return;
        }
    }
}

void SceneStack::Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 alpha) const {
    if (m_frames.empty()) return;
    usize lowest_visible = m_frames.size() - 1u;
    while (lowest_visible > 0u && m_frames[lowest_visible]->RendersLowerScene()) {
        --lowest_visible;
    }
    for (usize i = lowest_visible; i < m_frames.size(); ++i) {
        m_frames[i]->Render(host, services, alpha);
    }
}

} // namespace bof3::scene
