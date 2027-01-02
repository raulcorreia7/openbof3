#include "save_share.hpp"

#include <engine/core/json/json.hpp>
#include <engine/core/save_share.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/sim/game_host.hpp>

#include <array>
#include <filesystem>
#include <format>
#include <vector>

namespace web {
namespace {

using namespace core;
namespace fs = std::filesystem;

constexpr u32 kWebCardCount = 2u;
constexpr u32 kDefaultStateSchema = 1u;
constexpr std::array<StrView, kWebCardCount> kWebCardPaths{"/saves/card1.mcr", "/saves/card2.mcr"};
constexpr std::array<StrView, kWebCardCount> kWebBackupPaths{"/saves/card1.mcr.bak", "/saves/card2.mcr.bak"};

[[nodiscard]] Str WebSaveShareFailure(StrView detail) {
    Str out = R"({"ok":false,"error":")";
    out.reserve(out.size() + detail.size() + 2u);
    for (const char ch : detail) {
        if (ch == '"' || ch == '\\') out.push_back('\\');
        if (ch != '\r' && ch != '\n') out.push_back(ch);
    }
    out += R"("})";
    return out;
}

[[nodiscard]] SaveShareFormat ResolveFormat(sim::GameHost* host, StrView fallback_game_id) {
    if (host != nullptr && !host->ActiveGameId().empty()) {
        return SaveShareFormat::ForGameId(host->ActiveGameId());
    }
    return SaveShareFormat::ForGameId(fallback_game_id);
}

[[nodiscard]] Expected<Opt<std::vector<byte>>, Str> ReadWebCard(u32 card_index) {
    if (card_index >= kWebCardCount) return std::unexpected(Str{"memory card index must be 0 or 1"});
    const fs::path path{kWebCardPaths[card_index]};
    std::error_code ec;
    if (!fs::exists(path, ec) || ec) return Opt<std::vector<byte>>{std::nullopt};
    try {
        const Str raw = platform::ReadFile(path, kMemoryCardBytes);
        if (raw.size() != kMemoryCardBytes) {
            return std::unexpected(std::format("memory card {} is not 128 KiB", card_index + 1u));
        }
        const auto bytes = std::as_bytes(std::span<const char>{raw.data(), raw.size()});
        return Opt<std::vector<byte>>{std::vector<byte>{bytes.begin(), bytes.end()}};
    } catch (const std::exception& err) {
        return std::unexpected(Str{"cannot read web memory card: "} + err.what());
    }
}

[[nodiscard]] bool WriteWebBackup(u32 card_index) {
    const auto existing = ReadWebCard(card_index);
    if (!existing || !existing->has_value()) return false;
    try {
        const fs::path bak{kWebBackupPaths[card_index]};
        fs::create_directories(bak.parent_path());
        const StrView view{reinterpret_cast<const char*>((*existing)->data()), (*existing)->size()};
        platform::ReplaceFile(bak, view);
        return true;
    } catch (...) {
        return false;
    }
}

[[nodiscard]] Expected<void, Str> WriteWebCard(u32 card_index, ByteSpan image) {
    if (card_index >= kWebCardCount) return std::unexpected(Str{"memory card index must be 0 or 1"});
    if (image.size() != kMemoryCardBytes) return std::unexpected(Str{"memory card image must be 131072 bytes"});
    try {
        const fs::path dst{kWebCardPaths[card_index]};
        fs::create_directories(dst.parent_path());
        const StrView view{reinterpret_cast<const char*>(image.data()), image.size()};
        platform::ReplaceFile(dst, view);
        return {};
    } catch (const std::exception& err) {
        return std::unexpected(Str{"cannot write web memory card: "} + err.what());
    }
}

} // namespace

