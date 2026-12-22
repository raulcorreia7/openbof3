#pragma once

#include <engine/base/format_adapters.hpp>
#include <engine/base/io/vfs.hpp>
#include <engine/base/strings.hpp>
#include <engine/sim/luau_host.hpp>

#include <memory>

namespace headless {

using namespace core;

struct HostOptions {
    Str pack_dir;
    Str game_lib;
    u32 ticks = 120;
    bool verify_zero_alloc = false;
    bool verify_formats = false;
    bool physics = false;
};

struct MountedPack {
    std::shared_ptr<const io::mount> mount;
    Str pack_id;
    Str pack_kind;
};

[[nodiscard]] Opt<int> parse_host_options(int argc, char** argv, HostOptions& opts);
[[nodiscard]] Opt<MountedPack> mount_pack_dirs(StrView pack_dir);
[[nodiscard]] bool load_mod_scripts(const io::mount& mount, const Str& pack_id, usize max_script_bytes,
                                    sim::ModScriptSet& mod_scripts);
[[nodiscard]] bool verify_standard_formats(core::FormatAdapterRegistry& registry);

} // namespace headless
