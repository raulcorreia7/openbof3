#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/encounters.hpp>
#include <bof3/assets/formats/messages.hpp>
#include <bof3/assets/formats/records.hpp>
#include <bof3/data/disc_content_compiler.hpp>
#include <content/localization/text.hpp>

#include <algorithm>
#include <array>
#include <bitset>
#include <limits>
#include <stdexcept>
#include <utility>

namespace bof3::data {
namespace {

namespace formats = bof3::assets::formats;
using formats::kUsaAddresses;

constexpr usize kEnemyPatternTableAddr = 0x800b51f8u;
constexpr u8 kEnemyPatternCount = 35u;
constexpr u8 kUnusedEnemyActionCondition = 99u;
constexpr u8 kEmptyEnemySlot = 0xffu;
constexpr u8 kBossMarkerByte = 255u;
constexpr usize kSpecialIdOffset = 3u;
constexpr usize kActionPatternOffset = 3u;
constexpr char32_t kAsciiLimit = 128u;
constexpr usize kChoiceCountMask = 0xfu;

struct AreaPayloads {
    Opt<ByteSpan> map, encounters, messages;
};

[[nodiscard]] std::unique_ptr<io::ByteSource> OpenArea(const DiscContentReader& reader, StrView path) {
    if (reader.open_area) {
        if (auto file = reader.open_area(path)) return file;
    }
    auto bytes = reader.read_file(path);
    if (!bytes) return {};
    return std::make_unique<io::MemorySource>(std::move(*bytes));
}

struct AreaWindow {
    u64 first = std::numeric_limits<u64>::max();
    u64 end = 0u;

    [[nodiscard]] const formats::EmiEntry* Select(const formats::EmiArchive& toc, bool enabled, u32 address) {
        if (!enabled) return nullptr;
        for (const auto& entry : toc.entries) {
            if (entry.file_type != 0u || entry.ram_ptr != address) continue;
            first = std::min(first, entry.offset);
            end = std::max(end, entry.offset + entry.size);
            return &entry;
        }
        return nullptr;
    }

    [[nodiscard]] Opt<ByteSpan> View(ByteSpan bytes, const formats::EmiEntry* entry) const {
        if (!entry) return std::nullopt;
        return bytes.subspan(static_cast<usize>(entry->offset - first), entry->size);
    }
};

// The three retail tables sit together near the archive's end. Validate the entire TOC, then
// read their covering window in one request. The returned spans borrow scratch until its next use.
[[nodiscard]] Opt<AreaPayloads> ReadArea(const io::ByteSource& source, const CompileOptions& options,
                                         std::vector<byte>& scratch) {
    if (source.size() == 0u || !std::in_range<usize>(source.size())) return std::nullopt;
    std::array<byte, formats::kEmiSectorSize> header;
    const auto count = std::min(static_cast<usize>(source.size()), header.size());
    if (!io::ReadExact(source, 0u, core::MutByteSpan{header}.first(count))) return std::nullopt;
    if (count < header.size()) return AreaPayloads{};
    const auto toc = formats::ParseEmiToc(header, source.size());

    AreaWindow window;
    const auto* map = window.Select(toc, options.parse_areas, kUsaAddresses.map);
    const auto* encounters = window.Select(toc, options.parse_encounters, kUsaAddresses.encounters);
    const auto* messages = window.Select(toc, options.parse_dialogues, kUsaAddresses.messages);
    if (window.end < window.first) return AreaPayloads{};
    scratch.resize(static_cast<usize>(window.end - window.first));
    if (!io::ReadExact(source, window.first, scratch)) return std::nullopt;
    return AreaPayloads{.map = window.View(scratch, map),
                        .encounters = window.View(scratch, encounters),
                        .messages = window.View(scratch, messages)};
}

[[nodiscard]] u32 ParseAreaIndex(StrView lower) noexcept {
    constexpr StrView kAreaStem = "area";
    constexpr u32 kDecimalRadix = 10u;
    const usize pos = lower.rfind(kAreaStem);
    if (pos == Str::npos) return 0u;
    u32 val = 0u;
    for (const char c : lower.substr(pos + kAreaStem.size())) {
        if (c < '0' || c > '9') break;
        val = val * kDecimalRadix + static_cast<u32>(c - '0');
    }
    return val;
}

struct DecodedDialogue {
    Str text{};
    std::vector<Str> choices{};
};

void AppendDialogueControl(Str& text, sdk::l10n::TextCode code) {
    using sdk::l10n::TextCode;
    switch (code) {
    case TextCode::Newline:
        text.push_back('\n');
        break;
    case TextCode::Page:
        text.push_back('\f');
        break;
    case TextCode::Number:
        text += "{number}";
        break;
    case TextCode::Variable:
        text += "{var}";
        break;
    case TextCode::Insert:
        text += "{char}";
        break;
    default:
        break;
    }
}

void AppendDialogueCharacter(Str& text, char32_t ch) {
    if (ch == U'：')
        text.push_back(':');
    else if (ch == U'，')
        text.push_back(',');
    else if (ch < kAsciiLimit)
        text.push_back(static_cast<char>(ch));
}

struct DialogueBuilder {
    DecodedDialogue result;
    Str current;
    usize remaining = 0u;
    bool selecting = false;