Str WebExportSaveShareJson(sim::GameHost* host, StrView scope, u32 card_index, u32 slot_1based,
                           StrView fallback_game_id) {
    const SaveShareFormat fmt = ResolveFormat(host, fallback_game_id);
    SaveShareKind kind = SaveShareKind::MemoryCard;
    std::vector<byte> raw_payload;
    Opt<u32> exported_slot;
    u32 card_count = 0u;

    if (scope == "slot") {
        const auto card = ReadWebCard(card_index);
        if (!card) return WebSaveShareFailure(card.error());
        if (!card->has_value()) {
            return WebSaveShareFailure(std::format("memory card {} has no saved data", card_index + 1u));
        }
        const Opt<u32> slot = slot_1based > 0u ? Opt<u32>{slot_1based} : FindFirstOccupiedMemoryCardSlot(**card);
        if (!slot) {
            return WebSaveShareFailure(std::format("memory card {} has no occupied save slots", card_index + 1u));
        }
        const auto extracted = ExtractMemoryCardSlot(**card, *slot);
        if (!extracted) return WebSaveShareFailure(extracted.error());
        kind = SaveShareKind::SaveSlot;
        exported_slot = slot;
        card_count = 1u;
        raw_payload = *extracted;
    } else if (scope == "card" || scope.empty()) {
        const auto card = ReadWebCard(card_index);
        if (!card) return WebSaveShareFailure(card.error());
        if (!card->has_value()) {
            return WebSaveShareFailure(std::format("memory card {} has no saved data", card_index + 1u));
        }
        kind = SaveShareKind::MemoryCard;
        card_count = 1u;
        raw_payload = **card;
    } else if (scope == "cards" || scope == "bundle") {
        std::vector<SaveShareCardEntry> entries;
        for (u32 idx = 0u; idx < kWebCardCount; ++idx) {
            auto card = ReadWebCard(idx);
            if (!card) return WebSaveShareFailure(card.error());
            if (card->has_value()) {
                entries.push_back(SaveShareCardEntry{.card_index = static_cast<u8>(idx), .bytes = std::move(**card)});
            }
        }
        if (entries.empty()) return WebSaveShareFailure("no memory cards found in /saves");
        const auto packed = PackCardBundle(entries);
        if (!packed) return WebSaveShareFailure(packed.error());
        kind = SaveShareKind::MemoryCardBundle;
        card_count = static_cast<u32>(entries.size());
        raw_payload = *packed;
    } else if (scope == "state") {
        if (host == nullptr || !host->IsLoaded()) {
            return WebSaveShareFailure("no active game module for save state export");
        }
        u32 schema = kDefaultStateSchema;
        if (!host->SaveModuleState(schema, raw_payload) || raw_payload.empty()) {
            return WebSaveShareFailure("active game module did not produce a save state");
        }
        kind = SaveShareKind::SaveState;
    } else {
        return WebSaveShareFailure("unknown export scope (expected slot, card, cards, or state)");
    }

    const auto encoded = EncodeSaveString(kind, raw_payload, fmt);
    if (!encoded) return WebSaveShareFailure(encoded.error());
    const auto qr_pages = SplitSaveStringForQr(*encoded, fmt);
    if (!qr_pages) return WebSaveShareFailure(qr_pages.error());

    json::Writer w;
    w.BeginObject()
        .Key("ok")
        .value(true)
        .Key("kind")
        .value(SaveShareKindName(kind))
        .Key("raw_bytes")
        .value(static_cast<u64>(raw_payload.size()))
        .Key("chars")
        .value(static_cast<u64>(encoded->size()))
        .Key("card")
        .value(card_index + 1u)
        .Key("card_count")
        .value(card_count)
        .Key("share_string")
        .value(StrView{*encoded})
        .Key("qr_pages")
        .BeginArray();
    for (const Str& page : *qr_pages) w.value(StrView{page});
    w.EndArray();
    if (exported_slot.has_value()) w.Key("slot").value(*exported_slot);
    w.EndObject();
    return w.Take();
}

