#pragma once

#include <engine/client/ui/ui_settings_controller.hpp>
#include <engine/core/save_share.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/dev_command_registry.hpp>

namespace hosts {
class ProfileCards;
}

namespace sim {
class GameHost;
}

namespace client {

struct SaveShareExportOutcome {
    core::SaveShareKind kind = core::SaveShareKind::MemoryCard;
    core::Str share_string{};
    std::vector<core::Str> qr_pages{};
    core::usize raw_bytes = 0u;
    core::u32 card_index = 0u;
    core::Opt<core::u32> slot_1based{};
    core::u32 card_count = 0u;
    bool copied_to_clipboard = false;
};

struct SaveShareImportOutcome {
    core::SaveShareKind kind = core::SaveShareKind::MemoryCard;
    core::usize raw_bytes = 0u;
    core::u32 card_index = 0u;
    core::Opt<core::u32> slot_1based{};
    core::u32 card_count = 0u;
    core::u32 qr_received = 1u;
    core::u32 qr_total = 1u;
    bool pending_qr_chunks = false;
    bool backup_written = false;
};

[[nodiscard]] core::Expected<SaveShareExportOutcome, core::Str> ExecuteSaveShareExport(sim::GameHost& host,
                                                                                       hosts::ProfileCards* cards,
                                                                                       core::StrView profile_dir,
                                                                                       const ui::SaveShareRequest& req);

[[nodiscard]] core::Expected<SaveShareImportOutcome, core::Str>
ExecuteSaveShareImport(sim::GameHost& host, hosts::ProfileCards* cards, core::StrView profile_dir,
                       core::StrView share_string, core::u32 target_card_index = 0u,
                       core::Opt<core::u32> target_slot_1based = std::nullopt,
                       core::SaveShareQrAssembler* assembler = nullptr);

[[nodiscard]] sim::DevCommandResult HandleSaveExportDevCommand(sim::GameHost& host, hosts::ProfileCards* cards,
                                                               core::StrView profile_dir, core::StrView args,
                                                               bool (*copy_cb)(core::StrView, void*), void* cb_ctx);

[[nodiscard]] sim::DevCommandResult HandleSaveImportDevCommand(sim::GameHost& host, hosts::ProfileCards* cards,
                                                               core::StrView profile_dir, core::StrView args,
                                                               core::SaveShareQrAssembler* assembler = nullptr);

struct SaveShareDevBindings {
    sim::GameHost* host = nullptr;
    hosts::ProfileCards* cards = nullptr;
    core::StrView profile_dir{};
    core::SaveShareQrAssembler* assembler = nullptr;
    bool (*copy_cb)(core::StrView, void*) = nullptr;
    void (*notify_cb)(core::Str, bool, void*) = nullptr;
    void* ctx = nullptr;
};

void RegisterSaveShareDevCommands(sim::DevCommandRegistry& registry, SaveShareDevBindings bindings);

} // namespace client
