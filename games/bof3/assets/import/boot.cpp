#include <engine/core/bytes.hpp>

#include "streams.hpp"

namespace bof3::assets::import {
namespace {

using core::ReadLe;

constexpr u64 kMaxBootFileBytes = 2u * 1024u * 1024u;
constexpr usize kIsoVersionSuffixBytes = 2;
constexpr usize kIsoPathTrimBytes = 1 + kIsoVersionSuffixBytes;
constexpr u32 kOpeningFrameLimit = 0xdc;

std::vector<byte> ReadBootFile(const DiscSource& disc, StrView name) {
    auto entry = disc.FindFile(name);
    if (!entry || entry->size > kMaxBootFileBytes) throw std::runtime_error("invalid boot file " + Str(name));
    auto data = disc.ReadFile(entry->path);
    if (!data) throw std::runtime_error(data.error());
    return std::move(*data);
}

StrView Text(ByteSpan bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

Str IsoPath(StrView name) {
    if (!name.starts_with('\\') || !name.ends_with(";1")) throw std::runtime_error("invalid boot path");
    Str path(name.substr(1, name.size() - kIsoPathTrimBytes));
    std::ranges::replace(path, '\\', '/');
    return path;
}

// Map an address in the declared PS-X EXE text segment to its bytes on disc.
// No PS1 code is executed by the native loader.
ByteSpan Segment(ByteSpan exe, u32 address, usize length) {
    constexpr usize kHeader = 2048;
    if (exe.size() < kHeader || !Text(exe).starts_with("PS-X EXE")) throw std::runtime_error("invalid boot executable");
    const auto base = ReadLe<u32>(exe, 0x18).value();
    const auto size = ReadLe<u32>(exe, 0x1c).value();
    if (size > exe.size() - kHeader || address < base || address - base > size || length > size - (address - base))
        throw std::runtime_error("boot data outside executable");
    return exe.subspan(kHeader + (address - base), length);
}

} // namespace

Str OpeningMovie(const DiscSource& disc) {
    const auto config = ReadBootFile(disc, "system.cnf");
    const auto line = Text(config).substr(0, Text(config).find_first_of("\r\n"));
    constexpr StrView kPrefix = "BOOT = cdrom:";
    if (!line.starts_with(kPrefix)) throw std::runtime_error("missing SYSTEM.CNF boot entry");
    const auto program = ReadBootFile(disc, IsoPath(line.substr(kPrefix.size())));

    // The boot executable stores the logo module path at 0x80149800, and the logo module
    // stores the opening movie's physical ISO sector number at 0x801d8bb0.
    const auto raw = Text(Segment(program, 0x80149800, 20));
    const auto logo = ReadBootFile(disc, IsoPath(raw.substr(0, raw.find('\0'))));
    const auto sector = ReadLe<u32>(Segment(logo, 0x801d8bb0, 4), 0).value();
    for (const auto& file : disc.ListFiles(".str")) {
        if (file.lba == sector) return file.path;
    }
    if (disc.HasHostFiles()) {
        if (const auto cap = disc.FindFile("logo/capcom30.str")) return cap->path;
        for (const auto& file : disc.ListFiles(".str")) {
            if (file.path.starts_with("logo/")) return file.path;
        }
        return {};
    }
    throw std::runtime_error("LOGO.EXE stream sector has no STR file");
}

extern "C" void engine_opening_policy(u32* frame_limit, u32* skip_mask) {
    // Logo_DrawFrame presents the previous decoded frame through 0xdc.
    // Logo_Main polls the level of PADstart before each draw.
    if (frame_limit) *frame_limit = kOpeningFrameLimit;
    if (skip_mask) *skip_mask = sim::HostInputMenu;
}

} // namespace bof3::assets::import
