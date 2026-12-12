#pragma once
#include <content/campaign.hpp>
#include <filesystem>

namespace reborn {
void play(const content::data::Campaign& campaign, const std::filesystem::path& save_dir,
          const std::filesystem::path& screenshot, bool reduced_motion);
}
