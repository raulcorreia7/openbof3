#pragma once

#include <concepts>
#include <type_traits>
#include <utility>

namespace core::raii {

template <class R, class D> class [[nodiscard]] UniqueResource {
public:
    UniqueResource() noexcept(std::is_nothrow_default_constructible_v<R> && std::is_nothrow_default_constructible_v<D>)
        requires(std::default_initializable<R> && std::default_initializable<D>)
    = default;

    template <class RR, class DD>
    UniqueResource(RR&& resource, DD&& deleter, bool execute = true) noexcept(std::is_nothrow_constructible_v<R, RR> &&
                                                                              std::is_nothrow_constructible_v<D, DD>)
        : m_resource(std::forward<RR>(resource)), m_deleter(std::forward<DD>(deleter)), m_execute(execute) {}

    UniqueResource(UniqueResource&& other) noexcept(std::is_nothrow_move_constructible_v<R> &&
                                                    std::is_nothrow_move_constructible_v<D>)
        : m_resource(std::move(other.m_resource)), m_deleter(std::move(other.m_deleter)),
          m_execute(std::exchange(other.m_execute, false)) {}

    UniqueResource& operator=(UniqueResource&& other) noexcept(std::is_nothrow_move_assignable_v<R> &&
                                                               std::is_nothrow_move_assignable_v<D>) {
        if (this != &other) {
            Reset();
            m_resource = std::move(other.m_resource);
            m_deleter = std::move(other.m_deleter);
            m_execute = std::exchange(other.m_execute, false);
        }
        return *this;
    }

    UniqueResource(const UniqueResource&) = delete;
    UniqueResource& operator=(const UniqueResource&) = delete;

    ~UniqueResource() noexcept { Reset(); }

    void Reset() noexcept {
        if (m_execute) {
            m_execute = false;
            m_deleter(m_resource);
        }
    }

    template <class RR> void Reset(RR&& resource) {
        Reset();
        m_resource = std::forward<RR>(resource);
        m_execute = true;
    }

    [[nodiscard]] R Release() noexcept(std::is_nothrow_move_constructible_v<R>) {
        m_execute = false;
        return std::move(m_resource);
    }

    [[nodiscard]] const R& Get() const noexcept { return m_resource; }
    [[nodiscard]] const D& Deleter() const noexcept { return m_deleter; }
    [[nodiscard]] bool Active() const noexcept { return m_execute; }
    explicit operator bool() const noexcept { return m_execute; }

    auto operator->() const noexcept
        requires std::is_pointer_v<R>
    {
        return m_resource;
    }

    decltype(auto) operator*() const noexcept
        requires(std::is_pointer_v<R> && !std::is_void_v<std::remove_pointer_t<R>>)
    {
        return *m_resource;
    }

private:
    R m_resource{};
    D m_deleter{};
    bool m_execute = false;
};

template <class R, class D> UniqueResource(R, D) -> UniqueResource<std::decay_t<R>, std::decay_t<D>>;

template <class R, class D> [[nodiscard]] auto MakeUniqueResource(R&& resource, D&& deleter) {
    return UniqueResource<std::decay_t<R>, std::decay_t<D>>(std::forward<R>(resource), std::forward<D>(deleter), true);
}

template <class R, class S, class D>
[[nodiscard]] auto MakeUniqueResourceChecked(const R& resource, const S& invalid, D&& deleter) {
    const bool valid = !(resource == invalid);
    return UniqueResource<std::decay_t<R>, std::decay_t<D>>(resource, std::forward<D>(deleter), valid);
}

} // namespace core::raii
