#pragma once

// Public opaque Session facade for the BOF3 game module (<= 6 includes, zero transitive bloat).
// All scene variants, render scratch buffers, SPUSynth, AreaCache, and EnTT registry live inside
// Session::Impl in TU-private .cpp files (constructed once at load; 0 steady-state allocs).

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <openbof/contract.hpp>

#include <memory>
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

    bool Load(const openbof::HostServiceTable* services, bool is_reload);
    void Quiesce(const openbof::HostServiceTable* services, bool is_reload) noexcept;
    void Unload(const openbof::HostServiceTable* services, bool is_reload) noexcept;
    void Tick(const openbof::HostServiceTable* services, ::core::f64 engine_dt);
    void RenderExtract(const openbof::HostServiceTable* services, ::core::f64 alpha) const;

    [[nodiscard]] ::core::usize Serialize(std::vector<::core::byte>& out_bytes) const;
    [[nodiscard]] bool Deserialize(::core::ByteSpan bytes);

    bool ReloadMods(const openbof::HostServiceTable* services, const openbof::StrView* mod_paths,
                    ::core::usize mod_count);
    [[nodiscard]] bool QueryDomainJSON(::core::StrView domain_name, char* out_json, ::core::usize capacity,
                                       ::core::usize* out_size) const;
    bool ExecDevCommand(::core::StrView command_line, char* out_reply, ::core::usize capacity, ::core::usize* out_size);

    [[nodiscard]] const char* ActiveModeName() const noexcept;
    [[nodiscard]] ::core::u64 TickCount() const noexcept;
    [[nodiscard]] ::core::u64 ReloadCount() const noexcept;

private:
    struct Impl;
    struct ImplDeleter {
        void operator()(Impl* ptr) const noexcept;
    };
    std::unique_ptr<Impl, ImplDeleter> m_impl;
};

} // namespace bof3
