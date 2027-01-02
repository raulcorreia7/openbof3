#pragma once

#include <bof3/abi/mod_archive.h>
#include <bof3/abi/types.h>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/path.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cstring>
#include <exception>
#include <limits>
#include <new>
#include <stdexcept>
#include <vector>

struct bof3_mod_plan {
    struct Layer {
        core::Str id;
        bof3_layer_kind_t kind = BOF3_LAYER_KIND_PACK;
        core::i32 priority = 0;
        core::u64 generation = 0u;
        ankerl::unordered_dense::map<core::Str, std::vector<core::byte>> files;
    };

    std::vector<Layer> layers;
};

namespace codecs_abi {

inline constexpr core::usize kAlignBytes = 8u;
inline constexpr core::u64 kHashFnvOffset = 14695981039346656037ULL;
inline constexpr core::u64 kHashFnvPrime = 1099511628211ULL;

[[nodiscard]] inline bool HeaderOk(const bof3_abi_header_t* header, core::usize min_size) noexcept {
    if (header == nullptr || min_size > std::numeric_limits<core::u32>::max()) return false;
    return bof3_abi_header_compatible(header, BOF3_SDK_ABI_VERSION, static_cast<core::u32>(min_size)) == 1;
}

[[nodiscard]] inline bof3_abi_header_t MakeHeader(core::usize size) noexcept {
    if (size > std::numeric_limits<core::u32>::max()) return {0u, 0u};
    return {BOF3_SDK_ABI_VERSION, static_cast<core::u32>(size)};
}

[[nodiscard]] inline core::StrView ToStrView(bof3_str_view_t view) noexcept {
    if (view.data == nullptr || view.size == 0u) return {};
    return {view.data, view.size};
}

[[nodiscard]] inline core::ByteSpan ToByteSpan(bof3_bytes_view_t view) noexcept {
    if (view.data == nullptr || view.size == 0u) return {};
    return {reinterpret_cast<const core::byte*>(view.data), view.size};
}

[[nodiscard]] inline bool ValidView(bof3_bytes_view_t view) noexcept {
    return view.data != nullptr || view.size == 0u;
}

[[nodiscard]] inline bool ValidStrView(bof3_str_view_t view) noexcept {
    return view.data != nullptr || view.size == 0u;
}

[[nodiscard]] inline bool ValidMutView(bof3_mut_bytes_view_t view) noexcept {
    return view.data != nullptr || view.size == 0u;
}

[[nodiscard]] inline bool IsConfinedPath(core::StrView path) {
    if (path.contains('\0') || path.contains('\\')) return false;
    io::PathBuffer buf;
    return buf.Normalize(path).has_value();
}

[[nodiscard]] inline core::u64 HashBytes64(core::ByteSpan bytes) noexcept {
    core::u64 h = kHashFnvOffset;
    for (const core::byte b : bytes) {
        h ^= static_cast<core::u64>(std::to_integer<core::u8>(b));
        h *= kHashFnvPrime;
    }
    return h;
}

inline void ClearDiagnostic(bof3_diagnostic_t* diag) noexcept {
    if (diag == nullptr) return;
    std::memset(diag, 0, sizeof(*diag));
    diag->header = MakeHeader(sizeof(*diag));
}

inline void SetDiagnostic(bof3_diagnostic_t* diag, bof3_severity_t severity, bof3_status_t status, core::StrView msg,
                          core::StrView file = {}, core::StrView layer = {}, core::u32 line = 0u,
                          core::u32 col = 0u) noexcept {
    if (diag == nullptr) return;
    ClearDiagnostic(diag);
    diag->severity = severity;
    diag->status = status;
    diag->source_line = line;
    diag->source_column = col;
    diag->message = {msg.data(), msg.size()};
    diag->source_file = {file.data(), file.size()};
    diag->layer_id = {layer.data(), layer.size()};
}

class ScratchWriter {
public:
    explicit ScratchWriter(bof3_mut_bytes_view_t view) noexcept
        : m_base(view.data), m_cap(view.size), m_cursor(0u), m_overflow(false) {}

    [[nodiscard]] core::usize Used() const noexcept { return m_cursor; }
    [[nodiscard]] bool Overflow() const noexcept { return m_overflow; }

    template <class T> [[nodiscard]] T* AllocArray(core::usize count) noexcept {
        if (count == 0u) return nullptr;
        const core::usize align = alignof(T);
        const core::usize rem = m_cursor % align;
        const core::usize pad = rem == 0u ? 0u : (align - rem);
        if (count > std::numeric_limits<core::usize>::max() / sizeof(T)) {
            m_overflow = true;
            return nullptr;
        }
        const core::usize bytes = count * sizeof(T);
        if (m_cursor > std::numeric_limits<core::usize>::max() - pad ||
            m_cursor + pad > std::numeric_limits<core::usize>::max() - bytes) {
            m_overflow = true;
            return nullptr;
        }
        const core::usize start = m_cursor + pad;
        m_cursor = start + bytes;
        if (m_base == nullptr || m_cursor > m_cap) {
            m_overflow = true;
            return nullptr;
        }
        std::memset(m_base + start, 0, bytes);
        return reinterpret_cast<T*>(m_base + start);
    }

