#include <foundation/base/bytes.hpp>

#include "streams.hpp"

namespace bof3::legacy {
namespace {

using foundation::base::read_le;

std::vector<byte> read_boot_file(const DiscCueReader& disc, StrView name) {
    auto entry = disc.find_file(name);
    if (!entry || entry->size > 2 * 1024 * 1024) throw std::runtime_error("invalid boot file " + Str(name));
    auto data = disc.read_file(entry->path);
    if (!data) throw std::runtime_error(data.error());
    return std::move(*data);
}

StrView text(ByteSpan bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

Str iso_path(StrView name) {
    if (!name.starts_with('\\') || !name.ends_with(";1")) throw std::runtime_error("invalid boot path");
    Str path(name.substr(1, name.size() - 3));
    std::ranges::replace(path, '\\', '/');
    return path;
}

// Map an address in the declared PS-X EXE text segment to its bytes on disc.
// No PS1 code is executed by the native loader.
ByteSpan segment(ByteSpan exe, u32 address, usize length) {
    constexpr usize header = 2048;
    if (exe.size() < header || !text(exe).starts_with("PS-X EXE")) throw std::runtime_error("invalid boot executable");
    const auto base = read_le<u32>(exe, 0x18).value();
    const auto size = read_le<u32>(exe, 0x1c).value();
    if (size > exe.size() - header || address < base || address - base > size || length > size - (address - base))
        throw std::runtime_error("boot data outside executable");
    return exe.subspan(header + (address - base), length);
}

} // namespace

Str opening_movie(const DiscCueReader& disc) {
    const auto config = read_boot_file(disc, "system.cnf");
    const auto line = text(config).substr(0, text(config).find_first_of("\r\n"));
    constexpr StrView prefix = "BOOT = cdrom:";
    if (!line.starts_with(prefix)) throw std::runtime_error("missing SYSTEM.CNF boot entry");
    const auto program = read_boot_file(disc, iso_path(line.substr(prefix.size())));

    // SYS_StartLogo loads g_LogoExePath. Logo_Main passes D_801D8BB0 to
    // Logo_Init as a physical sector number, independent of file ordering.
    const auto raw = text(segment(program, 0x80149800, 20));
    const auto logo = read_boot_file(disc, iso_path(raw.substr(0, raw.find('\0'))));
    const auto sector = read_le<u32>(segment(logo, 0x801d8bb0, 4), 0).value();
    for (const auto& file : disc.list_files(".str")) {
        if (file.lba == sector) return file.path;
    }
    if (disc.has_host_files()) {
        if (const auto cap = disc.find_file("logo/capcom30.str")) return cap->path;
        for (const auto& file : disc.list_files(".str")) {
            if (file.path.starts_with("logo/")) return file.path;
        }
        return {};
    }
    throw std::runtime_error("LOGO.EXE stream sector has no STR file");
}

extern "C" void engine_opening_policy(u32* frame_limit, u32* skip_mask) {
    // Logo_DrawFrame presents the previous decoded frame through 0xdc.
    // Logo_Main polls the level of PADstart before each draw.
    if (frame_limit) *frame_limit = 0xdc;
    if (skip_mask) *skip_mask = engine::sim::HostInputMenu;
}

} // namespace bof3::legacy
