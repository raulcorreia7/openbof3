#pragma once
#include <content/campaign.hpp>
#include <filesystem>

namespace reborn::ui {
// Run the desktop campaign until exit or capture a single frame when screenshot is set.
void play(const content::data::Campaign& campaign, const std::filesystem::path& save_dir,
          const std::filesystem::path& screenshot, bool reduced_motion);
}

// Compatibility for one release.
namespace reborn { using ui::play; }
