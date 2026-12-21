#include <content/retail/mounted.hpp>

namespace content::retail {

using foundation::io::vfs;
using foundation::io::vfs_error;

std::expected<std::vector<std::byte>, vfs_error> read_asset(const vfs& files, std::string_view path, usize limit) {
    auto source = files.open(path);
    if (!source) return std::unexpected(source.error());
    auto size = (*source)->size();
    std::vector<std::byte> bytes;
    if (size > limit || size > bytes.max_size()) return std::unexpected(vfs_error::too_large);
    bytes.resize(static_cast<usize>(size));
    if (!foundation::io::read_exact(**source, 0, bytes)) return std::unexpected(vfs_error::io);
    return bytes;
}

std::expected<std::any, vfs_error> decode_asset(const vfs& files, std::string_view path, usize limit,
                                                const Format& format, u16 type, u32 address) {
    auto bytes = read_asset(files, path, limit);
    if (!bytes) return std::unexpected(bytes.error());
    return format.decode({*bytes, type, address});
}

} // namespace content::retail
