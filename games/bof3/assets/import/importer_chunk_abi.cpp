#include <bof3/assets/import/disc_mount.hpp>
#include <bof3/assets/schema/cooked_content.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/zip/file_mount.hpp>

#include "catalog.hpp"
#include "importer_abi_internal.hpp"

#include <limits>
#include <memory>
#include <vector>

namespace {

using namespace core;
using bof3::assets::import::CollectAbiModPaths;
using bof3::assets::import::WriteAbiError;

constexpr u64 kCookedHeaderByteSize = sizeof(u64) + sizeof(u32) + sizeof(u64) + sizeof(u32) + sizeof(u32);
constexpr u64 kRenderImageFixedBytes = sizeof(f32) * 4u + sizeof(u32) * 4u;

bool ParseAreaChunkIndex(StrView path, u32& out_index) noexcept {
    constexpr StrView kPrefix{"cooked/bof3/areas/"};
    constexpr StrView kAreaPrefix{"area_"};
    constexpr StrView kSuffix{".bin"};
    if (!path.starts_with(kPrefix) || !path.ends_with(kSuffix)) return false;
    StrView digits = path.substr(kPrefix.size(), path.size() - kPrefix.size() - kSuffix.size());
    if (digits.starts_with(kAreaPrefix)) digits.remove_prefix(kAreaPrefix.size());
    if (digits.empty()) return false;
    constexpr u32 kDecimalRadix = 10u;
    u64 val = 0u;
    for (const char ch : digits) {
        if (ch < '0' || ch > '9') return false;
        val = val * kDecimalRadix + static_cast<u64>(ch - '0');
        if (val > std::numeric_limits<u32>::max()) return false;
    }
    out_index = static_cast<u32>(val);
    return true;
}

[[nodiscard]] u64 ComputeRenderImageTableSize(Span<const sim::RenderImage> images, bool sparse) noexcept {
    u64 total = sizeof(u8) + sizeof(u32);
    if (sparse) total += sizeof(u32);
    for (const sim::RenderImage& img : images) {
        const u64 pixels = static_cast<u64>(img.view.empty() ? img.rgba.size() : img.view.size());
        if (sparse && pixels == 0u && img.width == 0u) continue;
        if (sparse) total += sizeof(u32);
        total += kRenderImageFixedBytes + pixels;
    }
    return total;
}

bool EncodeRequestedChunk(const bof3::GameContent& content, StrView path, std::vector<byte>& out_bytes,
                          Str& out_error) {
    if (path == bof3::kCookedHeaderPath) {
        const bof3::CookedContentHeader hdr{bof3::GameContent::kSchema, static_cast<u32>(content.AreaCount()), 0u};
        out_bytes = bof3::EncodeCookedHeader(hdr);
        return true;
    }
    if (path == bof3::kCookedCatalogPath) {
        out_bytes = bof3::EncodeCookedCatalog(content);
        return true;
    }
    if (path == bof3::kCookedSpritesPath) {
        out_bytes = bof3::EncodeRenderImageTable(content.sprites, false);
        return true;
    }
    if (path == bof3::kCookedArtPath) {
        out_bytes = bof3::EncodeRenderImageTable(content.art, false);
        return true;
    }
    if (path == bof3::kCookedEnemiesPath) {
        out_bytes = bof3::EncodeRenderImageTable(content.enemies, true);
        return true;
    }
    u32 area_idx = 0u;
    if (ParseAreaChunkIndex(path, area_idx)) {
        bof3::FieldMap area{};
        if (!content.LoadArea(area_idx, area, &out_error)) {
            if (out_error.empty()) out_error = "failed to decode area";
            return false;
        }
        out_bytes = bof3::EncodeFieldMap(area);
        return true;
    }
    out_error = "unknown cooked chunk path";
    return false;
}

} // namespace

struct bof3_importer_handle {
    Str source_path;
    sim::ContentPackage package;
    std::vector<byte> last_chunk;
    std::shared_ptr<const std::vector<byte>> active_chunk;
    core::StringMap<u64> stat_cache;
};

