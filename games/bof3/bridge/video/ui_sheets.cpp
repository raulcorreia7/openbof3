#include <engine/core/asset_store.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/quad_geometry.hpp>
#include <engine/core/toml/toml.hpp>

#include "games/bof3/bridge/video/scene_emitter.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace bof3::bridge {
namespace {
using namespace ::core;
constexpr auto kMaxExtent = kDefaultMaxImageDimension;
std::vector<byte> ReadAsset(sdk::HostServices host, const Str& path) {
    sdk::FileStat stat{};
    const auto files = host.VFS();
    if (!files.StatFile(path.c_str(), &stat) || !stat.exists || !stat.size || !std::in_range<usize>(stat.size))
        return {};
    std::vector<byte> bytes(static_cast<usize>(stat.size));
    usize count{};
    if (!files.ReadFile(path.c_str(), reinterpret_cast<u8*>(bytes.data()), bytes.size(), &count) ||
        count != bytes.size())
        return {};
    return bytes;
}

std::vector<u16> Selectors(const toml::Table& entry, StrView key) {
    std::vector<u16> values;
    if (const auto* array = entry.GetArray(key)) {
        for (const auto& value : *array) {
            if (auto v = value.AsI64(); v && std::in_range<u16>(*v)) values.push_back(static_cast<u16>(*v));
        }
    }
    return values;
}

std::vector<sdk::Float3> ReadInk(sdk::HostServices host) {
    const auto raw = ReadAsset(host, "legacy-cooked/ui/chrome/text_ink.png");
    if (raw.empty()) return {};
    const auto image = DecodeImage(raw);
    if (!image || image->height != 1u) return {};
    std::vector<sdk::Float3> colors;
    constexpr auto kChannel = [](byte b) { return static_cast<f32>(b) / std::numeric_limits<u8>::max(); };
    for (usize i = 0; i < image->rgba8.size(); i += kRgbaChannels) {
        const auto* p = image->rgba8.data() + i;
        colors.push_back({kChannel(p[0]), kChannel(p[1]), kChannel(p[2])});
    }
    return colors;
}

std::vector<bool> Coverage(const DecodedImage& image, u32 width, u32 height, u32 cw, u32 ch) {
    const auto scale = image.width / width;
    const auto cols = (width + cw - 1) / cw;
    std::vector<bool> cells(cols * ((height + ch - 1) / ch));
    for (u32 y = 0; y < height * scale; ++y) {
        for (u32 x = 0; x < width * scale; ++x) {
            if (image.rgba8[(y * image.width + x + 1) * kRgbaChannels - 1] != byte{})
                cells[(y / scale / ch) * cols + x / scale / cw] = true;
        }
    }
    return cells;
}
} // namespace

void SceneEmitter::LoadUi(const sdk::HostServiceTable& services) {
    m_ui_loaded = true;
    const sdk::HostServices host{&services};
    const auto bytes = ReadAsset(host, "ui/atlas.toml");
    if (bytes.empty()) return;
    const auto layout = toml::ParseText({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    if (!layout) return;
    const auto ink = ReadInk(host);
    for (const auto& [name, value] : layout->entries) {
        const auto* entry = value.AsTable();
        if (!entry || !entry->GetArray("sources") || !IsSafeConfinedRelativeRef(name)) continue;
        const auto dim = [&](StrView key, u32 fallback = 0u) {
            auto n = entry->GetI64(key).value_or(fallback);
            return n >= 0 && std::cmp_less_equal(n, kMaxExtent) ? static_cast<u32>(n) : 0u;
        };
        const auto w = dim("width");
        const auto h = dim("height");
        const auto cw = dim("cell_width", w);
        const auto ch = dim("cell_height", h);
        if (!w || !h || !cw || !ch) continue;
        const Str path = "ui/resolved/" + name + ".image";
        const auto raw = ReadAsset(host, path);
        if (raw.empty()) continue;
        const auto image = DecodeImage(raw, {.max_dimension = kMaxExtent});
        if (!image || image->width % w || image->height % h || image->width / w != image->height / h) continue;
        const auto id = HashStr64(path);
        if (!host.Render().UploadTexture({id, image->width, image->height,
                                          reinterpret_cast<const u8*>(image->rgba8.data()), image->rgba8.size(), true,
                                          sdk::kTextureFormatRGBA8, 0u}))
            continue;
        m_ui.push_back({id, dim("x"), dim("y"), w, h, dim("top"), dim("bottom", h), cw, ch,
                        Selectors(*entry, "sources"), Selectors(*entry, "palettes"), Coverage(*image, w, h, cw, ch),
                        entry->GetString("glyphs") ? ink : std::vector<sdk::Float3>{}});
    }
}

bool SceneEmitter::UiSheet::Matches(const RecordedPrim& prim, const RecordedVertex& a, const RecordedVertex& b) const {
    if (!std::ranges::contains(sources, prim.tpage) || !std::ranges::contains(palettes, prim.clut)) return false;
    const auto left = std::min(a.u, b.u);
    const auto upper = std::min(a.v, b.v);
    if (left < x || upper < y + top || left >= x + width || upper >= y + height || std::max(a.u, b.u) > x + width ||
        std::max(a.v, b.v) > y + std::min(height, bottom))
        return false;
    return occupied[(static_cast<u32>(upper) - y) / cell_height * ((width + cell_width - 1) / cell_width) +
                    (static_cast<u32>(left) - x) / cell_width];
}

sdk::Float3 SceneEmitter::UiSheet::Tint(u16 palette) const {
    if (!ink.empty()) {
        const auto index = static_cast<usize>(std::ranges::find(palettes, palette) - palettes.begin());
        if (index < ink.size()) return ink[index];
    }
    return {1, 1, 1};
}

sdk::Float2 SceneEmitter::UiSheet::Map(const RecordedVertex& vertex) const {
    return {(vertex.u - x) / width, (vertex.v - y) / height};
}

const SceneEmitter::UiSheet* SceneEmitter::FindUi(const DisplayPageBuffer& page, const RecordedPrim& prim) const {
    if (!prim.textured || prim.vertex_count != kQuadVertexCount) return nullptr;
    const auto* vertices = page.vertices.data() + prim.first_vertex;
    for (const auto& sheet : m_ui) {
        if (sheet.Matches(prim, vertices[0], vertices[kQuadVertexCount - 1])) return &sheet;
    }
    return nullptr;
}
} // namespace bof3::bridge
