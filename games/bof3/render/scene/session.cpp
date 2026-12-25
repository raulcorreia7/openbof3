#include <bof3/render/scene/session.hpp>
#include <engine/core/memory/arena.hpp>

#include "scene_host.hpp"

#include <memory>
#include <new>

namespace bof3 {

struct Session::Impl {
    scene::ShellHost host{};
};

void Session::ImplDeleter::operator()(Impl* ptr) const noexcept {
    if (ptr == nullptr) return;
    std::destroy_at(ptr);
    ::core::HeapFree(ptr);
}

Session::Session() {
    void* raw = ::core::HeapAlloc(sizeof(Impl), alignof(Impl));
    if (raw == nullptr) throw std::bad_alloc{};
    try {
        m_impl.reset(std::construct_at(static_cast<Impl*>(raw)));
    } catch (...) {
        ::core::HeapFree(raw);
        throw;
    }
}
Session::~Session() = default;
Session::Session(Session&&) noexcept = default;
Session& Session::operator=(Session&&) noexcept = default;

bool Session::Load(const openbof::HostServiceTable* services, bool is_reload) {
    return m_impl->host.Load(services, is_reload);
}

void Session::Quiesce(const openbof::HostServiceTable* services, bool is_reload) noexcept {
    m_impl->host.Quiesce(services, is_reload);
}

void Session::Unload(const openbof::HostServiceTable* services, bool is_reload) noexcept {
    m_impl->host.Unload(services, is_reload);
}

void Session::Tick(const openbof::HostServiceTable* services, ::core::f64 engine_dt) {
    m_impl->host.Tick(services, engine_dt);
}

void Session::RenderExtract(const openbof::HostServiceTable* services, ::core::f64 alpha) const {
    m_impl->host.RenderExtract(services, alpha);
}

::core::usize Session::Serialize(std::vector<::core::byte>& out_bytes) const {
    return m_impl->host.Serialize(out_bytes);
}

bool Session::Deserialize(::core::ByteSpan bytes) {
    return m_impl->host.Deserialize(bytes);
}

bool Session::ReloadMods(const openbof::HostServiceTable* services, const openbof::StrView* mod_paths,
                         ::core::usize mod_count) {
    return m_impl->host.ReloadMods(services, mod_paths, mod_count);
}

bool Session::QueryDomainJSON(::core::StrView domain_name, char* out_json, ::core::usize capacity,
                              ::core::usize* out_size) const {
    return m_impl->host.QueryDomainJson(domain_name, out_json, capacity, out_size);
}

bool Session::ExecDevCommand(::core::StrView command_line, char* out_reply, ::core::usize capacity,
                             ::core::usize* out_size) {
    return m_impl->host.ExecDevCommand(command_line, out_reply, capacity, out_size);
}

const char* Session::ActiveModeName() const noexcept {
    return m_impl->host.ActiveModeName();
}

::core::u64 Session::TickCount() const noexcept {
    return m_impl->host.TickCount();
}

::core::u64 Session::ReloadCount() const noexcept {
    return m_impl->host.ReloadCount();
}

} // namespace bof3
