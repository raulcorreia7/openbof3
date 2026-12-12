#pragma once
#include <bof3/content/campaign.hpp>
#include <filesystem>

namespace reborn {
void play(const bof3::Campaign& campaign, const std::filesystem::path& save_dir,
          const std::filesystem::path& screenshot, bool reduced_motion);
}