namespace bof3::assets::import {

bool ImporterChunkExists(const Bof3ImporterHandle* handle, StrView chunk_path) noexcept {
    if (handle == nullptr || handle->package.schema != bof3::GameContent::kSchema || !handle->package.data) {
        return false;
    }
    if (chunk_path == bof3::kCookedHeaderPath || chunk_path == bof3::kCookedCatalogPath ||
        chunk_path == bof3::kCookedSpritesPath || chunk_path == bof3::kCookedArtPath ||
        chunk_path == bof3::kCookedEnemiesPath) {
        return true;
    }
    u32 area_idx = 0u;
    if (ParseAreaChunkIndex(chunk_path, area_idx)) {
        const auto& content = *static_cast<const bof3::GameContent*>(handle->package.data.get());
        return area_idx < content.AreaCount();
    }
    return false;
}

bool ImporterStatChunk(Bof3ImporterHandle* handle, StrView chunk_path, u64& out_size) {
    out_size = 0u;
    if (!ImporterChunkExists(handle, chunk_path)) return false;
    if (chunk_path == bof3::kCookedHeaderPath) {
        out_size = kCookedHeaderByteSize;
        return true;
    }
    const Str key{chunk_path};
    if (const auto it = handle->stat_cache.find(key); it != handle->stat_cache.end()) {
        out_size = it->second;
        return true;
    }
    const auto& content = *static_cast<const bof3::GameContent*>(handle->package.data.get());
    if (chunk_path == bof3::kCookedSpritesPath) {
        out_size = ComputeRenderImageTableSize(content.sprites, false);
        handle->stat_cache.emplace(key, out_size);
        return true;
    }
    if (chunk_path == bof3::kCookedArtPath) {
        out_size = ComputeRenderImageTableSize(content.art, false);
        handle->stat_cache.emplace(key, out_size);
        return true;
    }
    if (chunk_path == bof3::kCookedEnemiesPath) {
        out_size = ComputeRenderImageTableSize(content.enemies, true);
        handle->stat_cache.emplace(key, out_size);
        return true;
    }
    u32 area_idx = 0u;
    if (ParseAreaChunkIndex(chunk_path, area_idx) && content.area_source_ctx != nullptr) {
        std::shared_ptr<const std::vector<byte>> encoded;
        Str err;
        if (!LoadLazyAreaEncoded(content, area_idx, encoded, &err)) return false;
        out_size = static_cast<u64>(encoded->size());
        handle->stat_cache.emplace(key, out_size);
        return true;
    }
    std::vector<byte> encoded;
    Str err;
    if (!EncodeRequestedChunk(content, chunk_path, encoded, err)) return false;
    out_size = static_cast<u64>(encoded.size());
    handle->stat_cache.emplace(key, out_size);
    return true;
}

std::vector<Str> ImporterListChunks(const Bof3ImporterHandle* handle, StrView prefix) {
    std::vector<Str> out;
    if (handle == nullptr || handle->package.schema != bof3::GameContent::kSchema || !handle->package.data) {
        return out;
    }
    const auto& content = *static_cast<const bof3::GameContent*>(handle->package.data.get());
    const auto push_if = [&](Str path) {
        if (prefix.empty() || path.starts_with(prefix)) out.push_back(std::move(path));
    };
    push_if(Str{bof3::kCookedHeaderPath});
    push_if(Str{bof3::kCookedCatalogPath});
    push_if(Str{bof3::kCookedSpritesPath});
    push_if(Str{bof3::kCookedArtPath});
    push_if(Str{bof3::kCookedEnemiesPath});
    const usize area_count = content.AreaCount();
    for (usize i = 0u; i < area_count; ++i) {
        push_if(bof3::CookedAreaPath(static_cast<u32>(i)));
    }
    return out;
}

} // namespace bof3::assets::import

