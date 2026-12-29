// [bof3:story.characters] Field party preset catalog (PLCHAR).
// Source: bof3-decomp src/overlays/plchar/
#include <bof3/story/encounters/characters.hpp>

#include <algorithm>
#include <array>

namespace bof3::story {
namespace {

const std::array<FieldPartyPreset, kFieldPartyPresetCount>& FieldPartyPresetsCatalog() {
    static const std::array<FieldPartyPreset, kFieldPartyPresetCount> field_party_presets{{
        {0x012u, "plp012", {CharacterForm::RyuChild, CharacterForm::NinaChild, CharacterForm::Garr}},
        {0x015u, "plp015", {CharacterForm::RyuChild, CharacterForm::NinaChild, CharacterForm::Momo}},
        {0x016u, "plp016", {CharacterForm::RyuChild, CharacterForm::NinaChild, CharacterForm::Peco}},
        {0x025u, "plp025", {CharacterForm::RyuChild, CharacterForm::Garr, CharacterForm::Momo}},
        {0x026u, "plp026", {CharacterForm::RyuChild, CharacterForm::Garr, CharacterForm::Peco}},
        {0x034u, "plp034", {CharacterForm::RyuChild, CharacterForm::Teepo, CharacterForm::Rei}},
        {0x056u, "plp056", {CharacterForm::RyuChild, CharacterForm::Momo, CharacterForm::Peco}},
        {0x247u, "plp247", {CharacterForm::Garr, CharacterForm::Rei, CharacterForm::RyuAdult}},
        {0x257u, "plp257", {CharacterForm::Garr, CharacterForm::Momo, CharacterForm::RyuAdult}},
        {0x267u, "plp267", {CharacterForm::Garr, CharacterForm::Peco, CharacterForm::RyuAdult}},
        {0x278u, "plp278", {CharacterForm::Garr, CharacterForm::RyuAdult, CharacterForm::NinaAdult}},
        {0x27Au, "plp27a", {CharacterForm::Garr, CharacterForm::RyuAdult, CharacterForm::None}},
        {0x349u, "plp349", {CharacterForm::Teepo, CharacterForm::Rei, CharacterForm::Whelp}},
        {0x457u, "plp457", {CharacterForm::Rei, CharacterForm::Momo, CharacterForm::RyuAdult}},
        {0x467u, "plp467", {CharacterForm::Rei, CharacterForm::Peco, CharacterForm::RyuAdult}},
        {0x478u, "plp478", {CharacterForm::Rei, CharacterForm::RyuAdult, CharacterForm::NinaAdult}},
        {0x567u, "plp567", {CharacterForm::Momo, CharacterForm::Peco, CharacterForm::RyuAdult}},
        {0x578u, "plp578", {CharacterForm::Momo, CharacterForm::RyuAdult, CharacterForm::NinaAdult}},
        {0x678u, "plp678", {CharacterForm::Peco, CharacterForm::RyuAdult, CharacterForm::NinaAdult}},
    }};
    return field_party_presets;
}

} // namespace

void RegisterFieldPartyPresets(ProgramRegistry<FieldPartyPreset>& registry) {
    for (const auto& preset : FieldPartyPresetsCatalog()) {
        registry.Register(preset.id, preset.name, preset);
    }
}

Opt<u32> FindFieldPartyPresetId(const ProgramRegistry<FieldPartyPreset>& registry,
                                std::array<CharacterForm, kPartyGroupSlots> members) noexcept {
    for (const auto& entry : registry.Entries()) {
        if (entry.program.members == members) {
            return entry.id;
        }
    }
    // Rotating the field leader keeps the same party program. Explicit slot orders take precedence.
    for (const auto& entry : registry.Entries()) {
        if (std::ranges::is_permutation(entry.program.members, members)) return entry.id;
    }
    return std::nullopt;
}

} // namespace bof3::story
