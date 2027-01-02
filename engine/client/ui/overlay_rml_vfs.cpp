#include <engine/core/vfs/path.hpp>

#include "overlay_rml_internal.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <utility>

#ifdef ENGINE_HAS_RMLUI

namespace client::internal {

core::Opt<core::Str> ResolveGameUiChromeFilename(core::StrView raw) {
    constexpr core::StrView kScheme = "game://ui/";
    const core::StrView prefix = raw.contains(kScheme) ? kScheme : "ui/chrome/";
    const core::usize pos = raw.find(prefix);
    if (pos == core::StrView::npos) return std::nullopt;
    core::StrView slot = raw.substr(pos + prefix.size());
    if (const core::usize q = slot.find_first_of("?#"); q != core::StrView::npos) slot = slot.substr(0u, q);
    if (slot.empty() || slot.contains("..") || slot.starts_with('/') || slot.contains("//") || slot.contains('\\') ||
        slot.contains('\0')) {
        return std::nullopt;
    }
    if (slot.ends_with(".webp") || slot.ends_with(".ktx2")) slot = slot.substr(0, slot.rfind('.'));
    if (slot == "window_frame") return core::Str{"window_frame_9slice.png"};
    if (!slot.contains('.')) return core::Str{slot} + ".png";
    return core::Str{slot};
}

void RmlFileBackend::Reset() {
    m_loader = {};
    m_open_files.clear();
    m_next_handle = 1u;
}

namespace {
Rml::FileHandle OpenTexture(Rml::FileInterface& files, const Rml::String& source, core::i32& scale) {
    Rml::FileHandle fh{};
    if (const auto slot = ResolveGameUiChromeFilename(source)) {
        const auto target = "ui/resolved/" + slot->substr(0, slot->rfind('.'));
        fh = files.Open(target + ".image");
        if (fh) {
            if (const auto density = files.Open(target + ".scale")) {
                core::u8 value{};
                if (files.Read(&value, 1, density) == 1 && value) scale = value;
                files.Close(density);
            }
        }
    }
    if (!fh) fh = files.Open(source);
    return fh;
}
[[nodiscard]] std::vector<core::byte> ReadTextureBytes(const Rml::String& source, core::i32& scale) {
    auto* file_iface = Rml::GetFileInterface();
    if (file_iface == nullptr || source.empty()) return {};
    const Rml::FileHandle fh = OpenTexture(*file_iface, source, scale);
    if (fh == 0u) return {};

    const core::usize len = file_iface->Length(fh);
    if (len == 0u) {
        file_iface->Close(fh);
        return {};
    }
    std::vector<core::byte> raw(len);
    const core::usize read_n = file_iface->Read(raw.data(), len, fh);
    file_iface->Close(fh);
    if (read_n != len) return {};
    return raw;
}
} // namespace

Rml::TextureHandle RmlRenderBackend::LoadTexture(Rml::Vector2i& dimensions, const Rml::String& source) {
    core::i32 scale = 1;
    const auto bytes = ReadTextureBytes(source, scale);
    auto texture = ResolveTexture(source, bytes, scale);
    dimensions = {texture.width / scale, texture.height / scale};
    return StoreTexture(std::move(texture));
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
