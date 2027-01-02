#include <bof3/view/scene_presentation.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/text.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <ranges>

namespace bof3::visuals {
namespace {
using ::core::f64;
using Result = ::core::Expected<void, Str>;
using Table = ::core::toml::Table;

struct PresentationLoader {
    AssetLayer layer;
    Presentation& assets;
    const AssetVisitor& visit;

    [[nodiscard]] static bool Color(const Table& doc, StrView name, Opt<sdk::ColorRGBA>& target) {
        constexpr usize kRgbChannels = 3u;
        if (!doc.find(name)) return true;
        const auto* rgb = doc.GetArray(name);
        if (!rgb || rgb->size() != kRgbChannels) return false;
        std::array<f32, kRgbChannels> color{};
        for (usize i = 0; i < color.size(); ++i) {
            const auto channel = (*rgb)[i].AsF64().value_or(-1);
            if (!std::isfinite(channel) || channel < 0 || channel > 1) return false;
            color[i] = static_cast<f32>(channel);
        }
        target = sdk::ColorRGBA{color[0], color[1], color[2], 1.0f};
        return true;
    }

    [[nodiscard]] Result Lighting(StrView id, const Table& root) const {
        if (id.starts_with("area_")) id.remove_prefix(StrView{"area_"}.size());
        auto area = ::core::ParseIntegerExact<u32>(id);
        if (!area) return std::unexpected("Invalid lighting area " + Str{id});
        const auto* section = root.GetTable("atmosphere");
        const auto& doc = section ? *section : root;
        auto& lights = assets.lighting[*area];
        if (!Color(doc, "ambient_color", lights.ambient) || !Color(doc, "key_color", lights.key))
            return std::unexpected(Str{"Invalid lighting color"});
        if (doc.find("time_of_day")) {
            const auto time = doc.GetF64("time_of_day").value_or(-1);
            if (!std::isfinite(time) || time < 0 || time > 1) return std::unexpected(Str{"Invalid time of day"});
            lights.time = static_cast<f32>(time);
        }
        return {};
    }

    static bool ReadCoefficient(StrView& text, f32& channel) {
        f32 coefficient{};
        const auto* first = text.data();
        const auto* end = first + text.size();
        auto parsed = std::from_chars(first, end, coefficient);
        if (parsed.ec != std::errc{} || !std::isfinite(coefficient) || coefficient < 0 || coefficient > 1) return false;
        channel *= coefficient;
        text.remove_prefix(static_cast<usize>(parsed.ptr - text.data()));
        return true;
    }

    [[nodiscard]] static bool ReadTint(StrView text, sdk::ColorRGBA& color) {
        const auto consume = [&](StrView token) {
            text = ::core::TrimAscii(text);
            if (!text.starts_with(token)) return false;
            text.remove_prefix(token.size());
            return true;
        };
        for (const StrView token : {"float3", "tint(float3 color)", "{", "return", "color", "*", "float3("}) {
            if (!consume(token)) return false;
        }
        for (auto* channel : {&color.r, &color.g, &color.b}) {
            if (channel != &color.r && !consume(",")) return false;
            consume("");
            if (!ReadCoefficient(text, *channel)) return false;
        }
        return consume(");") && consume("}") && consume("") && text.empty();
    }

    // Only a constant, non-amplifying Slang color transform is allowed. Fold it
    // into the light at load time. No imports, resources or executable pack code.
    [[nodiscard]] bool Tint(StrView path, sdk::ColorRGBA& color) const {
        if (!path.starts_with("assets/shaders/") || !path.ends_with(".slang") || io::NormalizePath(path) != path)
            return false;
        const auto source = io::ReadText(layer.pack, path, ::core::kBytesPerKiB);
        return source && ReadTint(*source, color);
    }

