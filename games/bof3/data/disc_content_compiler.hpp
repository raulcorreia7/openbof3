#pragma once

// Retail disc content compiler populating canonical PrototypeCatalog and
// core::rules::DataPipeline (data.raw.*) directly from a mounted VFS or
// psx::IDiscSource by reusing bof3::formats and content::localization.
// Zero copyrighted retail bytes or hardcoded stats live in C++.

#include <bof3/data/prototype_schema.hpp>
#include <engine/core/vfs/overlay.hpp>

#include <cstring>
#include <format>
#include <functional>
#include <vector>

namespace bof3::data {

struct DiscContentReader {
    std::function<Opt<std::vector<byte>>(StrView path)> read_file{};
    std::function<std::vector<Str>()> list_area_paths{};
};

struct CompileOptions {
    bool parse_areas = true;
    bool parse_dialogues = true;
    bool parse_encounters = true;
    bool freeze = true;
};

class DiscContentCompiler {
public:
    [[nodiscard]] static Expected<PrototypeCatalog, Str> Compile(const DiscContentReader& reader,
                                                                 const CompileOptions& options = {});

    [[nodiscard]] static Expected<PrototypeCatalog, Str> CompileFromVfs(const io::Vfs& vfs, StrView disc_prefix = {},
                                                                        const CompileOptions& options = {});

    // Compiles directly from any disc source implementing Find(StrView) and ReadFile(StrView)
    // (including psx::IDiscSource) without coupling bof3_data to the PSX runtime target.
    template <class DiscSourceT>
    [[nodiscard]] static Expected<PrototypeCatalog, Str> CompileFromDisc(DiscSourceT& disc,
                                                                         const CompileOptions& options = {}) {
        DiscContentReader reader{};
        reader.read_file = [&disc](StrView rel_path) -> Opt<std::vector<byte>> {
            auto raw = disc.ReadFile(rel_path);
            if (!raw.has_value() || raw->empty()) return std::nullopt;
            std::vector<byte> out(raw->size());
            std::memcpy(out.data(), raw->data(), raw->size());
            return out;
        };
        reader.list_area_paths = [&disc]() -> std::vector<Str> {
            std::vector<Str> paths;
            constexpr u32 kWorldCount = 5u;
            constexpr u32 kMaxAreaIndex = 256u;
            for (u32 world = 0u; world < kWorldCount; ++world) {
                for (u32 area = 0u; area < kMaxAreaIndex; ++area) {
                    const Str rel = std::format("BIN/WORLD{:02}/AREA{:03}.EMI", world, area);
                    if (disc.Find(rel).has_value()) paths.push_back(rel);
                }
            }
            return paths;
        };
        return Compile(reader, options);
    }
};

} // namespace bof3::data
