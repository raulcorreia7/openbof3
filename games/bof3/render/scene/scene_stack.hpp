#pragma once

// Open IScene contract, mod-extensible SceneFactory with (PackId, generation) ownership,
// and SmallVector-backed SceneStack supporting push/pop scene suspension and lower-scene rendering.

#include <engine/core/memory/small_vector.hpp>

#include "scene_types.hpp"

#include <functional>
#include <memory>
#include <sdk/contract.hpp>
#include <vector>

namespace bof3::scene {

class SceneHost;

class IScene {
public:
    virtual ~IScene() = default;

    [[nodiscard]] virtual StrView SceneId() const noexcept = 0;
    [[nodiscard]] virtual const char* ModeName(const SceneHost& host) const noexcept {
        (void)host;
        return SceneId().data();
    }

    virtual void OnEnter(SceneHost& host) = 0;
    virtual void OnExit(SceneHost& host) = 0;
    virtual void OnSuspend(SceneHost& host) = 0;
    virtual void OnResume(SceneHost& host) = 0;
    virtual void Tick(SceneHost& host, const SceneTickInput& input) = 0;
    virtual void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 alpha) const = 0;

    [[nodiscard]] virtual bool SerializeFrame(const SceneHost& host, std::vector<byte>& out_payload) const = 0;
    [[nodiscard]] virtual bool DeserializeFrame(SceneHost& host, ByteSpan payload) = 0;

    [[nodiscard]] virtual bool BlocksLowerInput() const noexcept { return true; }
    [[nodiscard]] virtual bool RendersLowerScene() const noexcept { return false; }
    [[nodiscard]] virtual Opt<SceneKind> BuiltinKind() const noexcept { return std::nullopt; }
};

using SceneCreatorFn = std::function<std::unique_ptr<IScene>()>;

class SceneFactory {
public:
    struct Entry {
        Str scene_id{};
        PackId owner{};
        u64 generation = 0u;
        SceneCreatorFn creator{};
    };

    bool Register(StrView scene_id, PackId owner, u64 generation, SceneCreatorFn creator);
    bool Upsert(StrView scene_id, PackId owner, u64 generation, SceneCreatorFn creator);
    bool Unregister(StrView scene_id);
    usize RemoveByOwner(PackId owner, u64 generation);

    [[nodiscard]] std::unique_ptr<IScene> Create(StrView scene_id) const;
    [[nodiscard]] bool Contains(StrView scene_id) const noexcept;
    [[nodiscard]] usize Count() const noexcept { return m_entries.size(); }
    void Clear() noexcept { m_entries.clear(); }

private:
    [[nodiscard]] isize FindIndex(StrView scene_id) const noexcept;

    std::vector<Entry> m_entries{};
};

class SceneStack {
public:
    static constexpr usize kInlineCapacity = 8u;

    bool Push(SceneHost& host, std::unique_ptr<IScene> scene);
    bool Pop(SceneHost& host);
    bool ReplaceTop(SceneHost& host, std::unique_ptr<IScene> scene);
    bool ReplaceAll(SceneHost& host, std::unique_ptr<IScene> scene);
    void Clear(SceneHost& host);

    void Tick(SceneHost& host, const SceneTickInput& input);
    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 alpha) const;

    [[nodiscard]] IScene* Top() noexcept { return m_frames.empty() ? nullptr : m_frames.back().get(); }
    [[nodiscard]] const IScene* Top() const noexcept { return m_frames.empty() ? nullptr : m_frames.back().get(); }
    [[nodiscard]] IScene* At(usize index) noexcept { return index < m_frames.size() ? m_frames[index].get() : nullptr; }
    [[nodiscard]] const IScene* At(usize index) const noexcept {
        return index < m_frames.size() ? m_frames[index].get() : nullptr;
    }
    [[nodiscard]] usize Depth() const noexcept { return m_frames.size(); }
    [[nodiscard]] bool Empty() const noexcept { return m_frames.empty(); }
    [[nodiscard]] u64 Epoch() const noexcept { return m_epoch; }

private:
    ::core::SmallVector<std::unique_ptr<IScene>, kInlineCapacity> m_frames{};
    u64 m_epoch = 0u;
};

} // namespace bof3::scene
