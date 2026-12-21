#include <bof3/legacy/retail_adapter.hpp>
#include <bof3/types.hpp>
#include <content/localization/text.hpp>
#include <content/retail/abilities.hpp>
#include <content/retail/actors.hpp>
#include <content/retail/area.hpp>
#include <content/retail/cells.hpp>
#include <content/retail/emi.hpp>
#include <content/retail/encounters.hpp>
#include <content/retail/messages.hpp>
#include <content/retail/packed_sprite.hpp>
#include <content/retail/records.hpp>
#include <content/retail/script.hpp>
#include <content/retail/sep.hpp>
#include <content/retail/sprite.hpp>
#include <content/retail/texture.hpp>
#include <content/retail/vab.hpp>
#include <content/retail/xa.hpp>
#include <foundation/paths/utf8.hpp>

#include <algorithm>
#include <fstream>
#include <future>
#include <utility>

namespace bof3::legacy {
namespace {
void spu_synth_render(void* userdata, f32* out_interleaved, u32 frames, u32 channels, u32 sample_rate) {
    auto* st = static_cast<SpuSynthState*>(userdata);
    if (!st || !st->clip || !out_interleaved || channels == 0) return;
    const auto& clip = *st->clip;
    if (clip.channels != channels || clip.sample_rate != sample_rate) return;
    const usize available = clip.pcm_interleaved.size() / channels;
    if (st->rendered_frames >= available) return;
    const usize count = std::min<usize>(frames, available - st->rendered_frames);
    const auto* src = clip.pcm_interleaved.data() + st->rendered_frames * channels;
    for (usize i = 0; i < count * channels; ++i) out_interleaved[i] = src[i] * st->gain;
    st->rendered_frames += count;
}

template <auto Decode> bool try_decode(engine::core::AssetPayload& asset, ByteSpan bytes) {
    try {
        asset.custom = std::make_shared<decltype(Decode(bytes))>(Decode(bytes));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

template <auto... Decoders> void register_format(engine::core::FormatAdapterRegistry& registry, StrId format) {
    using engine::core::AssetError;
    using engine::core::AssetPayload;
    registry.register_adapter(format, [format](ByteSpan bytes) -> Expected<AssetPayload, AssetError> {
        if constexpr (sizeof...(Decoders) > 1) {
            if (bytes.empty()) return std::unexpected(AssetError::DecodeFailed);
        }
        AssetPayload result;
        result.format = format;
        if ((try_decode<Decoders>(result, bytes) || ...)) return result;
        return std::unexpected(AssetError::DecodeFailed);
    });
}

} // namespace

void register_retail_format_adapters(engine::core::FormatAdapterRegistry& registry) {
    using namespace content::retail;
    constexpr auto abilities = [](ByteSpan bytes) { return parse_abilities(bytes); };
    constexpr auto shops = [](ByteSpan bytes) { return parse_shops(bytes); };
    constexpr auto text = [](ByteSpan bytes) {
        return content::localization::decode_text(content::localization::TextEncoding::message, bytes);
    };

    register_format<parse_emi>(registry, kFormatBof3Emi);
    register_format<parse_area>(registry, kFormatBof3AreaMap);
    register_format<parse_cells>(registry, kFormatBof3Cells);
    register_format<decode_tim>(registry, kFormatBof3Texture);
    register_format<parse_sprite, parse_packed_sprite>(registry, kFormatBof3Sprite);
    register_format<abilities, shops, parse_encounters, parse_actors>(registry, kFormatBof3Table);
    register_format<parse_messages, text>(registry, kFormatBof3Text);
    register_format<parse_script>(registry, kFormatBof3Script);
    register_format<parse_vab_header>(registry, kFormatBof3Vab);
    register_format<parse_sep>(registry, kFormatBof3Sep);
    register_format<parse_xa>(registry, kFormatBof3Xa);
}

Expected<CookedAreaSummary, Str> stream_and_cook_area_async(const DiscSource& disc, StrView emi_path,
                                                            engine::core::JobSystem& jobs, StrView cache_dir) {
    std::filesystem::path cache_file;
    if (!cache_dir.empty()) {
        Str safe_name(emi_path);
        for (char& ch : safe_name) {
            if (ch == '/' || ch == '\\') ch = '_';
        }
        cache_file =
            foundation::paths::path_from_utf8(cache_dir) / foundation::paths::path_from_utf8(safe_name + ".summary");
        if (std::filesystem::exists(cache_file)) {
            std::ifstream in(cache_file);
            CookedAreaSummary cached{};
            cached.emi_path = Str(emi_path);
            cached.from_disk_cache = true;
            u32 has_map = 0;
            if (in >> cached.emi_entry_count >> cached.map_width >> cached.map_height >> cached.tile_count >>
                cached.cell_count >> has_map) {
                cached.has_area_map = (has_map != 0);
                return cached;
            }
        }
    }

    std::promise<Expected<std::vector<byte>, Str>> prom;
    auto fut = prom.get_future();
    disc.read_file_async(emi_path, jobs, [&](Expected<std::vector<byte>, Str> res) { prom.set_value(std::move(res)); });

    auto raw_emi = fut.get();
    if (!raw_emi) return std::unexpected(raw_emi.error());

    CookedAreaSummary summary{};
    summary.emi_path = Str(emi_path);
    try {
        const auto archive = content::retail::parse_emi(*raw_emi);
        summary.emi_entry_count = archive.entries.size();
        for (const auto& entry : archive.entries) {
            if (entry.payload.size() < 64) continue;
            try {
                const auto map = content::retail::parse_area(entry.payload);
                const auto& layout = map.layout();
                summary.map_width = layout.width;
                summary.map_height = layout.height;
                summary.tile_count = layout.tiles.size();
                summary.cell_count = layout.cells.size();
                summary.has_area_map = true;
                break;
            } catch (const std::exception& ignored) {
                // Non-area entry (texture/script/etc.); continue scanning EMI entries.
                (void)ignored;
            }
        }
    } catch (const std::exception& e) {
        return std::unexpected(Str("parse_emi failed: ") + e.what());
    }

    if (!cache_file.empty()) {
        std::filesystem::create_directories(cache_file.parent_path());
        std::ofstream out(cache_file);
        out << summary.emi_entry_count << ' ' << summary.map_width << ' ' << summary.map_height << ' '
            << summary.tile_count << ' ' << summary.cell_count << ' ' << (summary.has_area_map ? 1u : 0u) << '\n';
    }
    return summary;
}

AudioSynthNode make_spu_synth_node(SpuSynthState* state) noexcept {
    AudioSynthNode node{};
    node.abi_version = ENGINE_AUDIO_SYNTH_ABI_VERSION;
    node.struct_size = static_cast<u32>(sizeof(AudioSynthNode));
    node.node_id = "bof3.spu_synth";
    node.userdata = state;
    node.render_fn = &spu_synth_render;
    return node;
}

} // namespace bof3::legacy