Str WebImportSaveShareJson(sim::GameHost* host, SaveShareQrAssembler& assembler, StrView share_string, u32 card_index,
                           u32 slot_1based, StrView fallback_game_id, bool& out_mutated) {
    out_mutated = false;
    const SaveShareFormat fmt = ResolveFormat(host, fallback_game_id);
    const auto fed = assembler.Feed(share_string, fmt);
    if (!fed) return WebSaveShareFailure(fed.error());
    if (!fed->complete) {
        json::Writer w;
        w.BeginObject()
            .Key("ok")
            .value(true)
            .Key("pending")
            .value(true)
            .Key("qr_received")
            .value(fed->received)
            .Key("qr_total")
            .value(fed->total)
            .EndObject();
        return w.Take();
    }
    const auto decoded = DecodeSaveString(fed->reassembled, fmt);
    if (!decoded) return WebSaveShareFailure(decoded.error());

    bool backup_written = false;
    Opt<u32> imported_slot;
    u32 card_count = 0u;

    switch (decoded->kind) {
    case SaveShareKind::MemoryCard: {
        if (decoded->raw_bytes.size() != kMemoryCardBytes) {
            return WebSaveShareFailure("memory card share payload must be 131072 bytes");
        }
        backup_written = WriteWebBackup(card_index);
        if (const auto res = WriteWebCard(card_index, decoded->raw_bytes); !res) {
            return WebSaveShareFailure(res.error());
        }
        card_count = 1u;
        out_mutated = true;
        break;
    }
    case SaveShareKind::SaveSlot: {
        auto existing = ReadWebCard(card_index);
        if (!existing) return WebSaveShareFailure(existing.error());
        std::vector<byte> card_bytes;
        if (existing->has_value()) {
            card_bytes = std::move(**existing);
            backup_written = WriteWebBackup(card_index);
        } else {
            card_bytes.resize(kMemoryCardBytes);
            FormatBlankMemoryCard(card_bytes);
        }
        const Opt<u32> target_slot = slot_1based > 0u ? Opt<u32>{slot_1based} : std::nullopt;
        const auto dest = InsertMemoryCardSlot(card_bytes, decoded->raw_bytes, target_slot);
        if (!dest) return WebSaveShareFailure(dest.error());
        if (const auto res = WriteWebCard(card_index, card_bytes); !res) return WebSaveShareFailure(res.error());
        imported_slot = *dest;
        card_count = 1u;
        out_mutated = true;
        break;
    }
    case SaveShareKind::MemoryCardBundle: {
        const auto entries = UnpackCardBundle(decoded->raw_bytes);
        if (!entries) return WebSaveShareFailure(entries.error());
        for (const auto& entry : *entries) {
            if (entry.card_index >= kWebCardCount) {
                return WebSaveShareFailure("bundle card index exceeds web card slots (1..2)");
            }
            if (entry.bytes.size() != kMemoryCardBytes) {
                return WebSaveShareFailure("bundle card image is not 131072 bytes");
            }
        }
        for (const auto& entry : *entries) {
            backup_written |= WriteWebBackup(entry.card_index);
            if (const auto res = WriteWebCard(entry.card_index, entry.bytes); !res) {
                return WebSaveShareFailure(res.error());
            }
        }
        card_count = static_cast<u32>(entries->size());
        out_mutated = true;
        break;
    }
    case SaveShareKind::SaveState: {
        if (host == nullptr || !host->IsLoaded()) {
            return WebSaveShareFailure("no active game module for save state import");
        }
        const u32 schema = host->ModuleApi() != nullptr ? host->ModuleApi()->state_schema_version : kDefaultStateSchema;
        if (!host->RestoreModuleState(schema, decoded->raw_bytes)) {
            return WebSaveShareFailure("game module rejected imported save state");
        }
        out_mutated = true;
        break;
    }
    }

    json::Writer w;
    w.BeginObject()
        .Key("ok")
        .value(true)
        .Key("kind")
        .value(SaveShareKindName(decoded->kind))
        .Key("raw_bytes")
        .value(static_cast<u64>(decoded->raw_bytes.size()))
        .Key("card")
        .value(card_index + 1u)
        .Key("card_count")
        .value(card_count)
        .Key("backup_written")
        .value(backup_written);
    if (imported_slot.has_value()) w.Key("slot").value(*imported_slot);
    w.EndObject();
    return w.Take();
}

Str WebEncodeQrJson(StrView payload) {
    const auto qr = EncodeQrCode(payload);
    if (!qr) return WebSaveShareFailure(qr.error());
    Str bits;
    bits.reserve(qr->modules.size());
    for (const u8 mod : qr->modules) bits.push_back(mod != 0u ? '1' : '0');
    json::Writer w;
    w.BeginObject()
        .Key("ok")
        .value(true)
        .Key("size")
        .value(qr->module_size)
        .Key("quiet_zone")
        .value(qr->quiet_zone)
        .Key("modules")
        .value(StrView{bits})
        .EndObject();
    return w.Take();
}

} // namespace web
