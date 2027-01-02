#pragma once

#include <engine/core/save_share.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

namespace sim {
class GameHost;
}

namespace web {

[[nodiscard]] core::Str WebExportSaveShareJson(sim::GameHost* host, core::StrView scope, core::u32 card_index,
                                               core::u32 slot_1based, core::StrView fallback_game_id);

[[nodiscard]] core::Str WebImportSaveShareJson(sim::GameHost* host, core::SaveShareQrAssembler& assembler,
                                               core::StrView share_string, core::u32 card_index, core::u32 slot_1based,
                                               core::StrView fallback_game_id, bool& out_mutated);

[[nodiscard]] core::Str WebEncodeQrJson(core::StrView payload);

} // namespace web
