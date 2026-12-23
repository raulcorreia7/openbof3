#include <engine/sim/save_schema.hpp>

#include "menus_and_world.hpp"
#include "sys/dialogue/story_save.hpp"
#include "sys/save/party_save.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <format>

namespace bof3 {
namespace {

constexpr i32 kDecimalBase = 10;
constexpr usize kMetaPosXIdx = 3u;
constexpr usize kMetaPosYIdx = 4u;
constexpr usize kMetaHeroNameIdx = 5u;
constexpr usize kExpectedMetaLines = 6u;

[[nodiscard]] std::vector<byte> MakeMetaBytes(StrView area_id, u32 scene_id, u32 scene_step, Vec2 pos,
                                              StrView hero_name) {
    const Str text = std::format("{}\n{}\n{}\n{}\n{}\n{}", area_id, scene_id, scene_step, pos.x, pos.y, hero_name);
    std::vector<byte> out(text.size());
    std::memcpy(out.data(), text.data(), text.size());
    return out;
}

[[nodiscard]] bool ParseMetaBytes(ByteSpan bytes, AreaLoadRequest& warp, Str& hero_name) {
    const Str text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    std::vector<Str> lines;
    usize start = 0u;
    while (start <= text.size()) {
        const usize nl = text.find('\n', start);
        lines.push_back(nl == Str::npos ? text.substr(start) : text.substr(start, nl - start));
        if (nl == Str::npos) break;
        start = nl + 1u;
    }
    if (lines.size() < kExpectedMetaLines) return false;
    warp.area_id = lines[0];
    warp.scene_id = static_cast<u32>(std::strtoul(lines[1].c_str(), nullptr, kDecimalBase));
    warp.scene_step = static_cast<u32>(std::strtoul(lines[2].c_str(), nullptr, kDecimalBase));
    warp.spawn_pos.x = std::strtof(lines[kMetaPosXIdx].c_str(), nullptr);
    warp.spawn_pos.y = std::strtof(lines[kMetaPosYIdx].c_str(), nullptr);
    warp.loading_ticks = 1u;
    hero_name = lines[kMetaHeroNameIdx];
    return true;
}

} // namespace

bool MenusAndWorldController::SaveSlotV2(u32 slot_index, OverlayTickArgs& args, StrView hero_name) {
    if (args.session.save_slots.size() <= slot_index) args.session.save_slots.resize(slot_index + 1u);
    const FieldMap* area = args.area_index < args.content.areas.size() ? &args.content.areas[args.area_index] : nullptr;
    const Str area_id = area != nullptr ? area->area_id : Str(kDefaultStartAreaId);

    PartyState party{};
    party.wallet.held = static_cast<u64>(std::max<i64>(0, args.session.inventory.currency));
    const auto party_bytes = EncodePartyState(party);

    StorySaveState story_state{};
    story_state.scenario = args.scenario;
    story_state.flag_words.assign(args.flags.words.begin(), args.flags.words.end());
    const auto story_bytes = EncodeStoryState(story_state);

    sim::SaveEnvelope env{};
    env.play_seconds = static_cast<u64>(std::max(0.0, args.sim_seconds));
    env.records.push_back(
        {"bof3.meta", kSaveTagMeta, MakeMetaBytes(area_id, args.scene_id, args.scene_step, args.position, hero_name)});
    if (party_bytes) env.records.push_back({"bof3.party", kSaveTagParty, *party_bytes});
    if (story_bytes) env.records.push_back({"bof3.story", kSaveTagStory, *story_bytes});
    const auto encoded = sim::EncodeSaveV2(env);
    if (!encoded) return false;

    SaveSlotRecord& slot = args.session.save_slots[slot_index];
    slot.label = std::format("Slot {} - {}", slot_index + 1u, area_id);
    slot.area_id = area_id;
    slot.scene_id = args.scene_id;
    slot.scene_step = args.scene_step;
    slot.position = args.position;
    slot.play_seconds = env.play_seconds;
    slot.currency = args.session.inventory.currency;
    slot.envelope_bytes = *encoded;
    slot.occupied = true;
    args.session.active_save_slot = slot_index;
    return true;
}

bool MenusAndWorldController::LoadSlotV2(u32 slot_index, OverlayTickArgs& args, Str& hero_name_out,
                                         AreaLoadRequest& warp_out) {
    if (slot_index >= args.session.save_slots.size()) return false;
    const SaveSlotRecord& slot = args.session.save_slots[slot_index];
    if (!slot.occupied || slot.envelope_bytes.empty()) return false;
    const auto decoded = sim::DecodeSaveV2(ByteSpan(slot.envelope_bytes.data(), slot.envelope_bytes.size()));
    if (!decoded) return false;
    const auto* meta = decoded->FindRecord("bof3.meta");
    if (meta == nullptr ||
        !ParseMetaBytes(ByteSpan(meta->payload.data(), meta->payload.size()), warp_out, hero_name_out)) {
        return false;
    }
    if (const auto* party_rec = decoded->FindRecord("bof3.party")) {
        if (const auto party = DecodePartyState(party_rec->payload)) {
            args.session.inventory.currency = static_cast<i64>(party->wallet.held);
        }
    }
    if (const auto* story_rec = decoded->FindRecord("bof3.story")) {
        if (const auto st = DecodeStoryState(story_rec->payload)) {
            args.scenario = st->scenario;
        }
    }
    return true;
}

} // namespace bof3