    [[nodiscard]] bof3_str_view_t CopyStr(core::StrView text) noexcept {
        if (text.empty()) return {nullptr, 0u};
        if (m_cursor > std::numeric_limits<core::usize>::max() - text.size()) {
            m_overflow = true;
            return {nullptr, 0u};
        }
        const core::usize start = m_cursor;
        m_cursor += text.size();
        if (m_base == nullptr || m_cursor > m_cap) {
            m_overflow = true;
            return {nullptr, 0u};
        }
        std::memcpy(m_base + start, text.data(), text.size());
        return {reinterpret_cast<const char*>(m_base + start), text.size()};
    }

private:
    core::u8* m_base = nullptr;
    core::usize m_cap = 0u;
    core::usize m_cursor = 0u;
    bool m_overflow = false;
};

[[nodiscard]] inline bool FinishScratch(const ScratchWriter& writer, core::usize* out_required) noexcept {
    if (out_required != nullptr) *out_required = writer.Used();
    return !writer.Overflow();
}

[[nodiscard]] inline bof3_status_t ClassifyException(const std::exception& err) noexcept {
    if (dynamic_cast<const std::bad_alloc*>(&err) != nullptr) return BOF3_STATUS_OUT_OF_MEMORY;
    if (dynamic_cast<const std::invalid_argument*>(&err) != nullptr) return BOF3_STATUS_INVALID_ARGUMENT;
    if (dynamic_cast<const std::out_of_range*>(&err) != nullptr) return BOF3_STATUS_NOT_FOUND;
    return BOF3_STATUS_INTERNAL_ERROR;
}

template <class Fn> [[nodiscard]] bof3_status_t GuardStatus(Fn&& fn) noexcept {
    try {
        return fn();
    } catch (const std::exception& err) {
        return ClassifyException(err);
    } catch (...) {
        return BOF3_STATUS_INTERNAL_ERROR;
    }
}

[[nodiscard]] inline bool EndsWithIgnoreCaseAscii(core::StrView text, core::StrView suffix) noexcept {
    if (text.size() < suffix.size()) return false;
    const core::usize offset = text.size() - suffix.size();
    for (core::usize i = 0u; i < suffix.size(); ++i) {
        const auto a = static_cast<unsigned char>(text[offset + i]);
        const auto b = static_cast<unsigned char>(suffix[i]);
        const auto la = (a >= 'A' && a <= 'Z') ? static_cast<unsigned char>(a + ('a' - 'A')) : a;
        const auto lb = (b >= 'A' && b <= 'Z') ? static_cast<unsigned char>(b + ('a' - 'A')) : b;
        if (la != lb) return false;
    }
    return true;
}

[[nodiscard]] inline core::StrView ExtractExt(core::StrView path) noexcept {
    const core::usize slash = path.find_last_of('/');
    const core::usize dot = path.find_last_of('.');
    if (dot == core::StrView::npos || (slash != core::StrView::npos && dot < slash)) return {};
    return path.substr(dot);
}

[[nodiscard]] inline bool EqualsIgnoreCase(core::StrView a, core::StrView b) noexcept {
    if (a.size() != b.size()) return false;
    for (core::usize i = 0u; i < a.size(); ++i) {
        const auto ca = static_cast<unsigned char>(a[i]);
        const auto cb = static_cast<unsigned char>(b[i]);
        const auto la = (ca >= 'A' && ca <= 'Z') ? static_cast<unsigned char>(ca + ('a' - 'A')) : ca;
        const auto lb = (cb >= 'A' && cb <= 'Z') ? static_cast<unsigned char>(cb + ('a' - 'A')) : cb;
        if (la != lb) return false;
    }
    return true;
}

[[nodiscard]] inline const std::vector<core::byte>* LookupLayerFile(const bof3_mod_plan_t::Layer& layer,
                                                                    core::StrView path) noexcept {
    const auto it = layer.files.find(core::Str{path});
    if (it == layer.files.end()) return nullptr;
    return &it->second;
}

[[nodiscard]] inline core::Str JoinAssetPath(core::StrView prefix, core::StrView id, core::StrView ext) {
    core::Str out;
    out.reserve(prefix.size() + id.size() + ext.size());
    out.append(prefix);
    out.append(id);
    out.append(ext);
    return out;
}

[[nodiscard]] inline core::Str NormalizePath(core::StrView path) {
    core::Str out;
    out.reserve(path.size());
    for (const char ch : path) {
        out.push_back(ch == '\\' ? '/' : ch);
    }
    return out;
}

[[nodiscard]] inline bool HasZipMagic(core::ByteSpan bytes) noexcept {
    constexpr core::usize kMinMagic = 4u;
    if (bytes.size() < kMinMagic) return false;
    const core::u8 b0 = std::to_integer<core::u8>(bytes[0]);
    const core::u8 b1 = std::to_integer<core::u8>(bytes[1]);
    const core::u8 b2 = std::to_integer<core::u8>(bytes[2]);
    const core::u8 b3 = std::to_integer<core::u8>(bytes[3]);
    constexpr core::u8 kP = 0x50u;
    constexpr core::u8 kK = 0x4Bu;
    constexpr core::u8 kLocal2 = 0x03u;
    constexpr core::u8 kLocal3 = 0x04u;
    constexpr core::u8 kEmpty2 = 0x05u;
    constexpr core::u8 kEmpty3 = 0x06u;
    constexpr core::u8 kSpan2 = 0x07u;
    constexpr core::u8 kSpan3 = 0x08u;
    if (b0 != kP || b1 != kK) return false;
    return (b2 == kLocal2 && b3 == kLocal3) || (b2 == kEmpty2 && b3 == kEmpty3) || (b2 == kSpan2 && b3 == kSpan3);
}

} // namespace codecs_abi
