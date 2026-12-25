#pragma once

#include <concepts>
#include <exception>
#include <type_traits>
#include <utility>

namespace core::raii {

template <class Fn> class [[nodiscard]] ScopeExit {
public:
    template <class F>
        requires(!std::same_as<std::remove_cvref_t<F>, ScopeExit> && std::constructible_from<Fn, F>)
    explicit ScopeExit(F&& fn) noexcept(std::is_nothrow_constructible_v<Fn, F>) : m_fn(std::forward<F>(fn)) {}

    ScopeExit(ScopeExit&& other) noexcept(std::is_nothrow_move_constructible_v<Fn>)
        : m_fn(std::move(other.m_fn)), m_active(std::exchange(other.m_active, false)) {}

    ScopeExit(const ScopeExit&) = delete;
    ScopeExit& operator=(const ScopeExit&) = delete;
    ScopeExit& operator=(ScopeExit&&) = delete;

    ~ScopeExit() noexcept(noexcept(std::declval<Fn&>()())) {
        if (m_active) {
            m_fn();
        }
    }

    void Release() noexcept { m_active = false; }
    [[nodiscard]] bool Active() const noexcept { return m_active; }

private:
    Fn m_fn;
    bool m_active = true;
};

template <class F> ScopeExit(F) -> ScopeExit<std::decay_t<F>>;

template <class F> [[nodiscard]] auto MakeScopeExit(F&& fn) {
    return ScopeExit<std::decay_t<F>>(std::forward<F>(fn));
}

template <class Fn> class [[nodiscard]] ScopeFail {
public:
    template <class F>
        requires(!std::same_as<std::remove_cvref_t<F>, ScopeFail> && std::constructible_from<Fn, F>)
    explicit ScopeFail(F&& fn) noexcept(std::is_nothrow_constructible_v<Fn, F>)
        : m_fn(std::forward<F>(fn)), m_uncaught(std::uncaught_exceptions()) {}

    ScopeFail(ScopeFail&& other) noexcept(std::is_nothrow_move_constructible_v<Fn>)
        : m_fn(std::move(other.m_fn)), m_uncaught(other.m_uncaught), m_active(std::exchange(other.m_active, false)) {}

    ScopeFail(const ScopeFail&) = delete;
    ScopeFail& operator=(const ScopeFail&) = delete;
    ScopeFail& operator=(ScopeFail&&) = delete;

    ~ScopeFail() noexcept {
        if (m_active && std::uncaught_exceptions() > m_uncaught) {
            m_fn();
        }
    }

    void Release() noexcept { m_active = false; }
    [[nodiscard]] bool Active() const noexcept { return m_active; }

private:
    Fn m_fn;
    int m_uncaught = 0;
    bool m_active = true;
};

template <class F> ScopeFail(F) -> ScopeFail<std::decay_t<F>>;

template <class F> [[nodiscard]] auto MakeScopeFail(F&& fn) {
    return ScopeFail<std::decay_t<F>>(std::forward<F>(fn));
}

template <class Fn> class [[nodiscard]] ScopeSuccess {
public:
    template <class F>
        requires(!std::same_as<std::remove_cvref_t<F>, ScopeSuccess> && std::constructible_from<Fn, F>)
    explicit ScopeSuccess(F&& fn) noexcept(std::is_nothrow_constructible_v<Fn, F>)
        : m_fn(std::forward<F>(fn)), m_uncaught(std::uncaught_exceptions()) {}

    ScopeSuccess(ScopeSuccess&& other) noexcept(std::is_nothrow_move_constructible_v<Fn>)
        : m_fn(std::move(other.m_fn)), m_uncaught(other.m_uncaught), m_active(std::exchange(other.m_active, false)) {}

    ScopeSuccess(const ScopeSuccess&) = delete;
    ScopeSuccess& operator=(const ScopeSuccess&) = delete;
    ScopeSuccess& operator=(ScopeSuccess&&) = delete;

    ~ScopeSuccess() noexcept(noexcept(std::declval<Fn&>()())) {
        if (m_active && std::uncaught_exceptions() == m_uncaught) {
            m_fn();
        }
    }

    void Release() noexcept { m_active = false; }
    [[nodiscard]] bool Active() const noexcept { return m_active; }

private:
    Fn m_fn;
    int m_uncaught = 0;
    bool m_active = true;
};

template <class F> ScopeSuccess(F) -> ScopeSuccess<std::decay_t<F>>;

template <class F> [[nodiscard]] auto MakeScopeSuccess(F&& fn) {
    return ScopeSuccess<std::decay_t<F>>(std::forward<F>(fn));
}

} // namespace core::raii
