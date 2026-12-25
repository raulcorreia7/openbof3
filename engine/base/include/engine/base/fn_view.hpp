#pragma once

// Non-owning, zero-allocation, trivially copyable callable view (core::FnView<R(Args...)>).

#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

namespace core {

template <class Signature> class FnView;

template <class R, class... Args> class FnView<R(Args...)> {
public:
    constexpr FnView() noexcept = default;
    constexpr FnView(std::nullptr_t) noexcept {}

    constexpr FnView(R (*fn)(Args...)) noexcept {
        if (fn != nullptr) {
            m_storage.fn = reinterpret_cast<void (*)()>(fn);
            m_invoke = &InvokeFnPtr;
        }
    }

    template <class F>
        requires(!std::same_as<std::remove_cvref_t<F>, FnView> && !std::is_pointer_v<std::remove_cvref_t<F>> &&
                 !std::is_null_pointer_v<std::remove_cvref_t<F>> && std::invocable<F&, Args...> &&
                 (std::is_void_v<R> || std::convertible_to<std::invoke_result_t<F&, Args...>, R>))
    constexpr FnView(F&& callable) noexcept {
        if constexpr (std::is_const_v<std::remove_reference_t<F>>) {
            m_storage.cobj = std::addressof(callable);
            m_invoke = &InvokeConstObj<std::remove_reference_t<F>>;
        } else {
            m_storage.obj = std::addressof(callable);
            m_invoke = &InvokeObj<std::remove_reference_t<F>>;
        }
    }

    [[nodiscard]] constexpr explicit operator bool() const noexcept { return m_invoke != nullptr; }

    [[nodiscard]] constexpr bool operator==(std::nullptr_t) const noexcept { return m_invoke == nullptr; }

    constexpr R operator()(Args... args) const { return m_invoke(m_storage, std::forward<Args>(args)...); }

private:
    union Storage {
        void* obj = nullptr;
        const void* cobj;
        void (*fn)();
    };

    using InvokeFn = R (*)(Storage, Args...);

    static R InvokeFnPtr(Storage storage, Args... args) {
        auto* typed = reinterpret_cast<R (*)(Args...)>(storage.fn);
        if constexpr (std::is_void_v<R>) {
            typed(std::forward<Args>(args)...);
        } else {
            return typed(std::forward<Args>(args)...);
        }
    }

    template <class Obj> static R InvokeObj(Storage storage, Args... args) {
        auto* typed = static_cast<Obj*>(storage.obj);
        if constexpr (std::is_void_v<R>) {
            std::invoke(*typed, std::forward<Args>(args)...);
        } else {
            return static_cast<R>(std::invoke(*typed, std::forward<Args>(args)...));
        }
    }

    template <class ConstObj> static R InvokeConstObj(Storage storage, Args... args) {
        auto* typed = static_cast<ConstObj*>(storage.cobj);
        if constexpr (std::is_void_v<R>) {
            std::invoke(*typed, std::forward<Args>(args)...);
        } else {
            return static_cast<R>(std::invoke(*typed, std::forward<Args>(args)...));
        }
    }

    Storage m_storage{};
    InvokeFn m_invoke = nullptr;
};

} // namespace core
