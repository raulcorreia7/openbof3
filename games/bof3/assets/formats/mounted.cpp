#include <bof3/assets/formats/mounted.hpp>

namespace bof3::assets::formats {

using io::Vfs;
using io::VfsError;

std::expected<std::vector<std::byte>, VfsError> ReadAsset(const Vfs& files, std::string_view path, usize limit) {
    auto source = files.Open(path);
    if (!source) return std::unexpected(source.error());
    auto size = (*source)->size();
    std::vector<std::byte> bytes;
    if (size > limit || size > bytes.max_size()) return std::unexpected(VfsError::TooLarge);
    bytes.resize(static_cast<usize>(size));
    if (!io::ReadExact(**source, 0, bytes)) return std::unexpected(VfsError::Io);
    return bytes;
}

std::expected<std::any, VfsError> DecodeAsset(const Vfs& files, std::string_view path, usize limit,
                                              const Format& format, u16 type, u32 address) {
    auto bytes = ReadAsset(files, path, limit);
    if (!bytes) return std::unexpected(bytes.error());
    return format.decode({*bytes, type, address});
}

} // namespace bof3::assets::formats
