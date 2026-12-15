#pragma once

// Cross-platform RAII dynamic library loader and private temporary directory helper (engine::core).
// Zero OS-specific headers in public API (POSIX dlopen/dl_iterate_phdr and Win32 LoadLibraryW live in .cpp).

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

namespace engine::core {

// Creates a private process-owned temporary directory with restricted permissions (0700 via mkdtemp on POSIX).
[[nodiscard]] Expected<Str, Str> create_private_temp_dir(StrView prefix = "engine_tmp_");

// RAII dynamic shared library handle (non-copyable, movable).
class DynLib {
public:
    DynLib() noexcept = default;
    ~DynLib() noexcept { close(); }

    DynLib(const DynLib&) = delete;
    DynLib& operator=(const DynLib&) = delete;

    DynLib(DynLib&& other) noexcept : handle_(other.handle_) { other.handle_ = nullptr; }
    DynLib& operator=(DynLib&& other) noexcept {
        if (this != &other) {
            close();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    [[nodiscard]] bool open(StrView path) noexcept;
    void close() noexcept;
    [[nodiscard]] void* symbol(cstr name) const noexcept;
    [[nodiscard]] bool is_loaded() const noexcept { return handle_ != nullptr; }

    // Verifies whether a module matching `path_substring` is currently mapped in this process.
    [[nodiscard]] static bool is_module_mapped(StrView path_substring) noexcept;

private:
    void* handle_ = nullptr;
};

} // namespace engine::core
