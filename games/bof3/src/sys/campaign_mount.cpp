#include <bof3/types.hpp>

#include "campaign_mount_internal.hpp"
#include "campaign_pack.hpp"

#include <string_view>
#include <toml++/toml.hpp>
#include <utility>

namespace bof3::campaign_detail {
namespace {

using namespace openbof;
using namespace openbof::modding;

bool is_allowed_enhanced_entry(std::string_view name) noexcept {
    return name == "mod.toml" || name == "media" || name == "textures.toml" || name == "profile.toml";
}

std::string validate_display_rendering(const toml::table& rendering) {
    const auto geometry = rendering.contains("precise_geometry");
    const auto interpolation = rendering.contains("motion_interpolation");
    const auto scale = rendering["texture_scale"].value_exact<std::string_view>();
    const auto policy = rendering["texture_policy"].value_exact<std::string_view>();
    if (rendering.size() != static_cast<usize>(2u + geometry + interpolation) || !scale || *scale != "4x" || !policy ||
        *policy != "all")
        return R"(expected display.rendering texture_scale = "4x" and texture_policy = "all")";
    if (geometry && !rendering["precise_geometry"].value_exact<bool>()) return "precise_geometry must be a boolean";
    if (interpolation && !rendering["motion_interpolation"].value_exact<std::string_view>())
        return "motion_interpolation must be a string";
    return {};
}

std::string validate_display_profile(std::string_view text) {
    toml::table profile;
    try {
        profile = toml::parse(text);
    } catch (const toml::parse_error& error) {
        return "malformed TOML: " + std::string(error.description());
    }
    auto* display = profile["display"].as_table();
    if (profile.size() != 2u || profile["schema_version"].value_exact<i64>() != 2 || !display)
        return "expected schema_version = 2 and display";
    auto* resolution = (*display)["resolution"].as_table();
    auto* rendering = (*display)["rendering"].as_table();
    if (display->size() != 2u || !resolution || !rendering) return "expected display.resolution and display.rendering";
    if (resolution->size() != 1u || (*resolution)["internal_res"].value_exact<i64>() != 4)
        return "expected display.resolution.internal_res = 4";
    return validate_display_rendering(*rendering);
}

struct EnhancedManifest {
    std::string id;
    bool selects_profile{};
};

bool valid_enhanced_strings(const toml::table& mod, bool has_description, bool has_profile) noexcept {
    const auto name = mod["name"].value_exact<std::string_view>();
    if (!name || name->empty()) return false;
    if (has_description && !mod["description"].value_exact<std::string_view>()) return false;
    if (!has_profile) return true;
    const auto profile = mod["profile"].value_exact<std::string_view>();
    return profile && *profile == "profile.toml";
}

std::expected<EnhancedManifest, std::string> validate_enhanced_manifest(const toml::table& mod, std::string_view stem,
                                                                        const std::string& fallback_error) {
    const auto id = mod["id"].value_exact<std::string>();
    const auto has_description = mod.contains("description");
    const auto has_profile = mod.contains("profile");
    const auto has_textures = mod.contains("textures");
    const auto fields =
        3u + static_cast<u32>(has_description) + static_cast<u32>(has_profile) + static_cast<u32>(has_textures);
    const auto valid_textures = !has_textures || mod["textures"].value_exact<bool>() == true;
    const auto selects_profile = !has_textures && has_profile;
    const bool valid_id = id && *id == stem && mod["api_version"].value_exact<i64>() == 1;
    if (mod.size() != fields || !valid_id || !valid_enhanced_strings(mod, has_description, has_profile) ||
        (!has_textures && !has_profile) || !valid_textures) {
        const auto* const label =
            selects_profile ? "invalid Enhanced v1 profile manifest: " : "invalid Enhanced v1 texture manifest: ";
        return std::unexpected(std::string(label) + fallback_error);
    }
    return EnhancedManifest{*id, selects_profile};
}

std::expected<MountedCampaign, std::string> mount_enhanced_pk4(PackageSource& source,
                                                               const std::string& fallback_error) {
    const auto error = std::unexpected(fallback_error);
    // Enhanced v1 archives use their filename as the package ID.
    std::string_view stem = source.filename;
    stem.remove_suffix(4);
    auto& archive = source.files;
    auto root = archive->list("");
    if (!root) return error;
    for (const auto& entry : *root) {
        // Never reinterpret an SDK pack with a broken pack.toml as an Enhanced archive.
        if (entry.name == "pack.toml" || !is_allowed_enhanced_entry(entry.name)) return error;
    }
    const auto text = io::read_text(*archive, "mod.toml", 65536);
    if (!text) return error;
    const auto manifest = validate_enhanced_manifest(toml::parse(*text), stem, fallback_error);
    if (!manifest) return std::unexpected(manifest.error());
    if (manifest->selects_profile) {
        const auto profile_text = io::read_text(*archive, "profile.toml", 65536);
        if (!profile_text)
            return std::unexpected("invalid Enhanced v1 display profile: expected profile.toml up to 64 KiB");
        if (auto problem = validate_display_profile(*profile_text); !problem.empty())
            return std::unexpected("invalid Enhanced v1 display profile: " + problem);
    }
    MountedCampaign result;
    result.enhanced = true;
    result.profile = manifest->selects_profile;
    result.mounted.package.manifest.id = manifest->id;
    result.mounted.package.manifest.version = {1, 0, 0};
    result.mounted.package.manifest.sdk_api_version = {1, 0, 0};
    result.mounted.assets = std::move(archive);
    return result;
}

std::expected<MountedCampaign, std::string> mount_campaign(std::string_view path) {
    auto source = open_package_source(path);
    if (!source) return std::unexpected(describe(source.error()));
    auto mounted = mount_package(source->files);
    if (mounted) return MountedCampaign{std::move(*mounted), false};
    const auto fallback = describe(mounted.error());
    if (source->directory || !source->filename.ends_with(".pk4")) return std::unexpected(fallback);
    return mount_enhanced_pk4(*source, fallback);
}

std::expected<bool, std::string> inspect_dialogue_file(const MountedPackage& mounted) {
    const auto story = mounted.assets->stat(dialogue_story_path);
    if (!story && story.error() != io::vfs_error::not_found) {
        return std::unexpected(mounted.package.manifest.id +
                               ": cannot inspect dialogue.toml: " + std::string(io::vfs_error_name(story.error())));
    }
    if (story && story->directory)
        return std::unexpected(mounted.package.manifest.id + ": dialogue.toml must be a file");
    return story.has_value();
}

bool has_campaign_payload(const ModPackage& package, bool render, bool profile, bool emi, bool has_dialogue) noexcept {
    return !package.data_toml_files.empty() || !package.data_luau.empty() || !package.data_updates_luau.empty() ||
           !package.data_final_fixes_luau.empty() || !package.control_luau.empty() ||
           !package.locale_toml_files.empty() || render || profile || emi || has_dialogue;
}

} // namespace

std::string describe(const ModLoadError& error) {
    auto message = error.message;
    if (!error.mod_id.empty() && !message.contains("'" + error.mod_id + "'")) message = error.mod_id + ": " + message;
    if (!error.validation_issues.empty()) {
        const auto& issue = error.validation_issues.front();
        message += " (" + issue.category + "/" + issue.id;
        if (!issue.field.empty()) message += "." + issue.field;
        message += " " + issue.message + ")";
    }
    return message;
}

std::string describe(const CampaignCatalogIssues& issues) {
    if (issues.empty()) return "Campaign catalog validation failed";
    std::string message = "Campaign catalog validation failed: ";
    for (usize i = 0u; i < issues.size(); ++i) {
        if (i != 0u) message += "; ";
        const auto& issue = issues[i];
        message += issue.category + "/" + issue.id;
        if (!issue.field.empty()) message += "." + issue.field;
        message += ": " + issue.message;
    }
    return message;
}

std::expected<bool, std::string> CampaignPacks::directory(const MountedPackage& mounted, const std::string& path) {
    const auto entry = mounted.assets->stat(path);
    if (!entry && entry.error() == io::vfs_error::not_found) return false;
    const auto& id = mounted.package.manifest.id;
    if (!entry)
        return std::unexpected(id + ": cannot read " + path +
                               " directory: " + std::string(vfs_error_name(entry.error())));
    if (!entry->directory) return std::unexpected(id + ": expected " + path + " directory");
    return true;
}

Check CampaignPacks::add(MountedCampaign layer) {
    auto& [mounted, profile, enhanced] = layer;
    auto& package = mounted.package;
    const auto& manifest = package.manifest;
    if (manifest.kind != PackKind::Mod) return std::unexpected(manifest.id + " must be a data mod");
    if (!manifest.replaces.empty()) return std::unexpected(manifest.id + " cannot replace another pack");
    auto render = directory(mounted, "media/render");
    if (!render) return std::unexpected(render.error());
    if (profile && *render)
        return std::unexpected(manifest.id + ": standalone display profile cannot contain media/render");
    auto emi = directory(mounted, "emi");
    if (!emi) return std::unexpected(emi.error());
    auto has_dialogue = inspect_dialogue_file(mounted);
    if (!has_dialogue) return std::unexpected(has_dialogue.error());
    if (!has_campaign_payload(package, *render, profile, *emi, *has_dialogue))
        return std::unexpected(manifest.id + " has no campaign data");
    if (profile) {
        if (!profile_id.empty())
            return std::unexpected("duplicate Enhanced v1 display profile: " + profile_id + " and " + manifest.id);
        profile_id = manifest.id;
    }
    has_control |= !package.control_luau.empty();
    layers.emplace(manifest.id, CampaignAssets{std::move(mounted.assets), enhanced, *emi, *has_dialogue});
    packages.push_back(std::move(package));
    return {};
}

std::expected<CampaignPacks, std::string> mount_packs(std::span<const std::string> paths) {
    auto base = parse_pack_manifest(campaign_pack);
    if (!base) return std::unexpected(base.error().message);
    CampaignPacks packs;
    packs.packages.reserve(paths.size() + 1);
    packs.packages.emplace_back().manifest = std::move(*base);
    for (const auto& path : paths) {
        if (path.empty()) return std::unexpected("Empty campaign pack path");
        auto layer = mount_campaign(path);
        if (!layer) return std::unexpected(path + ": " + layer.error());
        if (auto added = packs.add(std::move(*layer)); !added) return std::unexpected(added.error());
    }
    return packs;
}

} // namespace bof3::campaign_detail