extern "C" {

Bof3ImporterHandle* bof3_importer_open(const char* source_path, char* error_buf, usize error_capacity) {
    WriteAbiError(error_buf, error_capacity, {});
    if (!source_path || !*source_path) {
        WriteAbiError(error_buf, error_capacity, "missing retail source path");
        return nullptr;
    }
    try {
        auto handle = std::make_unique<Bof3ImporterHandle>();
        handle->source_path = source_path;
        Str err;
        if (!engine_load_content(source_path, &handle->package, &err)) {
            WriteAbiError(error_buf, error_capacity,
                          err.empty() ? StrView{"failed to open retail source"} : StrView{err});
            return nullptr;
        }
        return handle.release();
    } catch (const std::exception& e) {
        WriteAbiError(error_buf, error_capacity, e.what());
        return nullptr;
    } catch (...) {
        WriteAbiError(error_buf, error_capacity, "unexpected error opening retail source");
        return nullptr;
    }
}

bool bof3_importer_read_chunk(Bof3ImporterHandle* handle, const char* chunk_path, Bof3ImporterByteView* out_view,
                              char* error_buf, usize error_capacity) {
    WriteAbiError(error_buf, error_capacity, {});
    if (out_view) *out_view = {nullptr, 0u};
    if (!handle || !chunk_path || !*chunk_path || !out_view) {
        WriteAbiError(error_buf, error_capacity, "invalid arguments to bof3_importer_read_chunk");
        return false;
    }
    if (handle->package.schema != bof3::GameContent::kSchema || !handle->package.data) {
        WriteAbiError(error_buf, error_capacity, "importer handle has no loaded content");
        return false;
    }
    try {
        const auto& content = *static_cast<const bof3::GameContent*>(handle->package.data.get());
        const StrView path_view{chunk_path};
        u32 area_idx = 0u;
        if (ParseAreaChunkIndex(path_view, area_idx) && content.area_source_ctx != nullptr) {
            std::shared_ptr<const std::vector<byte>> encoded;
            Str err;
            if (!bof3::assets::import::LoadLazyAreaEncoded(content, area_idx, encoded, &err)) {
                WriteAbiError(error_buf, error_capacity, err.empty() ? StrView{"failed to decode area"} : StrView{err});
                return false;
            }
            handle->active_chunk = std::move(encoded);
            handle->stat_cache[Str{path_view}] = static_cast<u64>(handle->active_chunk->size());
            out_view->data =
                handle->active_chunk->empty() ? nullptr : reinterpret_cast<const u8*>(handle->active_chunk->data());
            out_view->size = handle->active_chunk->size();
            return true;
        }
        handle->active_chunk.reset();
        Str err;
        if (!EncodeRequestedChunk(content, path_view, handle->last_chunk, err)) {
            WriteAbiError(error_buf, error_capacity, err);
            return false;
        }
        handle->stat_cache[Str{path_view}] = static_cast<u64>(handle->last_chunk.size());
        out_view->data = handle->last_chunk.empty() ? nullptr : reinterpret_cast<const u8*>(handle->last_chunk.data());
        out_view->size = handle->last_chunk.size();
        return true;
    } catch (const std::exception& e) {
        WriteAbiError(error_buf, error_capacity, e.what());
        return false;
    } catch (...) {
        WriteAbiError(error_buf, error_capacity, "unexpected error reading cooked chunk");
        return false;
    }
}

bool bof3_importer_cook_zip(const char* source_path, const char* const* mod_paths, usize mod_count,
                            const char* output_zip_path, char* error_buf, usize error_capacity) {
    WriteAbiError(error_buf, error_capacity, {});
    if (!source_path || !*source_path || !output_zip_path || !*output_zip_path) {
        WriteAbiError(error_buf, error_capacity, "missing source or output pack path");
        return false;
    }
    try {
        const auto mods = CollectAbiModPaths(mod_paths, mod_count);
        Str err;
        if (!bof3::assets::import::engine_cook_pack(source_path, mods, output_zip_path, &err)) {
            WriteAbiError(error_buf, error_capacity, err.empty() ? StrView{"pack cooking failed"} : StrView{err});
            return false;
        }
        return true;
    } catch (const std::exception& e) {
        WriteAbiError(error_buf, error_capacity, e.what());
        return false;
    } catch (...) {
        WriteAbiError(error_buf, error_capacity, "unexpected error cooking zip");
        return false;
    }
}

bool bof3_importer_verify_zip(const char* zip_path, char* error_buf, usize error_capacity) {
    WriteAbiError(error_buf, error_capacity, {});
    if (!zip_path || !*zip_path) {
        WriteAbiError(error_buf, error_capacity, "missing zip path");
        return false;
    }
    try {
        auto mount = platform::MakeZipMount(core::PathFromUtf8(zip_path), platform::ZipLimits::MovieCapable());
        if (!mount) {
            WriteAbiError(error_buf, error_capacity, "cannot open zip archive");
            return false;
        }
        io::Vfs vfs;
        vfs.Add(std::move(*mount));
        const auto read_entry = [&](StrView rel_path) -> Opt<std::vector<byte>> {
            const auto st = vfs.Stat(rel_path);
            if (!st || st->directory) return std::nullopt;
            std::vector<byte> data(static_cast<usize>(st->size));
            if (st->size > 0u) {
                const auto got = vfs.ReadRange(rel_path, 0u, std::span<byte>{data});
                if (!got || *got != data.size()) return std::nullopt;
            }
            return data;
        };
        if (!read_entry("pack.toml")) {
            WriteAbiError(error_buf, error_capacity, "zip missing pack.toml");
            return false;
        }
        const auto hdr_bytes = read_entry(bof3::kCookedHeaderPath);
        if (!hdr_bytes) {
            WriteAbiError(error_buf, error_capacity, "zip missing cooked header");
            return false;
        }
        const auto hdr = bof3::DecodeCookedHeader(*hdr_bytes);
        if (!hdr) {
            WriteAbiError(error_buf, error_capacity, hdr.error());
            return false;
        }
        if (hdr->schema != bof3::GameContent::kSchema) {
            WriteAbiError(error_buf, error_capacity, "zip cooked header schema mismatch");
            return false;
        }
        return true;
    } catch (const std::exception& e) {
        WriteAbiError(error_buf, error_capacity, e.what());
        return false;
    } catch (...) {
        WriteAbiError(error_buf, error_capacity, "unexpected error verifying zip");
        return false;
    }
}

void bof3_importer_close(Bof3ImporterHandle* handle) {
    std::unique_ptr<Bof3ImporterHandle> owned{handle};
    owned.reset();
}

} // extern "C"
