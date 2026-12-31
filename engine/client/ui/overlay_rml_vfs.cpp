#include <engine/core/vfs/path.hpp>

#include "overlay_rml_internal.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <utility>

#if defined(ENGINE_HAS_RMLUI)

namespace client::internal {

core::Opt<core::Str> ResolveGameUiChromeFilename(core::StrView raw) {
    constexpr core::StrView kScheme = "game://ui/";
    const core::usize pos = raw.find(kScheme);
    if (pos == core::StrView::npos) return std::nullopt;
    core::StrView slot = raw.substr(pos + kScheme.size());
    if (const core::usize q = slot.find_first_of("?#"); q != core::StrView::npos) slot = slot.substr(0u, q);
    if (slot.empty() || slot.contains("..") || slot.contains('/') || slot.contains('\\') || slot.contains('\0')) {
        return std::nullopt;
    }
    if (slot == "window_frame") return core::Str{"window_frame_9slice.png"};
    if (!slot.contains('.')) return core::Str{slot} + ".png";
    return core::Str{slot};
}

void RmlFileBackend::Reset() {
    m_loader = {};
    m_open_files.clear();
    m_next_handle = 1u;
}

Rml::FileHandle RmlFileBackend::Open(const Rml::String& path) {
    if (m_loader.read == nullptr) return 0;
    core::Str data{};
    if (const auto chrome_file = ResolveGameUiChromeFilename(path); chrome_file.has_value()) {
        const core::Str direct = "ui/chrome/" + *chrome_file;
        const core::Str cooked = "legacy-cooked/ui/chrome/" + *chrome_file;
        if (!m_loader.read(m_loader.ctx, direct, data) && !m_loader.read(m_loader.ctx, cooked, data)) return 0;
    } else {
        const core::Str normalized = NormalizePath(path);
        if (!m_loader.read(m_loader.ctx, normalized, data)) return 0;
    }
    const auto handle = static_cast<Rml::FileHandle>(m_next_handle++);
    m_open_files.emplace(handle, OpenFile{std::move(data), 0u});
    return handle;
}

void RmlFileBackend::Close(Rml::FileHandle file) {
    m_open_files.erase(file);
}

core::usize RmlFileBackend::Read(void* buffer, core::usize size, Rml::FileHandle file) {
    const auto it = m_open_files.find(file);
    if (it == m_open_files.end() || buffer == nullptr || size == 0u) return 0u;
    OpenFile& f = it->second;
    if (f.cursor >= f.bytes.size()) return 0u;
    const core::usize count = std::min(f.bytes.size() - f.cursor, size);
    std::memcpy(buffer, f.bytes.data() + f.cursor, count);
    f.cursor += count;
    return count;
}

bool RmlFileBackend::Seek(Rml::FileHandle file, long offset, int origin) {
    const auto it = m_open_files.find(file);
    if (it == m_open_files.end()) return false;
    const auto len = static_cast<long>(it->second.bytes.size());
    long target = 0;
    if (origin == SEEK_SET) {
        target = offset;
    } else if (origin == SEEK_CUR) {
        target = static_cast<long>(it->second.cursor) + offset;
    } else if (origin == SEEK_END) {
        target = len + offset;
    } else {
        return false;
    }
    if (target < 0 || target > len) return false;
    it->second.cursor = static_cast<core::usize>(target);
    return true;
}

core::usize RmlFileBackend::Tell(Rml::FileHandle file) {
    const auto it = m_open_files.find(file);
    return it != m_open_files.end() ? it->second.cursor : 0u;
}

core::usize RmlFileBackend::Length(Rml::FileHandle file) {
    const auto it = m_open_files.find(file);
    return it != m_open_files.end() ? it->second.bytes.size() : 0u;
}

core::Str RmlFileBackend::NormalizePath(core::StrView raw) {
    core::Str cleaned{raw};
    std::ranges::replace(cleaned, '\\', '/');
    core::Str lexical = std::filesystem::path{cleaned}.lexically_normal().generic_string();
    if (const auto norm = io::NormalizePath(lexical); norm.has_value()) {
        return *norm;
    }
    return lexical;
}

} // namespace client::internal

#endif