    [[nodiscard]] bool FinishChoice() {
        if (!selecting) return false;
        if (!current.empty()) result.choices.push_back(std::move(current));
        current.clear();
        if (remaining <= 1u) return false;
        --remaining;
        return true;
    }

    [[nodiscard]] bool Control(const sdk::l10n::TextControl& op) {
        using sdk::l10n::TextCode;
        switch (op.code) {
        case TextCode::Choice:
            result.text = std::move(current);
            current.clear();
            selecting = true;
            break;
        case TextCode::Box:
            if (!selecting) break;
            if (!op.operand) return false;
            remaining = std::to_integer<usize>(*op.operand) & kChoiceCountMask;
            break;
        case TextCode::End:
        case TextCode::BoxEnd:
            return FinishChoice();
        default:
            AppendDialogueControl(current, op.code);
        }
        return true;
    }
};

[[nodiscard]] DecodedDialogue DecodeFieldDialogue(ByteSpan bytes) {
    const auto decoded = sdk::l10n::DecodeText(sdk::l10n::TextEncoding::Message, bytes);
    DialogueBuilder dialogue{};
    for (const auto& token : decoded.tokens) {
        if (const auto* ch = std::get_if<char32_t>(&token)) {
            AppendDialogueCharacter(dialogue.current, *ch);
        } else if (const auto* control = std::get_if<sdk::l10n::TextControl>(&token)) {
            if (!dialogue.Control(*control)) break;
        }
    }
    if (!dialogue.selecting) dialogue.result.text = std::move(dialogue.current);
    return std::move(dialogue.result);
}

void CompileMap(ByteSpan bytes, AreaPrototype& area) {
    const auto parsed_area = formats::ParseArea(bytes);
    const auto& layout = parsed_area.Layout();
    area.width = layout.width;
    area.height = layout.height;
    area.tile_count = static_cast<u32>(layout.tiles.size());
    area.cell_count = static_cast<u32>(layout.cells.size());
}

[[nodiscard]] LootEntry MakeLoot(formats::EnemyItem item) {
    if (!item.ValidFor(formats::kUsaShops.category_sizes)) throw std::runtime_error("invalid enemy loot item");
    return LootEntry{
        .item_index = item.index,
        .category = item.category,
        .rate = item.rate,
        .flags = item.flags,
    };
}

class AreaCompiler {
public:
    AreaCompiler(ByteSpan battle_payload, usize ability_count, PrototypeCatalog& out)
        : m_battle_payload(battle_payload), m_ability_count(ability_count), m_out(out) {}

    void Compile(StrView path, const AreaPayloads& payloads, bool parse_areas);

private:
    // The on-disc action and initial skill slots both store byte IDs.
    using SkillSet = std::bitset<std::numeric_limits<u8>::max() + 1u>;
    [[nodiscard]] u32 PatternAt(u8 index) const;
    void AddSkills(EnemyPrototype& unit, Span<const u8> ids, SkillSet& seen) const;
    void CompileActions(EnemyPrototype& unit, const formats::Enemy& raw) const;
    void CompileEnemy(const formats::Enemy& raw, AreaPrototype& area);
    void CompileEncounters(ByteSpan bytes, AreaPrototype& area);
    void CompileDialogue(ByteSpan bytes, AreaPrototype& area);

