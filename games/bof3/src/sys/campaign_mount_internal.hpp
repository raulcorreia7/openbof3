#pragma once

#include <openbof/modding/mod_loader.hpp>

#include "campaign_data.hpp"

#include <expected>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace bof3::campaign_detail {

using Check = std::expected<void, std::string>;

struct MountedCampaign {
    openbof::modding::MountedPackage mounted;
    bool profile{};
    bool enhanced{};
};

struct CampaignAssets {
    std::shared_ptr<const io::mount> source;
    bool enhanced;
    bool emi;
    bool dialogue;
};

struct CampaignPacks {
    std::vector<openbof::modding::ModPackage> packages;
    std::map<std::string, CampaignAssets> layers;
    std::string profile_id;
    bool has_control{};

    Check add(MountedCampaign layer);
    static std::expected<bool, std::string> directory(const openbof::modding::MountedPackage& mounted,
                                                      const std::string& path);
};

std::string describe(const openbof::modding::ModLoadError& error);
std::string describe(const CampaignCatalogIssues& issues);
std::expected<CampaignPacks, std::string> mount_packs(std::span<const std::string> paths);

} // namespace bof3::campaign_detail
