#include <engine/client/ui/overlay_host.hpp>
#include <engine/client/ui/ui.hpp>
#include <engine/client/ui/ui_assets.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/format/codecs.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/overlay.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/core/vfs/text.hpp>
#include <engine/platform/system_fonts.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <limits>
#include <set>
#include <utility>

namespace client {
namespace {
using namespace core;
const usize kMaxUiBytes = GetSemanticNamespaceSpec(SemanticNamespace::Sprites).max_asset_bytes;

constexpr u32 kMaxScale = 4;
constexpr u32 kMaxExtent = kDefaultMaxImageDimension;

template <typename Accept> bool Select(io::Vfs files, Span<const SemanticCandidate> candidates, Accept accept) {
    while (auto hit = ResolveSemanticPath(files, candidates)) {
        const auto slots = files.Mounts();
        const auto owner = std::ranges::find(slots, hit->mount_id, &io::Vfs::Slot::id);
        if (owner == slots.end()) return false;
        for (const auto& candidate : candidates) {
            const auto resolved = files.Resolve(candidate.path);
            if (!resolved || resolved->mount != owner->id || resolved->info.directory) continue;
            auto raw = io::ReadBoundedFromMount(*owner->provider, candidate.path, kMaxUiBytes, resolved->info.size);
            if (raw && accept(candidate.path, *raw, owner->priority)) return true;
        }
        if (!files.Remove(hit->mount_id)) return false;
    }
    return false;
}

struct Region {
    u32 width{}, height{}, x{}, y{};
    Str page;
};

u32 Dimension(const toml::Table& table, StrView key) {
    const auto n = table.GetI64(key).value_or(0);
    return n > 0 && std::cmp_less_equal(n, kMaxExtent) ? static_cast<u32>(n) : 0u;
}

Region Layout(const toml::Table& layout, StrView name) {
    const auto* entry = layout.GetTable(name);
    if (!entry) return {};
    const auto page = entry->GetString("page").value_or("");
    return {Dimension(*entry, "width"), Dimension(*entry, "height"), Dimension(*entry, "x"), Dimension(*entry, "y"),
            Str{page}};
}

u32 Scale(const DecodedImage& image, u32 width, u32 height) {
    for (const u32 scale : {1u, 2u, kMaxScale}) {
        if (image.width == width * scale && image.height == height * scale) return scale;
    }
    return 0;
}

void AppendImages(std::vector<SemanticCandidate>& candidates, StrView stem) {
    for (const StrView ext : GetSemanticNamespaceSpec(SemanticNamespace::Textures).extensions)
        candidates.push_back({Str{stem} + Str{ext}, ext});
}

constexpr i64 kMissing = std::numeric_limits<i64>::min();
struct Sheet {
    DecodedImage pixels;
    u32 scale{};
    i64 priority = kMissing;
};

Sheet Crop(const Sheet& page, const Region& slot) {
    if (!page.scale || !slot.width || !slot.height || (slot.x + slot.width) * page.scale > page.pixels.width ||
        (slot.y + slot.height) * page.scale > page.pixels.height)
        return {};
    const auto w = slot.width * page.scale;
    const auto h = slot.height * page.scale;
    const auto stride = page.pixels.width * kRgbaChannels;
    const auto row = w * kRgbaChannels;
    const auto offset = (slot.y * stride + slot.x * kRgbaChannels) * page.scale;
    DecodedImage pixels{.width = w, .height = h, .rgba8 = std::vector<byte>(row * h)};
    for (u32 y = 0; y < h; ++y)
        std::memcpy(pixels.rgba8.data() + y * row, page.pixels.rgba8.data() + offset + y * stride, row);
    return {std::move(pixels), page.scale, page.priority};
}

constexpr std::array<StrView, 4> kRoots{"ui", "ui/chrome", "assets/sprites/ui", "assets/textures/ui"};

Expected<DecodedImage, AssetError> DecodeSheet(StrView path, ByteSpan bytes) {
    if (!path.ends_with(".ktx2")) return DecodeImage(bytes);
    auto header = detail::DecodeKtx2Levels(bytes);
    if (!header || header->rgba8_level0.empty()) return std::unexpected(AssetError::DecodeFailed);
    return DecodedImage{
        .width = header->pixel_width, .height = header->pixel_height, .rgba8 = std::move(header->rgba8_level0)};
}

Sheet ReadSheet(const io::Vfs& files, StrView name, const Region& slot, u32 chrome_width = 0) {
    std::vector<SemanticCandidate> paths;
    for (const auto root : kRoots) AppendImages(paths, Str{root} + "/" + Str{name});
    if (name == "font_page" || name == "battle_status") AppendImages(paths, "assets/textures/font-ui");
    Sheet sheet{};
    Select(files, paths, [&](StrView path, std::vector<byte>& raw, i64 priority) {
        auto image = DecodeSheet(path, raw);
        if (!image) return false;
        u32 scale = slot.width && slot.height ? Scale(*image, slot.width, slot.height) : 1u;
        if (!scale && chrome_width && chrome_width < slot.width) scale = Scale(*image, chrome_width, slot.height);
        if (!scale) return false;
        sheet = {std::move(*image), scale, priority};
        return true;
    });
    return sheet;
}

void Publish(StrView name, const Sheet& sheet, std::vector<io::NamedBytes>& output) {
    if (!sheet.scale) return;
    const auto& image = sheet.pixels;
    auto png = EncodePNG(image.width, image.height, image.rgba8);
    if (!png) return;
    const Str target = "ui/resolved/" + Str{name};
    output.push_back({target + ".image", std::move(*png)});
    output.push_back({target + ".scale", {static_cast<byte>(sheet.scale)}});
}

void Blit(Sheet& dest, const Sheet& src, u32 x, u32 y) {
    const auto ratio = dest.scale / src.scale;
    for (usize j = 0; j < src.pixels.height * ratio; ++j) {
        for (usize i = 0; i < src.pixels.width * ratio; ++i) {
            const auto from = (j / ratio * src.pixels.width + i / ratio) * kRgbaChannels;
            const auto to = ((y * dest.scale + j) * dest.pixels.width + x * dest.scale + i) * kRgbaChannels;
            std::memcpy(dest.pixels.rgba8.data() + to, src.pixels.rgba8.data() + from, kRgbaChannels);
        }
    }
}

bool EnsureScale(Sheet& sheet, const Region& slot, u32 scale) {
    if (sheet.scale >= scale) return true;
    const auto width = slot.width * scale;
    const auto height = slot.height * scale;
    if (!ImageDimensionsAllowed(width, height)) return false;
    Sheet next{{.width = width, .height = height, .rgba8 = std::vector<byte>(width * height * kRgbaChannels)},
               scale,
               sheet.priority};
    if (sheet.scale) Blit(next, sheet, 0, 0);
    sheet = std::move(next);
    return true;
}

std::set<u32> IconIndices(const io::Vfs& files, StrView prefix, u32 count) {
    std::set<u32> indices;
    for (auto root : kRoots) {
        const auto entries = files.List(Str{root} + "/" + Str{prefix});
        if (!entries) continue;
        for (const auto& entry : *entries) {
            const auto dot = entry.name.rfind('.');
            if (entry.directory || dot == Str::npos) continue;
            const auto* begin = entry.name.data();
            u32 index{};
            const auto parsed = std::from_chars(begin, begin + dot, index);
            if (parsed.ec == std::errc{} && parsed.ptr == begin + dot && index < count) indices.insert(index);
        }
    }
    return indices;
}

void ComposeIcons(const io::Vfs& files, const toml::Table& entry, const Region& slot, Sheet& sheet,
                  std::vector<io::NamedBytes>& output) {
    const auto group = entry.GetString("icons");
    const auto w = Dimension(entry, "cell_width");
    const auto h = Dimension(entry, "cell_height");
    if (!group || !w || !h || !IsSafeConfinedRelativeRef(*group)) return;
    const auto columns = slot.width / w;
    const auto rows = slot.height / h;
    if (!columns || !rows) return;
    const Str prefix = "icons/" + Str{*group};
    for (const auto i : IconIndices(files, prefix, columns * rows)) {
        const Str name = prefix + "/" + IntToStr(i);
        auto cell = ReadSheet(files, name, Region{.width = w, .height = h, .page = {}});
        const auto x = (i % columns) * w;
        const auto y = (i / columns) * h;
        if (!cell.scale || cell.priority < sheet.priority)
            cell = Crop(sheet, {.width = w, .height = h, .x = x, .y = y, .page = {}});
        else if (EnsureScale(sheet, slot, cell.scale))
            Blit(sheet, cell, x, y);
        Publish(name, cell, output);
    }
}

void DrawGlyph(DecodedImage& image, const GlyphBitmap& glyph, u32 x, u32 y, u32 w, u32 h, u32 baseline) {
    const auto dx = (static_cast<i32>(w) - static_cast<i32>(glyph.width)) / 2;
    const auto dy = static_cast<i32>(baseline) - glyph.top;
    for (u32 row = 0; row < h; ++row) {
        for (u32 col = 0; col < w; ++col) {
            const auto sx = col - static_cast<u32>(dx);
            const auto sy = row - static_cast<u32>(dy);
            const auto alpha = sx < glyph.width && sy < glyph.height ? glyph.coverage[sy * glyph.width + sx] : 0;
            auto* pixel = image.rgba8.data() + ((y + row) * image.width + x + col) * kRgbaChannels;
            std::fill_n(pixel, kRgbaChannels - 1, byte{std::numeric_limits<u8>::max()});
            pixel[kRgbaChannels - 1] = static_cast<byte>(alpha);
        }
    }
}

void ComposeType(const toml::Table& entry, const Region& slot, Sheet& sheet, const FontBytes& face) {
    const auto chars = entry.GetString("glyphs");
    const auto w = Dimension(entry, "cell_width");
    const auto h = Dimension(entry, "cell_height");
    const auto columns = Dimension(entry, "columns");
    const auto top = Dimension(entry, "top");
    if (!chars || !face || !w || !h || !columns || columns * w > slot.width || top >= slot.height) return;
    TextShaper shaper;
    if (!shaper.LoadFace(face, h * kMaxScale) || !EnsureScale(sheet, slot, kMaxScale)) return;
    const u32 baseline = Dimension(entry, "baseline") * sheet.scale;
    for (usize i = 0, offset = 0; offset < chars->size(); ++i) {
        const auto row = static_cast<u32>(i / columns);
        if (row >= (slot.height - top) / h) break;
        const auto first = offset;
        if (DecodeUtf8Next(*chars, offset) == ' ') continue;
        auto run = shaper.ShapeUtf8(chars->substr(first, offset - first));
        if (run.glyphs.empty() || !run.glyphs.front().glyph_id) continue;
        if (auto glyph = shaper.RasterizeGlyph(run.glyphs.front().glyph_id))
            DrawGlyph(sheet.pixels, *glyph, static_cast<u32>(i % columns) * w * sheet.scale,
                      (top + row * h) * sheet.scale, w * sheet.scale, h * sheet.scale, baseline);
    }
}

FontBytes ReadUiFont(const io::Vfs& files, StrView name, i64& rank) {
    std::vector<SemanticCandidate> candidates;
    for (const StrView root : {"fonts/", "assets/fonts/"}) {
        for (const StrView ext : {".ttf", ".otf", ".ttc"})
            candidates.push_back({Str{root} + Str{name} + Str{ext}, ext});
    }
    if (auto list = files.List("assets/fonts")) {
        std::ranges::sort(*list, {}, &io::DirEntry::name);
        for (const auto& entry : *list) {
            if (entry.directory) continue;
            const auto& file = entry.name;
            const bool bold = file.contains("bold") || file.contains("Bold");
            if (bold != (name == "ui_bold")) continue;
            for (const StrView ext : {".ttf", ".otf", ".ttc"})
                if (file.ends_with(ext)) candidates.push_back({"assets/fonts/" + file, ext});
        }
    }
    FontBytes result;
    Select(files, candidates, [&](StrView, std::vector<byte>& raw, i64 priority) {
        TextShaper probe;
        auto bytes = std::make_shared<const std::vector<byte>>(std::move(raw));
        if (!probe.LoadFace(bytes)) return false;
        rank = priority;
        result = std::move(bytes);
        return true;
    });
    return result;
}

void MountFontOverride(io::Vfs& files, StrView font) {
    if (font.empty()) return;
    auto bytes = platform::ReadFontBytes(font);
    if (!bytes && IsSafeConfinedRelativeRef(font)) {
        if (const auto raw = io::ReadText(files, font, kMaxUiBytes)) {
            const auto view = std::as_bytes(std::span{*raw});
            bytes = std::make_shared<const std::vector<byte>>(view.begin(), view.end());
        }
    }
    if (bytes) {
        if (auto top = io::MakeMemoryMount({{"fonts/ui.ttf", *bytes}})) files.Add(*top);
    }
}

UiFonts ResolveFonts(io::Vfs files, StrView font, i64& rank) {
    MountFontOverride(files, font);
    UiFonts result{};
    i64 bold_rank{};
    result.regular = ReadUiFont(files, "ui", rank);
    result.bold = ReadUiFont(files, "ui_bold", bold_rank);
    result.overridden = result.regular != nullptr;
    const auto paths = platform::DefaultSystemFontPaths();
    Str primary;
    for (const auto& path : paths.primary) {
        if (result.regular) break;
        TextShaper probe;
        if (auto bytes = platform::ReadFontBytes(path); probe.LoadFace(bytes)) {
            result.regular = std::move(bytes);
            primary = path;
        }
    }
    for (const auto& path : paths.fallbacks) {
        if (path == primary) continue;
        if (auto bytes = platform::ReadFontBytes(path)) result.fallbacks.push_back(std::move(bytes));
    }
    return result;
}
} // namespace

FontBytes ResolveFontReference(StrView path, const OverlayFileLoader& loader) {
    Str raw;
    if (loader.read && loader.read(loader.ctx, path, raw)) {
        const auto bytes = std::as_bytes(std::span{raw});
        return std::make_shared<const std::vector<byte>>(bytes.begin(), bytes.end());
    }
    return platform::ReadFontBytes(path);
}

namespace {
std::set<Str> SlotNames(const io::Vfs& files, const toml::Table& layout) {
    std::set<Str> names;
    for (const auto& [key, value] : layout.entries) {
        if (value.IsTable() && IsSafeConfinedRelativeRef(key) && !key.contains('/')) names.insert(key);
    }
    const auto extensions = GetSemanticNamespaceSpec(SemanticNamespace::Sprites).extensions;
    for (const auto dir : kRoots) {
        const auto list = files.List(dir);
        if (!list) continue;
        for (const auto& entry : *list) {
            const auto dot = entry.name.rfind('.');
            if (entry.directory || dot == Str::npos) continue;
            if (std::ranges::contains(extensions, StrView{entry.name}.substr(dot)))
                names.insert(entry.name.substr(0, dot));
        }
    }
    return names;
}

Sheet SelectRegion(const io::Vfs& files, StrView name, const Region& slot, const Sheet& page, u32 chrome_width) {
    auto direct = ReadSheet(files, name, slot, chrome_width);
    if (direct.priority >= page.priority && direct.pixels.width == slot.width * direct.scale) return direct;
    if (!slot.width || !slot.height) return direct;
    auto region = Crop(page, slot);
    if (direct.priority < region.priority || !direct.scale) return region;
    if (!EnsureScale(region, slot, direct.scale)) return {};
    Blit(region, direct, 0, 0);
    region.priority = direct.priority;
    return region;
}

Sheet Cooked(const io::Vfs& files, StrView name) {
    const auto path = "legacy-cooked/ui/chrome/" + Str{name} + ".png";
    const auto raw = io::ReadText(files, path, kMaxUiBytes);
    if (!raw) return {};
    auto image = DecodeImage(std::as_bytes(std::span{*raw}));
    if (!image) return {};
    return {std::move(*image), 1, kMissing};
}

void TintRows(Sheet& target, const Sheet& glyphs, const Sheet& ink, u32 style, u32 y) {
    if (!glyphs.scale || !target.scale || style >= ink.pixels.width || !ink.pixels.height ||
        glyphs.pixels.width / glyphs.scale > target.pixels.width / target.scale ||
        y + glyphs.pixels.height / glyphs.scale > target.pixels.height / target.scale)
        return;
    Blit(target, glyphs, 0, y);
    const auto* rgb = ink.pixels.rgba8.data() + style * kRgbaChannels;
    const auto ratio = target.scale / glyphs.scale;
    for (u32 row = 0; row < glyphs.pixels.height * ratio; ++row) {
        auto* pixel = target.pixels.rgba8.data() + (y * target.scale + row) * target.pixels.width * kRgbaChannels;
        for (u32 col = 0; col < glyphs.pixels.width * ratio; ++col, pixel += kRgbaChannels)
            std::copy_n(rgb, kRgbaChannels - 1, pixel);
    }
}

struct TextBands {
    Region slot;
    u32 stride;
    Sheet target, ink;
    void Apply(const toml::Table& entry, const Region& source, Sheet& sheet) {
        const auto top = Dimension(entry, "top");
        const auto bottom = Dimension(entry, "bottom");
        if (!sheet.scale || top >= source.height || (bottom && bottom <= top)) return;
        const auto glyphs = Crop(
            sheet, {.width = source.width, .height = (bottom ? bottom : source.height) - top, .y = top, .page = {}});
        if (!glyphs.scale) return;
        if (entry.find("muted_top"))
            TintRows(sheet, glyphs, ink, Dimension(entry, "muted_style"), Dimension(entry, "muted_top"));
        if (!stride || !target.scale || target.priority > sheet.priority || !entry.find("band_y") ||
            !EnsureScale(target, slot, sheet.scale))
            return;
        for (u32 i = 0; i < ink.pixels.width; ++i)
            TintRows(target, glyphs, ink, i, Dimension(entry, "band_y") + i * stride);
    }
};
} // namespace

UiAssets ResolveUiAssets(const io::Vfs& files, StrView font, bool vanilla) {
    UiAssets result{};
    i64 rank = kMissing;
    result.fonts = vanilla ? ResolveFonts({}, {}, rank) : ResolveFonts(files, font, rank);
    if (vanilla) return result;
    std::vector<io::NamedBytes> output;
    toml::Table layout;
    if (auto text = io::ReadText(files, "ui/atlas.toml", kMaxUiBytes)) {
        if (auto parsed = toml::ParseText(*text)) layout = std::move(*parsed);
    }
    const auto page = ReadSheet(files, "font_page", Layout(layout, "font_page"));
    if (page.scale) Publish("font_page", page, output);
    const auto* status = layout.GetTable("battle_status");
    TextBands bands{Layout(layout, "battle_status"), status ? Dimension(*status, "band_height") : 0, {}, {}};
    bands.target = ReadSheet(files, "battle_status", bands.slot);
    if (status && (page.scale || result.fonts.overridden)) {
        bands.ink = Cooked(files, "text_ink");
        if (!bands.target.scale && bands.ink.scale) {
            auto base = Cooked(files, "battle_status");
            if (Scale(base.pixels, bands.slot.width, bands.slot.height) == 1) bands.target = std::move(base);
        }
    }
    for (const auto& name : SlotNames(files, layout)) {
        if (name == "font_page" || name == "battle_status") continue;
        const auto slot = Layout(layout, name);
        const auto* entry = layout.GetTable(name);
        const auto chrome_width = entry ? Dimension(*entry, "chrome_columns") * Dimension(*entry, "cell_width") : 0u;
        auto sheet = slot.page == "font_page" ? SelectRegion(files, name, slot, page, chrome_width)
                                              : ReadSheet(files, name, slot);
        if (entry) {
            ComposeIcons(files, *entry, slot, sheet, output);
            if (entry->find("glyphs") && result.fonts.overridden && rank >= sheet.priority) {
                ComposeType(*entry, slot, sheet, result.fonts.regular);
                sheet.priority = rank;
            }
            if (entry->find("glyphs")) bands.Apply(*entry, slot, sheet);
        }
        Publish(name, sheet, output);
    }
    Publish("battle_status", bands.target, output);
    if (!output.empty()) result.images = io::MakeMemoryMount(std::move(output)).value_or(nullptr);
    return result;
}

} // namespace client
