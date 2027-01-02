#include "client_save_share.hpp"

#include <engine/core/json/json.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/sim/game_host.hpp>

#include "../../profile_cards.hpp"

#include <array>
#include <filesystem>
#include <format>
#include <vector>

namespace client {
namespace {

using namespace core;
namespace fs = std::filesystem;

constexpr u32 kProfileCardCount = 2u;
constexpr u32 kDefaultStateSchema = 1u;
constexpr std::array<StrView, kProfileCardCount> kCardRelPaths{"saves/card1.mcr", "saves/card2.mcr"};
constexpr std::array<StrView, kProfileCardCount> kCardBackupPaths{"saves/card1.mcr.bak", "saves/card2.mcr.bak"};

[[nodiscard]] fs::path CardDiskPath(StrView profile_dir, u32 card_index) {
    return PathFromUtf8(profile_dir) / PathFromUtf8(kCardRelPaths[card_index]);
}

[[nodiscard]] fs::path CardBackupDiskPath(StrView profile_dir, u32 card_index) {
    return PathFromUtf8(profile_dir) / PathFromUtf8(kCardBackupPaths[card_index]);
}

[[nodiscard]] Expected<Opt<std::vector<byte>>, Str> ReadCardImage(hosts::ProfileCards* cards, StrView profile_dir,
                                                                  u32 card_index) {
    if (card_index >= kProfileCardCount) {
        return std::unexpected(Str{"memory card index must be 1 or 2"});
    }
    if (cards != nullptr) {
        std::vector<byte> image(kMemoryCardBytes);
        bool present = false;
        if (!cards->Read(card_index, image, present)) {
            return std::unexpected(std::format("failed reading memory card {}", card_index + 1u));
        }
        if (present) return Opt<std::vector<byte>>{std::move(image)};
    }
    if (profile_dir.empty()) return Opt<std::vector<byte>>{std::nullopt};
    const fs::path disk = CardDiskPath(profile_dir, card_index);
    std::error_code ec;
    if (!fs::exists(disk, ec) || ec) return Opt<std::vector<byte>>{std::nullopt};
    try {
        const Str raw = platform::ReadFile(disk, kMemoryCardBytes);
        if (raw.size() != kMemoryCardBytes) {
            return std::unexpected(std::format("memory card {} is not 128 KiB", card_index + 1u));
        }
        const auto bytes = std::as_bytes(std::span<const char>{raw.data(), raw.size()});
        return Opt<std::vector<byte>>{std::vector<byte>{bytes.begin(), bytes.end()}};
    } catch (const std::exception& err) {
        return std::unexpected(std::format("cannot read memory card {}: {}", card_index + 1u, err.what()));
    }
}

[[nodiscard]] bool WriteCardBackup(hosts::ProfileCards* cards, StrView profile_dir, u32 card_index) {
    if (profile_dir.empty() || card_index >= kProfileCardCount) return false;
    const auto existing = ReadCardImage(cards, profile_dir, card_index);
    if (!existing || !existing->has_value()) return false;
    try {
        const fs::path bak = CardBackupDiskPath(profile_dir, card_index);
        fs::create_directories(bak.parent_path());
        const StrView view{reinterpret_cast<const char*>((*existing)->data()), (*existing)->size()};
        platform::ReplaceFile(bak, view);
        return true;
    } catch (...) {
        return false;
    }
}

[[nodiscard]] Expected<void, Str> WriteCardImage(hosts::ProfileCards* cards, StrView profile_dir, u32 card_index,
                                                 ByteSpan image) {
    if (card_index >= kProfileCardCount) return std::unexpected(Str{"memory card index must be 1 or 2"});
    if (image.size() != kMemoryCardBytes) return std::unexpected(Str{"memory card image must be 131072 bytes"});
    if (cards != nullptr) {
        if (!cards->Write(card_index, image)) {
            return std::unexpected(std::format("failed writing memory card {}", card_index + 1u));
        }
        return {};
    }
    if (profile_dir.empty()) return std::unexpected(Str{"no active profile directory for save import"});
    try {
        const fs::path dst = CardDiskPath(profile_dir, card_index);
        fs::create_directories(dst.parent_path());
        const StrView view{reinterpret_cast<const char*>(image.data()), image.size()};
        platform::ReplaceFile(dst, view);
        return {};
    } catch (const std::exception& err) {
        return std::unexpected(std::format("cannot write memory card {}: {}", card_index + 1u, err.what()));
    }
}

[[nodiscard]] Str FormatExportJson(const SaveShareExportOutcome& out) {
    json::Writer w;
    w.BeginObject()
        .Key("kind")
        .value(SaveShareKindName(out.kind))
        .Key("raw_bytes")
        .value(static_cast<u64>(out.raw_bytes))
        .Key("chars")
        .value(static_cast<u64>(out.share_string.size()))
        .Key("card")
        .value(out.card_index + 1u)
        .Key("card_count")
        .value(out.card_count)
        .Key("copied")
        .value(out.copied_to_clipboard)
        .Key("qr_pages")
        .value(static_cast<u64>(out.qr_pages.size()))
        .Key("share_string")
        .value(StrView{out.share_string});
    if (out.slot_1based.has_value()) w.Key("slot").value(*out.slot_1based);
    w.EndObject();
    return w.Take();
}

[[nodiscard]] Str FormatImportJson(const SaveShareImportOutcome& out) {
    json::Writer w;
    w.BeginObject()
        .Key("kind")
        .value(SaveShareKindName(out.kind))
        .Key("raw_bytes")
        .value(static_cast<u64>(out.raw_bytes))
        .Key("card")
        .value(out.card_index + 1u)
        .Key("card_count")
        .value(out.card_count)
        .Key("qr_received")
        .value(out.qr_received)
        .Key("qr_total")
        .value(out.qr_total)
        .Key("pending")
        .value(out.pending_qr_chunks)
        .Key("backup_written")
        .value(out.backup_written);
    if (out.slot_1based.has_value()) w.Key("slot").value(*out.slot_1based);
    w.EndObject();
    return w.Take();
}

} // namespace

Expected<SaveShareExportOutcome, Str> ExecuteSaveShareExport(sim::GameHost& host, hosts::ProfileCards* cards,
                                                             StrView profile_dir, const ui::SaveShareRequest& req) {
    const SaveShareFormat fmt = SaveShareFormat::ForGameId(host.ActiveGameId());
    SaveShareExportOutcome out{};
    out.card_index = req.card_index;

    std::vector<byte> raw_payload;
    switch (req.scope) {
    case ui::SaveShareScope::Slot: {
        const auto card = ReadCardImage(cards, profile_dir, req.card_index);
        if (!card) return std::unexpected(card.error());
        if (!card->has_value()) {
            return std::unexpected(std::format("memory card {} has no saved data", req.card_index + 1u));
        }
        const Opt<u32> slot = req.slot_1based.has_value() ? req.slot_1based : FindFirstOccupiedMemoryCardSlot(**card);
        if (!slot) {
            return std::unexpected(std::format("memory card {} has no occupied save slots", req.card_index + 1u));
        }
        const auto extracted = ExtractMemoryCardSlot(**card, *slot);
        if (!extracted) return std::unexpected(extracted.error());
        out.kind = SaveShareKind::SaveSlot;
        out.slot_1based = slot;
        out.card_count = 1u;
        raw_payload = *extracted;
        break;
    }
    case ui::SaveShareScope::MemoryCard: {
        const auto card = ReadCardImage(cards, profile_dir, req.card_index);
        if (!card) return std::unexpected(card.error());
        if (!card->has_value()) {
            return std::unexpected(std::format("memory card {} has no saved data", req.card_index + 1u));
        }
        out.kind = SaveShareKind::MemoryCard;
        out.card_count = 1u;
        raw_payload = **card;
        break;
    }
    case ui::SaveShareScope::AllMemoryCards: {
        std::vector<SaveShareCardEntry> entries;
        for (u32 idx = 0u; idx < kProfileCardCount; ++idx) {
            auto card = ReadCardImage(cards, profile_dir, idx);
            if (!card) return std::unexpected(card.error());
            if (card->has_value()) {
                entries.push_back(SaveShareCardEntry{.card_index = static_cast<u8>(idx), .bytes = std::move(**card)});
            }
        }
        if (entries.empty()) return std::unexpected(Str{"no memory cards found to export"});
        const auto packed = PackCardBundle(entries);
        if (!packed) return std::unexpected(packed.error());
        out.kind = SaveShareKind::MemoryCardBundle;
        out.card_count = static_cast<u32>(entries.size());
        raw_payload = *packed;
        break;
    }
    case ui::SaveShareScope::SaveState: {
        if (!host.IsLoaded()) return std::unexpected(Str{"no active game module for save state export"});
        u32 schema = kDefaultStateSchema;
        if (!host.SaveModuleState(schema, raw_payload) || raw_payload.empty()) {
            return std::unexpected(Str{"active game module did not produce a save state"});
        }
        out.kind = SaveShareKind::SaveState;
        break;
    }
    }

    const auto encoded = EncodeSaveString(out.kind, raw_payload, fmt);
    if (!encoded) return std::unexpected(encoded.error());
    const auto pages = SplitSaveStringForQr(*encoded, fmt);
    if (!pages) return std::unexpected(pages.error());
    out.raw_bytes = raw_payload.size();
    out.share_string = *encoded;
    out.qr_pages = *pages;
    return out;
}

Expected<SaveShareImportOutcome, Str> ExecuteSaveShareImport(sim::GameHost& host, hosts::ProfileCards* cards,
                                                             StrView profile_dir, StrView share_string,
                                                             u32 target_card_index, Opt<u32> target_slot_1based,
                                                             SaveShareQrAssembler* assembler) {
    const StrView trimmed = TrimAscii(share_string);
    if (trimmed.empty()) return std::unexpected(Str{"save share string is empty"});

    const SaveShareFormat fmt = SaveShareFormat::ForGameId(host.ActiveGameId());
    Str full_share;
    SaveShareImportOutcome out{};
    out.card_index = target_card_index;

    if (assembler != nullptr) {
        const auto fed = assembler->Feed(trimmed, fmt);
        if (!fed) return std::unexpected(fed.error());
        out.qr_received = fed->received;
        out.qr_total = fed->total;
        if (!fed->complete) {
            out.pending_qr_chunks = true;
            return out;
        }
        full_share = fed->reassembled;
    } else {
        full_share = Str{trimmed};
    }

    const auto decoded = DecodeSaveString(full_share, fmt);
    if (!decoded) return std::unexpected(decoded.error());

    out.kind = decoded->kind;
    out.raw_bytes = decoded->raw_bytes.size();

    switch (decoded->kind) {
    case SaveShareKind::MemoryCard: {
        if (decoded->raw_bytes.size() != kMemoryCardBytes) {
            return std::unexpected(Str{"memory card share payload must be 131072 bytes"});
        }
        out.backup_written = WriteCardBackup(cards, profile_dir, target_card_index);
        if (const auto res = WriteCardImage(cards, profile_dir, target_card_index, decoded->raw_bytes); !res) {
            return std::unexpected(res.error());
        }
        out.card_count = 1u;
        return out;
    }
    case SaveShareKind::SaveSlot: {
        auto existing = ReadCardImage(cards, profile_dir, target_card_index);
        if (!existing) return std::unexpected(existing.error());
        std::vector<byte> card_bytes;
        if (existing->has_value()) {
            card_bytes = std::move(**existing);
            out.backup_written = WriteCardBackup(cards, profile_dir, target_card_index);
        } else {
            card_bytes.resize(kMemoryCardBytes);
            FormatBlankMemoryCard(card_bytes);
        }
        const auto inserted_slot = InsertMemoryCardSlot(card_bytes, decoded->raw_bytes, target_slot_1based);
        if (!inserted_slot) return std::unexpected(inserted_slot.error());
        if (const auto res = WriteCardImage(cards, profile_dir, target_card_index, card_bytes); !res) {
            return std::unexpected(res.error());
        }
        out.slot_1based = *inserted_slot;
        out.card_count = 1u;
        return out;
    }
    case SaveShareKind::MemoryCardBundle: {
        const auto entries = UnpackCardBundle(decoded->raw_bytes);
        if (!entries) return std::unexpected(entries.error());
        for (const auto& entry : *entries) {
            if (entry.card_index >= kProfileCardCount) {
                return std::unexpected(std::format("bundle card index {} exceeds supported host cards (1..2)",
                                                   static_cast<u32>(entry.card_index) + 1u));
            }
            if (entry.bytes.size() != kMemoryCardBytes) {
                return std::unexpected(Str{"bundle contains a card image that is not 131072 bytes"});
            }
        }
        for (const auto& entry : *entries) {
            out.backup_written |= WriteCardBackup(cards, profile_dir, entry.card_index);
            if (const auto res = WriteCardImage(cards, profile_dir, entry.card_index, entry.bytes); !res) {
                return std::unexpected(res.error());
            }
        }
        out.card_count = static_cast<u32>(entries->size());
        return out;
    }
    case SaveShareKind::SaveState: {
        if (!host.IsLoaded()) return std::unexpected(Str{"no active game module for save state import"});
        const u32 schema = host.ModuleApi() != nullptr ? host.ModuleApi()->state_schema_version : kDefaultStateSchema;
        if (!host.RestoreModuleState(schema, decoded->raw_bytes)) {
            return std::unexpected(Str{"game module rejected imported save state"});
        }
        return out;
    }
    }
    return std::unexpected(Str{"unsupported save share kind"});
}

sim::DevCommandResult HandleSaveExportDevCommand(sim::GameHost& host, hosts::ProfileCards* cards, StrView profile_dir,
                                                 StrView args, bool (*copy_cb)(StrView, void*), void* cb_ctx) {
    ui::SaveShareRequest req{};
    StrView rest = args;
    for (StrView tok = sim::NextDevArg(rest); !tok.empty(); tok = sim::NextDevArg(rest)) {
        if (tok == "--json") continue;
        if (tok == "slot") {
            req.scope = ui::SaveShareScope::Slot;
            StrView peek = rest;
            const StrView maybe_num = sim::NextDevArg(peek);
            if (const auto parsed = ParseIntegerExact<u32>(maybe_num)) {
                req.slot_1based = parsed;
                rest = peek;
            }
        } else if (tok == "card") {
            if (req.scope != ui::SaveShareScope::Slot) req.scope = ui::SaveShareScope::MemoryCard;
            const StrView num = sim::NextDevArg(rest);
            const auto parsed = ParseIntegerExact<u32>(num);
            if (!parsed || *parsed < 1u || *parsed > kProfileCardCount) {
                return sim::DevCommandResult::Err("save_export card expects 1 or 2");
            }
            req.card_index = *parsed - 1u;
        } else if (tok == "cards" || tok == "bundle") {
            req.scope = ui::SaveShareScope::AllMemoryCards;
        } else if (tok == "state") {
            req.scope = ui::SaveShareScope::SaveState;
        } else {
            return sim::DevCommandResult::Err("unknown save_export option: " + Str{tok});
        }
    }

    auto outcome = ExecuteSaveShareExport(host, cards, profile_dir, req);
    if (!outcome) return sim::DevCommandResult::Err(outcome.error());

    if (copy_cb != nullptr) outcome->copied_to_clipboard = copy_cb(outcome->share_string, cb_ctx);

    const Str msg = std::format("Exported {} ({} chars): {}", SaveShareKindName(outcome->kind),
                                outcome->share_string.size(), outcome->share_string);
    return sim::DevCommandResult::Ok(msg, FormatExportJson(*outcome));
}

sim::DevCommandResult HandleSaveImportDevCommand(sim::GameHost& host, hosts::ProfileCards* cards, StrView profile_dir,
                                                 StrView args, SaveShareQrAssembler* assembler) {
    StrView rest = args;
    StrView share_string;
    u32 target_card_index = 0u;
    Opt<u32> target_slot_1based;
    for (StrView tok = sim::NextDevArg(rest); !tok.empty(); tok = sim::NextDevArg(rest)) {
        if (tok == "--json") continue;
        if (tok == "card") {
            const auto parsed = ParseIntegerExact<u32>(sim::NextDevArg(rest));
            if (!parsed || *parsed < 1u || *parsed > kProfileCardCount) {
                return sim::DevCommandResult::Err("save_import card expects 1 or 2");
            }
            target_card_index = *parsed - 1u;
        } else if (tok == "slot") {
            const auto parsed = ParseIntegerExact<u32>(sim::NextDevArg(rest));
            if (!parsed || *parsed < 1u || *parsed > kMemoryCardSlots) {
                return sim::DevCommandResult::Err("save_import slot expects 1..15");
            }
            target_slot_1based = parsed;
        } else if (share_string.empty()) {
            share_string = tok;
        } else {
            return sim::DevCommandResult::Err("unexpected save_import argument: " + Str{tok});
        }
    }
    if (share_string.empty()) {
        return sim::DevCommandResult::Err("usage: save_import <share-string> [card 1|2] [slot 1..15]");
    }

    const auto outcome = ExecuteSaveShareImport(host, cards, profile_dir, share_string, target_card_index,
                                                target_slot_1based, assembler);
    if (!outcome) return sim::DevCommandResult::Err(outcome.error());
    if (outcome->pending_qr_chunks) {
        const Str msg = std::format("Received QR chunk ({}/{})", outcome->qr_received, outcome->qr_total);
        return sim::DevCommandResult::Ok(msg, FormatImportJson(*outcome));
    }

    Str msg = std::format("Imported {} ({} bytes)", SaveShareKindName(outcome->kind), outcome->raw_bytes);
    if (outcome->slot_1based.has_value()) {
        msg += std::format(" into Card {} Slot {}", outcome->card_index + 1u, *outcome->slot_1based);
    } else if (outcome->card_count > 1u) {
        msg += std::format(" ({} cards)", outcome->card_count);
    } else if (outcome->card_count == 1u) {
        msg += std::format(" into Card {}", outcome->card_index + 1u);
    }
    return sim::DevCommandResult::Ok(msg, FormatImportJson(*outcome));
}

void RegisterSaveShareDevCommands(sim::DevCommandRegistry& registry, SaveShareDevBindings bindings) {
    auto notify = [cb = bindings.notify_cb, ctx = bindings.ctx](const sim::DevCommandResult& res) {
        if (cb != nullptr && !res.message.empty()) cb(res.message, !res.ok, ctx);
    };
    (void)registry.RegisterCommand(
        {.name = "save_export",
         .category = "saves",
         .usage = "save_export [slot [1..15]|card [1|2]|cards|state] [--json]",
         .summary = "export a save slot, memory card, multi-card bundle, or state to a compact share string"},
        [bindings, notify](const sim::DevCommandContext& ctx) {
            const auto res = HandleSaveExportDevCommand(*bindings.host, bindings.cards, bindings.profile_dir, ctx.args,
                                                        bindings.copy_cb, bindings.ctx);
            notify(res);
            return res;
        });
    (void)registry.RegisterCommand(
        {.name = "save_import",
         .category = "saves",
         .usage = "save_import <share-string> [card 1|2] [slot 1..15] [--json]",
         .summary = "import a save slot, memory card, multi-card bundle, or state from a share string",
         .mutates_state = true},
        [bindings, notify](const sim::DevCommandContext& ctx) {
            const auto res = HandleSaveImportDevCommand(*bindings.host, bindings.cards, bindings.profile_dir, ctx.args,
                                                        bindings.assembler);
            notify(res);
            return res;
        });
}

} // namespace client
