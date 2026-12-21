#include <content/retail/mounted.hpp>

namespace content::retail {

using foundation::io::vfs;
using foundation::io::vfs_error;

std::expected<std::vector<std::byte>, vfs_error> read_asset(const vfs& files, std::string_view path,
                                                            std::size_t limit) {
    auto source = files.open(path);
    if (!source) return std::unexpected(source.error());
    auto size = (*source)->size();
    std::vector<std::byte> bytes;
    if (size > limit || size > bytes.max_size()) return std::unexpected(vfs_error::too_large);
    bytes.resize(static_cast<std::size_t>(size));
    if (!foundation::io::read_exact(**source, 0, bytes)) return std::unexpected(vfs_error::io);
    return bytes;
}

std::expected<std::any, vfs_error> decode_asset(const vfs& files, std::string_view path, std::size_t limit,
                                                const Format& format, std::uint16_t type, std::uint32_t address) {
    auto bytes = read_asset(files, path, limit);
    if (!bytes) return std::unexpected(bytes.error());
    return format.decode({*bytes, type, address});
}

} // namespace content::retail
