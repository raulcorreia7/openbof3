#include <bof3/assets/import/importer_abi.h>
#include <contract/mount_provider.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

namespace {

struct DiscProviderContext {
    Bof3ImporterHandle* importer = nullptr;
};

bool ProviderProbe(const char* source_path) {
    if (source_path == nullptr || source_path[0] == '\0') return false;
    std::error_code ec;
    const std::filesystem::path p(source_path);
    if (!std::filesystem::exists(p, ec)) return false;
    if (std::filesystem::is_directory(p, ec)) {
        return std::filesystem::exists(p / "BOF3", ec) || std::filesystem::exists(p / "bof3", ec) ||
               std::filesystem::exists(p / "SLUS_004.22", ec) || std::filesystem::exists(p / "SLPS_009.90", ec) ||
               std::filesystem::exists(p / "SLES_013.04", ec);
    }
    std::string ext = p.extension().string();
    for (char& ch : ext) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return ext == ".cue" || ext == ".bin" || ext == ".iso" || ext == ".img";
}

void* ProviderMount(const char* source_path, const void*) {
    if (source_path == nullptr || source_path[0] == '\0') return nullptr;
    char err[256]{};
    Bof3ImporterHandle* handle = bof3_importer_open(source_path, err, sizeof(err));
    if (handle == nullptr) return nullptr;
    auto* ctx = new (std::nothrow) DiscProviderContext{handle};
    if (ctx == nullptr) {
        bof3_importer_close(handle);
        return nullptr;
    }
    return ctx;
}

void ProviderUnmount(void* mount_ctx) {
    auto* ctx = static_cast<DiscProviderContext*>(mount_ctx);
    if (ctx == nullptr) return;
    if (ctx->importer != nullptr) {
        bof3_importer_close(ctx->importer);
        ctx->importer = nullptr;
    }
    delete ctx;
}

bool ProviderReadVirtual(void* mount_ctx, const char* virtual_path, size_t path_len, uint8_t** out_bytes,
                         size_t* out_len) {
    auto* ctx = static_cast<DiscProviderContext*>(mount_ctx);
    if (ctx == nullptr || ctx->importer == nullptr || virtual_path == nullptr || path_len == 0u ||
        out_bytes == nullptr || out_len == nullptr) {
        return false;
    }
    const std::string path_str(virtual_path, path_len);
    Bof3ImporterByteView view{};
    char err[256]{};
    if (!bof3_importer_read_chunk(ctx->importer, path_str.c_str(), &view, err, sizeof(err))) {
        return false;
    }
    uint8_t* copy = nullptr;
    if (view.size > 0u) {
        copy = static_cast<uint8_t*>(std::malloc(view.size));
        if (copy == nullptr) return false;
        std::memcpy(copy, view.data, view.size);
    }
    *out_bytes = copy;
    *out_len = view.size;
    return true;
}

bool ProviderExists(void* mount_ctx, const char* virtual_path, size_t path_len) {
    uint8_t* raw = nullptr;
    size_t len = 0u;
    if (!ProviderReadVirtual(mount_ctx, virtual_path, path_len, &raw, &len)) return false;
    std::free(raw);
    return true;
}

void ProviderFreeBytes(void*, uint8_t* bytes) {
    std::free(bytes);
}

bool ProviderDecodeAsset(void*, const char*, const uint8_t*, size_t, SdkDecodedAsset*) {
    return false;
}

void ProviderFreeDecodedAsset(void*, SdkDecodedAsset* asset) {
    if (asset == nullptr) return;
    std::free(asset->payload);
    asset->payload = nullptr;
    asset->payload_size = 0u;
}

constexpr SdkMountProviderApi kProviderApi{
    MOUNT_PROVIDER_ABI_VERSION,
    sizeof(SdkMountProviderApi),
    "bof3.disc",
    &ProviderProbe,
    &ProviderMount,
    &ProviderUnmount,
    &ProviderExists,
    &ProviderReadVirtual,
    &ProviderFreeBytes,
    &ProviderDecodeAsset,
    &ProviderFreeDecodedAsset,
};

} // namespace

extern "C" {
#if defined(_WIN32)
__declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((visibility("default")))
#endif
const SdkMountProviderApi* engine_get_mount_provider(void) {
    return &kProviderApi;
}
}