    [[nodiscard]] Result Spell(StrView id, const Table& doc) const {
        if (id.starts_with("ability_")) id.remove_prefix(StrView{"ability_"}.size());
        const auto spell = ::core::ParseIntegerExact<u32>(id);
        if (!spell || *spell >= visuals::kSpellVisualRecipes.size()) return std::unexpected("Invalid spell " + Str{id});
        if (assets.spells.empty()) assets.spells.assign(kSpellVisualRecipes.begin(), kSpellVisualRecipes.end());
        auto& recipe = assets.spells[*spell];
        constexpr f64 kAccentCap = 0.18;
        constexpr f64 kAdditiveLimit = 0.11;
        constexpr f64 kBloomThreshold = 0.92;
        constexpr f64 kFlashesPerSecond = 3;
        const auto valid = [&](StrView key, f64 lo, f64 hi) {
            const auto value = doc.GetF64(key).value_or(-1);
            return !doc.find(key) || (value >= lo && value <= hi);
        };
        if (!valid("flashes_per_second", 0, kFlashesPerSecond) || !valid("spellAccentCap", 0, kAccentCap) ||
            !valid("battleAdditiveLimit", 0, kAdditiveLimit) || !valid("bloomThreshold", kBloomThreshold, 1) ||
            !valid("intensity", 0, kAccentCap) || !valid("radius_vh", 0, 1))
            return std::unexpected(Str{"Spell exceeds presentation limits"});
        Opt<sdk::ColorRGBA> color;
        if (!Color(doc, "color", color)) return std::unexpected(Str{"Invalid spell color"});
        recipe.color = color.value_or(recipe.color);
        if (doc.find("shader") && !Tint(doc.GetString("shader").value_or(""), recipe.color))
            return std::unexpected(Str{"Invalid spell tint shader"});
        const auto motif = doc.GetI64("motif_id").value_or(recipe.motif_id);
        if (!std::ranges::contains(visuals::kSpellVisualRecipes, motif, &visuals::SpellVisualRecipe::motif_id) ||
            std::cmp_equal(motif, visuals::kReservedSpellMotif))
            return std::unexpected(Str{"Unknown spell motif"});
        recipe.motif_id = static_cast<u8>(motif);
        recipe.radius_vh = static_cast<f32>(doc.GetF64("radius_vh").value_or(recipe.radius_vh));
        recipe.intensity = static_cast<f32>(std::min(doc.GetF64("intensity").value_or(recipe.intensity),
                                                     doc.GetF64("spellAccentCap").value_or(kAccentCap)));
        return {};
    }

    Result Read(StrView path) const {
        const auto stem = [&](StrView folder, StrView suffix) -> StrView {
            if (!path.starts_with(folder) || !path.ends_with(suffix) || path.size() <= folder.size() + suffix.size())
                return {};
            return path.substr(folder.size(), path.size() - folder.size() - suffix.size());
        };
        const auto light = stem("assets/lighting/", ".toml");
        const auto spell = stem("assets/spells/", ".vfx.toml");
        if (!light.empty() || !spell.empty()) {
            auto text = io::ReadText(layer.pack, path, ::core::kBytesPerMiB);
            if (!text) return std::unexpected("Cannot read " + Str{path});
            auto doc = ::core::toml::ParseText(*text);
            if (!doc) return std::unexpected("Invalid " + Str{path});
            return light.empty() ? Spell(spell, *doc) : Lighting(light, *doc);
        }
        if (visit) return visit(layer, path);
        return {};
    }
};

Result ReadInventory(const PresentationLoader& loader, StrView paths) {
    for (const auto line : std::views::split(paths, '\n')) {
        if (line.empty()) continue;
        const StrView path{line.begin(), line.end()};
        if (!path.starts_with("assets/") || io::NormalizePath(path) != path)
            return std::unexpected("Invalid asset path in " + Str{loader.layer.prefix});
        if (auto result = loader.Read(path); !result)
            return std::unexpected(Str{loader.layer.prefix} + ": " + result.error());
    }
    return {};
}

Result ReadLayer(Presentation& assets, const sdk::HostServiceTable* services, const Str& prefix,
                 const AssetVisitor& visit) {
    auto pack = sim::OpenScriptPack(services, prefix);
    if (!pack) return std::unexpected("Cannot open field pack " + prefix);
    auto index = io::ReadText(*pack, ".assets", ::core::kBytesPerMiB);
    if (!index && index.error() == io::VfsError::NotFound) return {};
    if (!index) return std::unexpected("Cannot read asset inventory in " + prefix);
    ::core::SemanticVfs vfs;
    vfs.AddMount(pack, 0, prefix);
    const PresentationLoader loader{{*pack, vfs, prefix}, assets, visit};
    return ReadInventory(loader, *index);
}
} // namespace

::core::Expected<Presentation, Str> LoadPresentation(const sdk::HostServiceTable* services,
                                                     ::core::Span<const Str> entries, const AssetVisitor& visit) {
    Presentation assets;
    for (const auto& prefix : entries) {
        if (auto result = ReadLayer(assets, services, prefix, visit); !result) return std::unexpected(result.error());
    }
    return assets;
}
} // namespace bof3::visuals
