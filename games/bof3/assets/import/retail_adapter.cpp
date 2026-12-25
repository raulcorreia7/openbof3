#include <bof3/assets/formats/abilities.hpp>
#include <bof3/assets/formats/actors.hpp>
#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/cells.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/encounters.hpp>
#include <bof3/assets/formats/messages.hpp>
#include <bof3/assets/formats/packed_sprite.hpp>
#include <bof3/assets/formats/records.hpp>
#include <bof3/assets/formats/script.hpp>
#include <bof3/assets/formats/sep.hpp>
#include <bof3/assets/formats/sprite.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/formats/vab.hpp>
#include <bof3/assets/formats/xa.hpp>
#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/assets/schema/types.hpp>
#include <content/localization/text.hpp>
#include <engine/core/utf8.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <future>
#include <utility>

namespace bof3::assets::import {
namespace {
void SpuSynthRender(void* userdata, f32* out_interleaved, u32 frames, u32 channels, u32 sample_rate) {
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

template <auto Decode> bool TryDecode(core::AssetPayload& asset, ByteSpan bytes) {
    try {
        asset.custom = std::make_shared<decltype(Decode(bytes))>(Decode(bytes));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

template <auto... Decoders> void RegisterFormat(core::FormatRegistry& registry, StrID format) {
    using core::AssetError;
    using core::AssetPayload;
    registry.RegisterAdapter(format, [format](ByteSpan bytes) -> Expected<AssetPayload, AssetError> {
        if constexpr (sizeof...(Decoders) > 1) {
            if (bytes.empty()) return std::unexpected(AssetError::DecodeFailed);
        }
        AssetPayload result;
        result.format = format;
        if ((TryDecode<Decoders>(result, bytes) || ...)) return result;
        return std::unexpected(AssetError::DecodeFailed);
    });
}

} // namespace

void RegisterRetailFormatAdapters(core::FormatRegistry& registry) {
    using namespace bof3::assets::formats;
    constexpr auto kAbilities = [](ByteSpan bytes) { return ParseAbilities(bytes); };
    constexpr auto kShops = [](ByteSpan bytes) { return ParseShops(bytes); };
    constexpr auto kText = [](ByteSpan bytes) {
        return openbof::l10n::DecodeText(openbof::l10n::TextEncoding::Message, bytes);
    };

    RegisterFormat<ParseEmi>(registry, kFormatBof3Emi);
    RegisterFormat<ParseArea>(registry, kFormatBof3AreaMap);
    RegisterFormat<ParseCells>(registry, kFormatBof3Cells);
    RegisterFormat<DecodeTim>(registry, kFormatBof3Texture);
    RegisterFormat<ParseSprite, ParsePackedSprite>(registry, kFormatBof3Sprite);
    RegisterFormat<kAbilities, kShops, ParseEncounters, ParseActors>(registry, kFormatBof3Table);
    RegisterFormat<ParseMessages, kText>(registry, kFormatBof3Text);
    RegisterFormat<ParseScript>(registry, kFormatBof3Script);
    RegisterFormat<ParseVabHeader>(registry, kFormatBof3Vab);
    RegisterFormat<ParseSep>(registry, kFormatBof3Sep);
    RegisterFormat<ParseXa>(registry, kFormatBof3Xa);
}

Expected<CookedAreaSummary, Str> StreamAndCookAreaAsync(const DiscSource& disc, StrView emi_path, core::JobSystem& jobs,
                                                        StrView cache_dir) {
    std::filesystem::path cache_file;
    if (!cache_dir.empty()) {
        Str safe_name(emi_path);
        for (char& ch : safe_name) {
            if (ch == '/' || ch == '\\') ch = '_';
        }
        cache_file = core::PathFromUtf8(cache_dir) / core::PathFromUtf8(safe_name + ".summary");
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
    disc.ReadFileAsync(emi_path, jobs, [&](Expected<std::vector<byte>, Str> res) { prom.set_value(std::move(res)); });

    auto raw_emi = fut.get();
    if (!raw_emi) return std::unexpected(raw_emi.error());

    CookedAreaSummary summary{};
    summary.emi_path = Str(emi_path);
    try {
        const auto archive = bof3::assets::formats::ParseEmi(*raw_emi);
        summary.emi_entry_count = archive.entries.size();
        constexpr usize kMinAreaEntryBytes = 64u;
        for (const auto& entry : archive.entries) {
            if (entry.payload.size() < kMinAreaEntryBytes) continue;
            try {
                const auto map = bof3::assets::formats::ParseArea(entry.payload);
                const auto& layout = map.Layout();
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
        return std::unexpected(Str("ParseEmi failed: ") + e.what());
    }

    if (!cache_file.empty()) {
        std::filesystem::create_directories(cache_file.parent_path());
        std::ofstream out(cache_file);
        out << summary.emi_entry_count << ' ' << summary.map_width << ' ' << summary.map_height << ' '
            << summary.tile_count << ' ' << summary.cell_count << ' ' << (summary.has_area_map ? 1u : 0u) << '\n';
    }
    return summary;
}

AudioSynthNode MakeSpuSynthNode(SpuSynthState* state) noexcept {
    AudioSynthNode node{};
    node.abi_version = ENGINE_AUDIO_SYNTH_ABI_VERSION;
    node.struct_size = static_cast<u32>(sizeof(AudioSynthNode));
    node.node_id = "bof3.spu_synth";
    node.userdata = state;
    node.render_fn = &SpuSynthRender;
    return node;
}

} // namespace bof3::assets::import