    ByteSpan m_battle_payload;
    usize m_ability_count;
    PrototypeCatalog& m_out;
    u32 m_next_enemy = 0u;
    u32 m_next_formation = 0u;
    u32 m_next_boss = 0u;
    u32 m_next_dialogue = 0u;
};

u32 AreaCompiler::PatternAt(u8 index) const {
    constexpr usize kTableOffset = kEnemyPatternTableAddr - kUsaAddresses.modules[0];
    if (index >= kEnemyPatternCount || kTableOffset + index >= m_battle_payload.size()) {
        throw std::runtime_error("invalid enemy AI decision pattern");
    }
    return std::to_integer<u32>(m_battle_payload[kTableOffset + index]);
}

void AreaCompiler::AddSkills(EnemyPrototype& unit, Span<const u8> ids, SkillSet& seen) const {
    for (const u8 skill : ids) {
        if (skill == 0u) continue;
        if (skill >= m_ability_count) throw std::runtime_error("unknown enemy skill index");
        if (seen.test(skill)) continue;
        seen.set(skill);
        unit.skills.push_back(skill);
    }
}

void AreaCompiler::CompileActions(EnemyPrototype& unit, const formats::Enemy& raw) const {
    unit.is_boss =
        unit.special_id != 0u && raw.unknown_15[1u] == kBossMarkerByte && raw.unknown_15[2u] == kBossMarkerByte;
    unit.action_flags = raw.target;
    unit.decision_pattern = PatternAt(raw.choice_ai);
    unit.initial_skills.assign(raw.initial_skills.begin(), raw.initial_skills.end());
    SkillSet seen;
    AddSkills(unit, raw.initial_skills, seen);
    for (const auto& act : raw.actions) {
        if (act.condition == kUnusedEnemyActionCondition) continue;
        EnemyReactionSpec rx{};
        rx.condition = act.condition;
        rx.modifier = act.parameters[0u];
        rx.mask = act.parameters[1u];
        rx.value = act.parameters[2u];
        rx.pattern = PatternAt(act.parameters[kActionPatternOffset]);
        rx.skills.assign(act.skills.begin(), act.skills.end());
        AddSkills(unit, act.skills, seen);
        unit.reactions.push_back(std::move(rx));
    }
}

void AreaCompiler::CompileEnemy(const formats::Enemy& raw, AreaPrototype& area) {
    EnemyPrototype unit{};
    unit.id = std::format("enemy_{}", m_next_enemy++);
    unit.retail_index = raw.id;
    unit.area_path = area.emi_path;
    unit.name = catalog_text::DecodeNameBytes(std::as_bytes(std::span{raw.name}));
    unit.level = raw.level;
    unit.hp = raw.hp;
    unit.ap = raw.ap;
    unit.power = raw.power;
    unit.defense = raw.defense;
    unit.agility = raw.agility;
    unit.intelligence = raw.intellect;
    unit.exp = raw.experience;
    unit.zenny = raw.zenny;
    unit.drop = MakeLoot(raw.drop);
    unit.steal = MakeLoot(raw.steal);
    unit.resistances.assign(raw.resistances.begin(), raw.resistances.end());
    unit.special_id = raw.unknown_81[kSpecialIdOffset];
    if (raw.hp != std::numeric_limits<u16>::max()) CompileActions(unit, raw);
    const bool is_boss = unit.is_boss;
    BossPrototype boss{};
    if (is_boss) {
        boss.id = std::format("boss_{}", m_next_boss++);
        boss.enemy_id = unit.id;
        boss.retail_index = unit.retail_index;
        boss.special_id = unit.special_id;
        boss.area_path = unit.area_path;
        boss.name = unit.name;
        boss.level = unit.level;
        boss.hp = unit.hp;
        boss.ap = unit.ap;
        boss.exp = unit.exp;
        boss.zenny = unit.zenny;
    }
    if (auto r = m_out.Extend(std::move(unit)); !r) throw std::runtime_error(r.error());
    if (is_boss) {
        if (auto r = m_out.Extend(std::move(boss)); !r) throw std::runtime_error(r.error());
    }
    ++area.enemy_count;
}

void AreaCompiler::CompileEncounters(ByteSpan bytes, AreaPrototype& area) {
    const auto block = formats::ParseEncounters(bytes);
    for (usize slot = 0u; slot < block.encounters.size(); ++slot) {
        const auto& encounter = block.encounters[slot];
        if (encounter.rate == 0u) continue;
        FormationPrototype form{};
        form.id = std::format("formation_{}", m_next_formation++);
        form.area_path = area.emi_path;
        form.encounter_slot = static_cast<u32>(slot);
        form.rate = encounter.rate;
        form.enemy_slots.assign(encounter.enemies.begin(), encounter.enemies.end());
        std::erase(form.enemy_slots, kEmptyEnemySlot);
        if (auto result = m_out.Extend(std::move(form)); !result) throw std::runtime_error(result.error());
        ++area.encounter_count;
    }
    for (const auto& raw : block.enemies) {
        if (raw.hp != 0u) CompileEnemy(raw, area);
    }
}

void AreaCompiler::CompileDialogue(ByteSpan bytes, AreaPrototype& area) {
    const auto msgs = formats::ParseMessages(bytes);
    for (usize slot = 0u; slot < msgs.slots.size(); ++slot) {
        if (!msgs.slots[slot].has_value()) continue;
        const usize msg_idx = *msgs.slots[slot];
        if (msg_idx >= msgs.messages.size()) continue;
        DecodedDialogue dec = DecodeFieldDialogue(msgs.messages[msg_idx]);
        if (dec.text.empty() && dec.choices.empty()) continue;
        DialoguePrototype dlg{};
        dlg.id = std::format("dlg_{:03}_{}", area.area_index, m_next_dialogue++);
        dlg.area_path = area.emi_path;
        dlg.message_slot = static_cast<u32>(slot);
        dlg.text = std::move(dec.text);
        dlg.choices = std::move(dec.choices);
        if (auto r = m_out.Extend(std::move(dlg)); !r) throw std::runtime_error(r.error());
        ++area.dialogue_count;
    }
}

void AreaCompiler::Compile(StrView path, const AreaPayloads& payloads, bool parse_areas) {
    AreaPrototype area{};
    area.emi_path = core::ToLowerAscii(path);
    area.area_index = ParseAreaIndex(area.emi_path);
    area.id = std::format("area_{:03}", area.area_index);
    if (payloads.map) CompileMap(*payloads.map, area);
    if (payloads.encounters) CompileEncounters(*payloads.encounters, area);
    if (payloads.messages) CompileDialogue(*payloads.messages, area);
    if (parse_areas) {
        if (auto result = m_out.Extend(std::move(area)); !result) throw std::runtime_error(result.error());
    }
}

} // namespace

Str catalog_text::ImportedDialogueKey(StrView area_path, u32 slot) {
    const auto slash = area_path.find_last_of("/\\");
    if (slash != StrView::npos) area_path.remove_prefix(slash + 1u);
    const auto stem = area_path.substr(0u, area_path.rfind('.'));
    return std::format("game.dialogue.{}.{}", core::ToLowerAscii(stem), slot);
}

// Imported text is presentation data only. The game still owns its bytecode,
// timing, choices and substitutions. Leave unresolved control flows native.
Str catalog_text::DialogueDisplayText(StrView translation) {
    Str text;
    text.reserve(translation.size());
    while (!translation.empty()) {
        const auto start = translation.find_first_of("{}");
        if (start == StrView::npos || translation[start] != '{') return {};
        text += translation.substr(0u, start);
        translation.remove_prefix(start + 1u);
        const auto end = translation.find('}');
        if (end == StrView::npos) return {};
        const auto control = translation.substr(0u, end);
        translation.remove_prefix(end + 1u);
        if (control == "END") {
            while (translation.starts_with("{END}")) translation.remove_prefix(StrView{"{END}"}.size());
            return translation.empty() ? text : Str{};
        }
        if (control == "NEWLINE" || control == "NL")
            text += '\n';
        else if (control == "PAGE")
            text += '\f';
        else if (control != "WAIT" && control != "NOCOLOR" && control != "GAP" && control != "NOP09" &&
                 !control.starts_with("COLOR:") && !control.starts_with("SE:") && !control.starts_with("BOX:"))
            return {};
    }
    return {};
}

void DiscContentCompiler::CompileAreas(const DiscContentReader& reader, const CompileOptions& options,
                                       ByteSpan battle_payload, usize ability_count, PrototypeCatalog& catalog) {
    if (!reader.list_area_paths || !(options.parse_areas || options.parse_encounters || options.parse_dialogues))
        return;
    auto paths = reader.list_area_paths();
    std::ranges::sort(paths);
    AreaCompiler compiler{battle_payload, ability_count, catalog};
    std::vector<byte> scratch;
    for (const Str& path : paths) {
        const auto file = OpenArea(reader, path);
        if (!file) continue;
        if (const auto payloads = ReadArea(*file, options, scratch))
            compiler.Compile(path, *payloads, options.parse_areas);
    }
}

} // namespace bof3::data
