#pragma once

// Public opaque Session facade for the BOF3 game module (<= 6 includes, zero transitive bloat).
// All scene variants, render scratch buffers, SPUSynth, AreaCache, PartyRoster, and SimRuntime live inside
// Session::Impl in TU-private .cpp files (constructed once at load; 0 steady-state allocs).

#include <engine/core/memory/heap_box.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <sdk/contract.hpp>
#include <vector>

namespace bof3 {

class Session {
public:
    Session();
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    Session(Session&&) noexcept;
    Session& operator=(Session&&) noexcept;

    bool Load(const sdk::HostServiceTable* services, bool is_reload);
    void Quiesce(const sdk::HostServiceTable* services, bool is_reload) noexcept;
    void Unload(const sdk::HostServiceTable* services, bool is_reload) noexcept;
    void Tick(const sdk::HostServiceTable* services, ::core::f64 engine_dt);
    void RenderExtract(const sdk::HostServiceTable* services, ::core::f64 alpha) const;

    [[nodiscard]] ::core::usize Serialize(std::vector<::core::byte>& out_bytes) const;
    [[nodiscard]] bool Deserialize(::core::ByteSpan bytes);

    bool ReloadMods(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths, ::core::usize mod_count);
    [[nodiscard]] bool QueryDomainJSON(::core::StrView domain_name, char* out_json, ::core::usize capacity,
                                       ::core::usize* out_size) const;
    bool ExecDevCommand(::core::StrView command_line, char* out_reply, ::core::usize capacity, ::core::usize* out_size);

    [[nodiscard]] const char* ActiveModeName() const noexcept;
    [[nodiscard]] ::core::u64 TickCount() const noexcept;
    [[nodiscard]] ::core::u64 ReloadCount() const noexcept;

private:
    struct Impl;
    ::core::memory::HeapBox<Impl> m_impl;
};

} // namespace bof3
