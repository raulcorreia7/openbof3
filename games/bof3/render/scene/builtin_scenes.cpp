#include "builtin_scenes.hpp"

#include <bof3/assets/schema/serde.hpp>
#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/field/fishing_controller.hpp>
#include <engine/core/bytes.hpp>

#include "host_internal.hpp"
#include "scene_frame_codec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <utility>

namespace bof3::scene {
namespace {

using bof3::serde::BinaryReader;
using bof3::serde::BinaryWriter;

template <typename StateT, SceneKind KindV> class BuiltinSceneNodeBase : public IScene {
public:
    BuiltinSceneNodeBase() = default;
    explicit BuiltinSceneNodeBase(StateT initial) : m_initial(std::move(initial)), m_has_initial(true) {}

    [[nodiscard]] Opt<SceneKind> BuiltinKind() const noexcept override { return KindV; }

    void OnEnter(SceneHost& host) override {
        m_is_suspended = false;
        if (m_has_initial) {
            host.ActiveScene().template emplace<StateT>(std::move(m_initial));
            m_has_initial = false;
        } else {
            host.ActiveScene().template emplace<StateT>();
        }
    }

    void OnExit(SceneHost& /*host*/) override { m_is_suspended = false; }

    void OnSuspend(SceneHost& host) override {
        if (auto* active = std::get_if<StateT>(&host.ActiveScene())) {
            m_suspended = std::move(*active);
            m_is_suspended = true;
            host.ActiveScene().template emplace<CustomScenePlaceholder>();
        }
    }

    void OnResume(SceneHost& host) override {
        if (m_is_suspended) {
            host.ActiveScene().template emplace<StateT>(std::move(m_suspended));
            m_is_suspended = false;
        }
    }

protected:
    [[nodiscard]] const StateT* ResolveState(const SceneHost& host) const noexcept {
        return m_is_suspended ? &m_suspended : std::get_if<StateT>(&host.ActiveScene());
    }

    [[nodiscard]] StateT* ResolveActiveState(SceneHost& host) noexcept {
        return std::get_if<StateT>(&host.ActiveScene());
    }

    StateT m_initial{};
    StateT m_suspended{};
    bool m_has_initial = false;
    bool m_is_suspended = false;
};

template <typename StateT, typename Traits>
class BuiltinSceneNode final : public BuiltinSceneNodeBase<StateT, Traits::kKind> {
public:
    using Base = BuiltinSceneNodeBase<StateT, Traits::kKind>;
    using Base::Base;

    [[nodiscard]] StrView SceneId() const noexcept override { return Traits::kId; }

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if (auto* st = this->ResolveActiveState(host)) Traits::Step(host, *st, input);
    }

    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 alpha) const override {
        if (const auto* st = this->ResolveState(host)) Traits::Render(host, services, *st, alpha);
    }

    [[nodiscard]] bool SerializeFrame(const SceneHost& host, std::vector<byte>& out) const override {
        const auto* st = this->ResolveState(host);
        return st != nullptr && Traits::Serialize(host, *st, out);
    }

    [[nodiscard]] bool DeserializeFrame(SceneHost& host, ByteSpan payload) override {
        auto* st = this->ResolveActiveState(host);
        return st != nullptr && Traits::Deserialize(host, *st, payload);
    }
};

constexpr StrView kSceneIdShisu = "bof3.shisu";
constexpr u32 kDragonGeneFlagBase = 1024u;
constexpr u32 kAbilityHeal = 70u;
constexpr u32 kAbilityProtect = 82u;
constexpr u32 kAbilitySpeed = 84u;
constexpr u32 kAbilityMight = 85u;
constexpr u32 kAbilitySilence = 87u;
constexpr u32 kAbilityBlunt = 89u;
constexpr u32 kAbilityWeaken = 90u;
constexpr u32 kAbilityFlare = 91u;
constexpr u32 kAbilityFireblast = 92u;
constexpr u32 kAbilityFrost = 94u;
constexpr u32 kAbilityJolt = 97u;
constexpr u32 kAbilityCyclone = 100u;
constexpr u32 kAbilityKyrie = 105u;
constexpr u32 kAbilityWeretiger = 64u;
constexpr u32 kAbilityPilfer = 65u;
constexpr u32 kAbilityFireBreath = 46u;
constexpr u32 kAbilityRest = 117u;
constexpr u32 kAbilityPyrokinesis = 155u;

void GrantStarterAbilitiesForCharacter(party::Character& ch, bof3::core::FlagBank& flags) {
    const usize name_len = ::strnlen(ch.identity.name.data(), ch.identity.name.size());
    const StrView name{ch.identity.name.data(), name_len};
    const auto learn = [&](std::initializer_list<u32> ids) {
        for (const u32 ab : ids) (void)ch.progression.AddAbility(ab);
    };
    const bool is_ryu = ch.identity.character_id == 0u || name == "Ryu";
    if (is_ryu) {
        (void)ch.progression.AddAbility(battle::kAbilityAccession);
        if (ch.progression.learned_abilities.size() <= 1u) {
            learn({kAbilityHeal, kAbilityProtect});
        }
        flags.Set(kDragonGeneFlagBase);
        const ::core::StrID flame_id{"flame"};
        if (!std::ranges::contains(ch.dragon_genes.unlocked_genes, flame_id)) {
            ch.dragon_genes.unlocked_genes.push_back(flame_id);
        }
        return;
    }
    if (!ch.progression.learned_abilities.empty()) return;
    if (ch.identity.character_id == 1u || name == "Nina") {
        learn({kAbilityFrost, kAbilityCyclone, kAbilityJolt, kAbilityWeaken, kAbilityBlunt});
    } else if (ch.identity.character_id == 2u || name == "Rei") {
        learn({kAbilityWeretiger, kAbilityPilfer, kAbilityJolt, kAbilitySpeed});
    } else if (ch.identity.character_id == 3u || name == "Teepo") {
        learn({kAbilityFlare, kAbilityHeal, kAbilitySilence});
    } else if (ch.identity.character_id == 4u || name == "Momo") {
        learn({kAbilityHeal, kAbilityMight, kAbilityProtect, kAbilitySpeed, kAbilityFlare});
    } else if (ch.identity.character_id == 5u || name == "Peco") {
        learn({kAbilityFireBreath, kAbilityRest, kAbilityFrost});
    } else if (ch.identity.character_id == 6u || name == "Garr") {
        learn({kAbilityPyrokinesis, kAbilityKyrie, kAbilityFireblast, kAbilityFlare});
    }
}

void EnsureStarterPartyAbilities(SceneHost& host) {
    auto seed_list = [&](Span<const CharacterId> ids) {
        for (const CharacterId cid : ids) {
            if (auto* ch = host.Roster().Find(cid)) GrantStarterAbilitiesForCharacter(*ch, host.Flags());
        }
    };
    seed_list(host.Roster().active_members);
    seed_list(host.Roster().reserve_members);
}

struct BattleTraits {
    static constexpr StrView kId = kSceneIdBattle;
    static constexpr SceneKind kKind = SceneKind::Battle;
    static void Step(SceneHost& h, BattleScene& s, const SceneTickInput& in) {
        if (s.anim_tick == 0u) EnsureStarterPartyAbilities(h);
        h.StepBattleScene(s, in);
    }
    static void Render(const SceneHost& h, const sdk::HostServiceTable* sv, const BattleScene& s, f64 alpha) {
        h.RenderBattleScene(sv, s, alpha);
    }
    static bool Serialize(const SceneHost&, const BattleScene& s, std::vector<byte>& out) {
        return SerializeBattleStatePayload(s, out);
    }
    static bool Deserialize(SceneHost& h, BattleScene& s, ByteSpan p) { return DeserializeBattleStatePayload(h, s, p); }
};

struct CampTraits {
    static constexpr StrView kId = kSceneIdCamp;
    static constexpr SceneKind kKind = SceneKind::Camp;
    static void Step(SceneHost& h, CampSceneState& s, const SceneTickInput& in) { h.StepCampScene(s, in); }
    static void Render(const SceneHost& h, const sdk::HostServiceTable* sv, const CampSceneState& s, f64 /*alpha*/) {
        h.RenderCampScene(sv, s);
    }
    static bool Serialize(const SceneHost&, const CampSceneState& s, std::vector<byte>& out) {
        BinaryWriter w{out};
        w.Scalar(kSimpleFrameVersion);
        w.Scalar(s.return_area_id);
        return true;
    }
    static bool Deserialize(SceneHost& h, CampSceneState& s, ByteSpan p) {
        BinaryReader r{p};
        u8 ver = 0u;
        u16 ret_area = 0u;
        if (!r.Scalar(ver) || ver != kSimpleFrameVersion || !r.Scalar(ret_area) || r.pos != r.in.size()) return false;
        s.return_area_id = ret_area;
        s.scene.Enter(ret_area, h.CurrentArea(), h.Roster(), {});
        return true;
    }
};

struct MenuTraits {
    static constexpr StrView kId = kSceneIdMenu;
    static constexpr SceneKind kKind = SceneKind::Menu;
    static void Step(SceneHost& h, MenuScene& s, const SceneTickInput& in) { h.StepMenuScene(s, in); }
    static void Render(const SceneHost& h, const sdk::HostServiceTable* sv, const MenuScene& s, f64 /*alpha*/) {
        h.RenderMenuScene(sv, s);
    }
    static bool Serialize(const SceneHost&, const MenuScene& s, std::vector<byte>& out) {
        BinaryWriter w{out};
        w.Scalar(kSimpleFrameVersion);
        w.Scalar(static_cast<u8>(s.in_dungeon ? 1u : 0u));
        w.Scalar(static_cast<u8>(s.camp_menu.ActiveTab()));
        return true;
    }
    static bool Deserialize(SceneHost& h, MenuScene& s, ByteSpan p) {
        BinaryReader r{p};
        u8 ver = 0u;
        u8 in_dung = 0u;
        u8 tab = 0u;
        if (!r.Scalar(ver) || ver != kSimpleFrameVersion || !r.Scalar(in_dung) || !r.Scalar(tab) ||
            r.pos != r.in.size()) {
            return false;
        }
        s.in_dungeon = (in_dung != 0u);
        s.config.window_skin = h.WindowStyle();
        s.config.message_speed = h.MessageSpeed();
        s.config.stereo = !h.MonoSound();
        s.camp_menu.SetFormation(h.ActiveFormation());
        s.camp_menu.Open(static_cast<menu::CampMenuTab>(tab));
        return true;
    }
};

struct InnTraits {
    static constexpr StrView kId = kSceneIdInn;
    static constexpr SceneKind kKind = SceneKind::Inn;
    static void Step(SceneHost& h, InnScene& s, const SceneTickInput& in) { h.StepInnScene(s, in); }
    static void Render(const SceneHost& h, const sdk::HostServiceTable* sv, const InnScene& s, f64 /*alpha*/) {
        h.RenderInnScene(sv, s);
    }
    static bool Serialize(const SceneHost&, const InnScene&, std::vector<byte>& out) {
        BinaryWriter{out}.Scalar(kSimpleFrameVersion);
        return true;
    }
    static bool Deserialize(SceneHost&, InnScene& s, ByteSpan p) {
        if (!ValidateExactVersionPayload(p, 0u)) return false;
        s.controller.Open(menu::InnOffer{});
        return true;
    }
};

struct ShopTraits {
    static constexpr StrView kId = kSceneIdShop;
    static constexpr SceneKind kKind = SceneKind::Shop;
    static void Step(SceneHost& h, ShopScene& s, const SceneTickInput& in) { h.StepShopScene(s, in); }
    static void Render(const SceneHost& h, const sdk::HostServiceTable* sv, const ShopScene& s, f64 /*alpha*/) {
        h.RenderShopScene(sv, s);
    }
    static bool Serialize(const SceneHost&, const ShopScene&, std::vector<byte>& out) {
        BinaryWriter{out}.Scalar(kSimpleFrameVersion);
        return true;
    }
    static bool Deserialize(SceneHost&, ShopScene&, ByteSpan p) { return ValidateExactVersionPayload(p, 0u); }
};

struct WorldMapTraits {
    static constexpr StrView kId = kSceneIdWorldMap;
    static constexpr SceneKind kKind = SceneKind::WorldMap;
    static void Step(SceneHost& h, WorldMapScene& s, const SceneTickInput& in) { h.StepWorldMapScene(s, in); }
    static void Render(const SceneHost& h, const sdk::HostServiceTable* sv, const WorldMapScene& s, f64 /*alpha*/) {
        h.RenderWorldMapScene(sv, s);
    }
    static bool Serialize(const SceneHost&, const WorldMapScene& s, std::vector<byte>& out) {
        BinaryWriter w{out};
        w.Scalar(kSimpleFrameVersion);
        w.Scalar(s.world_area_id);
        return true;
    }
    static bool Deserialize(SceneHost& h, WorldMapScene& s, ByteSpan p) {
        BinaryReader r{p};
        u8 ver = 0u;
        u16 area_id = 0u;
        if (!r.Scalar(ver) || ver != kSimpleFrameVersion || !r.Scalar(area_id) || r.pos != r.in.size()) return false;
        s.world_area_id = area_id;
        const WorldMapContent* wm = h.Content() != nullptr ? &h.Content()->world_map : nullptr;
        (void)s.controller.EnterRegion(area_id, h.CurrentArea(), wm, 0u, &h.Bus());
        return true;
    }
};

struct FishingTraits {
    static constexpr StrView kId = kSceneIdFishing;
    static constexpr SceneKind kKind = SceneKind::Fishing;
    static void Step(SceneHost& h, FishingScene& s, const SceneTickInput& in) { h.StepFishingScene(s, in); }
    static void Render(const SceneHost& h, const sdk::HostServiceTable* sv, const FishingScene& s, f64 /*alpha*/) {
        h.RenderFishingScene(sv, s);
    }
    static bool Serialize(const SceneHost&, const FishingScene& s, std::vector<byte>& out) {
        BinaryWriter w{out};
        w.Scalar(kSimpleFrameVersion);
        w.Scalar(s.spot_index);
        return true;
    }
    static bool Deserialize(SceneHost& h, FishingScene& s, ByteSpan p) {
        BinaryReader r{p};
        u8 ver = 0u;
        u32 spot = 0u;
        if (!r.Scalar(ver) || ver != kSimpleFrameVersion || !r.Scalar(spot) || r.pos != r.in.size()) return false;
        s.spot_index = spot;
        if (h.Catalog().HasCatalog()) s.controller.HydrateFromCatalog(h.Catalog());
        (void)s.controller.EnterSpot(spot);
        return true;
    }
};

struct FairyVillageTraits {
    static constexpr StrView kId = kSceneIdFairyVillage;
    static constexpr SceneKind kKind = SceneKind::FairyVillage;
    static void Step(SceneHost& h, FairyVillageScene& s, const SceneTickInput& in) { h.StepFairyVillageScene(s, in); }
    static void Render(const SceneHost& h, const sdk::HostServiceTable* sv, const FairyVillageScene& s, f64 /*alpha*/) {
        h.RenderFairyVillageScene(sv, s);
    }
    static bool Serialize(const SceneHost&, const FairyVillageScene& s, std::vector<byte>& out) {
        BinaryWriter w{out};
        w.Scalar(kSimpleFrameVersion);
        w.Scalar(static_cast<u8>(s.zone));
        w.Scalar(static_cast<u32>(s.fairy_cursor));
        return true;
    }
    static bool Deserialize(SceneHost& h, FairyVillageScene& s, ByteSpan p) {
        BinaryReader r{p};
        u8 ver = 0u;
        u8 zone = 0u;
        u32 cursor = 0u;
        if (!r.Scalar(ver) || ver != kSimpleFrameVersion || !r.Scalar(zone) || !r.Scalar(cursor) ||
            r.pos != r.in.size()) {
            return false;
        }
        s.zone = static_cast<field::CommuZone>(zone % field::kCommuOverlayCount);
        s.fairy_cursor = cursor;
        if (h.Catalog().HasCatalog()) s.controller.HydrateFromCatalog(h.Catalog());
        s.controller.SetActiveZone(s.zone);
        return true;
    }
};

[[nodiscard]] std::vector<byte> ReadSceneAsset(const sdk::HostServiceTable* services, const char* path) {
    const auto vfs = sdk::HostServices{services}.VFS();
    sdk::FileStat info{};
    if (!vfs.StatFile(path, &info) || !info.exists || info.is_directory || info.size == 0u ||
        !std::in_range<usize>(info.size))
        return {};
    std::vector<byte> data(static_cast<usize>(info.size));
    usize read = 0u;
    if (!vfs.ReadFile(path, reinterpret_cast<u8*>(data.data()), data.size(), &read) || read != data.size()) return {};
    return data;
}

void PlayScore(const SceneHost& host, const sdk::HostServiceTable* services, u32 cue) {
    const auto* content = host.Content();
    if (content && cue < content->score_media_ids.size() && content->score_media_ids[cue] != 0u) {
        (void)sdk::HostServices{services}.Audio().PlayMusic(content->score_media_ids[cue]);
    }
}

class TitleSceneNode final : public IScene {
public:
    explicit TitleSceneNode(const sdk::HostServiceTable* services = nullptr) : m_services(services) {}
    [[nodiscard]] StrView SceneId() const noexcept override { return kSceneIdTitle; }
    [[nodiscard]] Opt<SceneKind> BuiltinKind() const noexcept override { return SceneKind::Title; }

    void OnEnter(SceneHost& host) override { (void)host.ActiveScene().emplace<TitleScene>(); }
    void OnExit(SceneHost& /*host*/) override {}
    void OnSuspend(SceneHost& host) override {
        if (const auto* st = std::get_if<TitleScene>(&host.ActiveScene())) {
            m_saved_config = st->config;
            m_has_saved_config = true;
            host.ActiveScene().emplace<CustomScenePlaceholder>();
        }
    }
    void OnResume(SceneHost& host) override {
        auto& st = host.ActiveScene().emplace<TitleScene>();
        st.overlay.Reset(host.HeroName(), nullptr, host.SpuSynth());
        if (m_has_saved_config) {
            st.config = m_saved_config;
            m_has_saved_config = false;
        }
    }
    void Tick(SceneHost& host, const SceneTickInput& input) override {
        using ui::title::TitleAnimPhase;
        using ui::title::TitleStage;
        auto* st = std::get_if<TitleScene>(&host.ActiveScene());
        if (!st) return;
        auto& overlay = st->overlay;
        if (std::exchange(m_boot, false) && overlay.Stage() == TitleStage::TitleScreen) {
            OpenLogo(host, overlay);
        }
        if (m_attract) {
            if (input.pressed != 0u || ++m_timer >= kAttractTicks) {
                m_attract.reset();
                m_timer = 0u;
                overlay.Reset(host.HeroName(), nullptr, host.SpuSynth());
                PlayScore(host, m_services, 0u);
            } else {
                const f32 progress = static_cast<f32>(m_timer) / kAttractTicks;
                m_attract->controller.Camera().SnapCut({26.0f + 42.0f * progress, 0.0f, 8.5f});
            }
            return;
        }
        if (overlay.Stage() == TitleStage::TitleScreen && input.pressed == 0u) {
            if (overlay.AnimPhase() == TitleAnimPhase::AdvanceFade && ++m_timer < kMuralTicks) return;
            if (overlay.AnimPhase() == TitleAnimPhase::WaitStart && ++m_timer >= kPromptTicks) {
                m_timer = 0u;
                auto& field = m_attract.emplace();
                field.area_id = static_cast<u16>(story::Area::DaunaMineIntro);
                field.area_slug = "area004";
                host.PrepareRestoredFieldScene(field, Vec3{26.0f, 0.0f, 8.5f});
                field.curr_party_pos.clear();
                field.prev_party_pos.clear();
                host.Clock().play_clock = {};
                PlayScore(host, m_services, 6u);
                return;
            }
        }
        if (overlay.Stage() == TitleStage::Config) {
            Str hero = host.HeroName();
            EmitMenuNavigationSfx(host, input.repeated, input.pressed);
            const auto outcome = overlay.Tick(input.repeated, input.pressed, hero, st->config);
            if (outcome.result == ui::title::TitleFlowResult::EnterNewGame) StartNewGame(host, hero, st->config);
            return;
        }
        if (overlay.Stage() == TitleStage::LoadBrowser &&
            (input.pressed & (sdk::kInputPrevious | sdk::kInputNext)) != 0u) {
            constexpr u32 width = save::kPs1MemCardSlotCount;
            constexpr u32 last = std::numeric_limits<u32>::max() - width;
            const bool next = (input.pressed & sdk::kInputNext) != 0u;
            if ((next && m_slot_offset == last) || (!next && m_slot_offset == 0u)) return;
            if (m_slot_offset == 0u) m_first_page = overlay.MemoryCards();
            m_slot_offset = next ? m_slot_offset + width : m_slot_offset - width;
            if (m_slot_offset == 0u) {
                overlay.MemoryCards() = std::move(*m_first_page);
                m_first_page.reset();
            } else {
                RefreshSavedCards(host, overlay.MemoryCards(), m_slot_offset);
            }
            host.ShowToast(std::format("Slots {} to {}", m_slot_offset + 1u, m_slot_offset + width));
            return;
        }
        if (overlay.Stage() == TitleStage::LoadBrowser && (input.pressed & sdk::kInputConfirm) != 0u) {
            Str hero = host.HeroName();
            const auto outcome = overlay.Tick(input.repeated, input.pressed, hero, st->config);
            if (outcome.result == ui::title::TitleFlowResult::LoadSaveSlot &&
                !host.LoadFromSlot(m_slot_offset + outcome.load_slot, outcome.load_port)) {
                host.PlaySfxCue(sfx::kError);
                host.ShowToast("Could not load this save.");
            }
            return;
        }
        const auto phase = overlay.AnimPhase();
        const auto stage = overlay.Stage();
        host.StepTitleScene(*st, input);
        if (stage == TitleStage::StartMenu && overlay.Stage() == TitleStage::LoadBrowser)
            RefreshSavedCards(host, overlay.MemoryCards(), 0u);
        if (stage == TitleStage::LoadBrowser && overlay.Stage() != stage && m_first_page) {
            overlay.MemoryCards() = std::move(*m_first_page);
            m_first_page.reset();
            m_slot_offset = 0u;
        }
        if (stage == TitleStage::TitleScreen && (input.pressed != 0u || overlay.AnimPhase() != phase)) m_timer = 0u;
    }
    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 /*alpha*/) const override {
        if (m_attract)
            host.RenderFieldScene(services, *m_attract);
        else if (const auto* st = std::get_if<TitleScene>(&host.ActiveScene()))
            host.RenderTitleScene(services, *st);
    }
    [[nodiscard]] bool SerializeFrame(const SceneHost& /*host*/, std::vector<byte>& out) const override {
        BinaryWriter{out}.Scalar(kSimpleFrameVersion);
        return true;
    }
    [[nodiscard]] bool DeserializeFrame(SceneHost& host, ByteSpan payload) override {
        if (!ValidateExactVersionPayload(payload, 0u)) return false;
        if (auto* st = std::get_if<TitleScene>(&host.ActiveScene())) {
            st->overlay.Reset(host.HeroName(), nullptr, host.SpuSynth());
        }
        return true;
    }

private:
    // The host VFS ABI exposes whole-file reads. Keep the mounted data alive
    // for the movie decoder and let an explicitly supplied boot VFS take precedence.
    void OpenLogo(SceneHost& host, ui::title::TitleOverlay& overlay) {
        if (!sdk::SupportsVFS(m_services)) return;
        for (const auto* path : {"LOGO/CAPCOM30.STR", "logo/capcom30.str"}) {
            auto bytes = ReadSceneAsset(m_services, path);
            if (bytes.empty()) continue;
            std::vector<io::NamedBytes> files;
            files.push_back({Str{ui::title::kCapcomLogoStrPath}, std::move(bytes)});
            if (auto mount = io::MakeMemoryMount(std::move(files))) {
                m_vfs.Add(*mount);
                overlay.Reset(host.HeroName(), &m_vfs, host.SpuSynth());
            }
            break;
        }
    }

    static constexpr u32 kMuralTicks = 360u;
    static constexpr u32 kPromptTicks = 900u;
    static constexpr u32 kAttractTicks = 360u;
    const sdk::HostServiceTable* m_services = nullptr;
    io::Vfs m_vfs;
    Opt<FieldScene> m_attract;
    Opt<save::MemoryCardBrowser> m_first_page;
    u32 m_slot_offset = 0u;
    u32 m_timer = 0u;
    bool m_boot = true;
    ui::title::TitleConfigOptions m_saved_config{};
    bool m_has_saved_config = false;
};

constexpr StrView kEndingSceneId = "bof3.ending_credits";

// SCENA17 stores a pointer table interleaved with blank rows. Relative addresses
// are resolved only inside the credit strings, never into overlay code.
struct CreditLine {
    Str text;
    u8 color = 0u;
};

[[nodiscard]] std::vector<CreditLine> DecodeCredits(ByteSpan overlay) {
    constexpr u32 base = 0x801F6C00u;
    constexpr u32 text_begin = 4u;
    constexpr u32 text_end = 0xB14u;
    constexpr u32 table = 0x2C1Cu;
    constexpr u32 rows = 360u;
    if (overlay.size() < table + rows * sizeof(u32)) return {};
    std::vector<CreditLine> result;
    result.reserve(rows);
    for (u32 row = 0u; row < rows; ++row) {
        const auto address = ::core::LoadLe<u32>(overlay.data() + table + row * sizeof(u32));
        if (address == std::numeric_limits<u32>::max()) return result;
        auto& line = result.emplace_back();
        if (address == 0u) continue;
        if (address < base + text_begin || address >= base + text_end) return {};
        usize cursor = address - base;
        while (cursor < text_end && overlay[cursor] != byte{}) {
            const char ch = static_cast<char>(overlay[cursor++]);
            if (ch == '!' || ch == '#') {
                if (cursor >= text_end || overlay[cursor] == byte{}) return {};
                const char arg = static_cast<char>(overlay[cursor++]);
                if (ch == '!')
                    line.color = static_cast<u8>(arg - '0');
                else
                    line.text.push_back(arg);
            } else if (ch == '@') {
                line.text.append("CAPCOM");
            } else {
                line.text.push_back(ch);
            }
        }
        if (cursor == text_end) return {};
    }
    return {};
}

class EndingCreditsScene final : public IScene {
public:
    explicit EndingCreditsScene(const sdk::HostServiceTable* services = nullptr) : m_services(services) {}
    [[nodiscard]] StrView SceneId() const noexcept override { return kEndingSceneId; }
    [[nodiscard]] const char* ModeName(const SceneHost&) const noexcept override { return "EndingCredits"; }
    void OnEnter(SceneHost& host) override {
        host.ActiveScene().emplace<CustomScenePlaceholder>();
        m_field.area_id = static_cast<u16>(story::Area::EndGameSave);
        m_field.area_slug = "area199";
        host.PrepareRestoredFieldScene(m_field, Vec3{182.0f, 0.0f, 18.5f});
        m_field.prev_party_pos.clear();
        m_field.curr_party_pos.clear();
        UpdateCamera();
        LoadRoll();
    }
    void OnExit(SceneHost&) override { m_presenter.Unload(m_services); }
    void OnSuspend(SceneHost&) override {}
    void OnResume(SceneHost& host) override { host.ActiveScene().emplace<CustomScenePlaceholder>(); }

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if (m_step < kFlyover.size()) {
            if (++m_ticks >= kFlyover[m_step].ticks) {
                ++m_step;
                m_ticks = 0u;
                if (m_step == 3u) PlayScore(host, m_services, story::Id(story::Bgm::Ending));
                if (m_step == kFlyover.size()) StartRoll(host);
            }
            UpdateCamera();
            return;
        }
        if (!m_roll.finished) {
            if (m_lines.empty()) {
                LoadRoll();
                if (m_lines.empty()) {
                    host.ShowToast("Credits data unavailable.");
                    m_roll.finished = true;
                    return;
                }
            }
            if (story::StepEndingCredits(m_roll)) PlayScore(host, m_services, story::Id(story::Bgm::ClearSave));
            return;
        }
        if ((input.pressed & sdk::kInputCancel) != 0u) {
            if (m_confirm)
                m_confirm = false;
            else
                host.EnterTitle(nullptr);
            return;
        }
        if (!m_confirm) {
            if ((input.repeated & sdk::kInputLeft) != 0u && m_slot > 1u) --m_slot;
            if ((input.repeated & sdk::kInputRight) != 0u && m_slot < std::numeric_limits<u32>::max()) ++m_slot;
        }
        if ((input.pressed & sdk::kInputConfirm) == 0u) return;
        if (!m_confirm) {
            m_confirm = true;
        } else if (WriteClearSave(host, m_slot)) {
            host.EnterTitle(nullptr);
        } else {
            m_confirm = false;
            host.PlaySfxCue(sfx::kError);
            host.ShowToast("Could not save your cleared game.");
        }
    }

    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 alpha) const override {
        m_services = services;
        if (m_step < kFlyover.size()) {
            host.RenderFieldScene(services, m_field, alpha);
            return;
        }
        if (!m_presenter.IsUploaded() && host.Content()) (void)m_presenter.Upload(services, *host.Content());
        m_batch.Clear();
        m_batch.SetClearColor({0.0f, 0.0f, 0.0f, 1.0f});
        const auto canvas = ui::UICanvas::MakeCanvas(kDefaultViewportW, kDefaultViewportH);
        if (m_roll.finished) {
            const Str prompt = m_confirm ? std::format("Write Clear Save to slot {}?", m_slot)
                                         : std::format("Clear Save   <  {}  >", m_slot);
            (void)m_presenter.DrawText(m_batch, canvas, 32.0f, 100.0f, 12.0f, prompt);
            (void)m_presenter.DrawText(m_batch, canvas, 32.0f, 126.0f, 10.0f,
                                       m_confirm ? "Confirm / Back" : "Choose slot / Cancel to title");
        } else {
            for (u32 row = 0; row < story::kCreditsLayout.visible_rows; ++row) {
                const usize index = m_roll.line_index + row;
                if (index >= m_lines.size()) break;
                const auto& line = m_lines[index];
                if (line.text.empty()) continue;
                const auto y =
                    static_cast<f32>(row * story::kCreditsLayout.line_height_px) - static_cast<f32>(m_roll.scroll_px);
                const sdk::ColorRGBA tint =
                    line.color == 0u ? sdk::ColorRGBA{1, 1, 1, 1} : sdk::ColorRGBA{1.0f, 0.9f, 0.6f, 1.0f};
                (void)m_presenter.DrawText(m_batch, canvas, 16.0f, y, 12.0f, line.text, tint);
            }
        }
        (void)m_batch.Submit(services);
    }

    [[nodiscard]] bool SerializeFrame(const SceneHost&, std::vector<byte>& out) const override {
        BinaryWriter w{out};
        w.Scalar(kSimpleFrameVersion);
        w.Scalar(m_step);
        w.Scalar(m_ticks);
        w.Scalar(m_roll.line_index);
        w.Scalar(m_roll.scroll_px);
        w.Scalar(m_slot);
        w.Scalar(static_cast<u8>(m_roll.finished));
        return true;
    }
    [[nodiscard]] bool DeserializeFrame(SceneHost&, ByteSpan payload) override {
        BinaryReader r{payload};
        u8 version = 0u;
        u8 finished = 0u;
        if (!r.Scalar(version) || version != kSimpleFrameVersion || !r.Scalar(m_step) || m_step > kFlyover.size() ||
            !r.Scalar(m_ticks) || (m_step < kFlyover.size() && m_ticks >= kFlyover[m_step].ticks) ||
            !r.Scalar(m_roll.line_index) || !r.Scalar(m_roll.scroll_px) ||
            m_roll.scroll_px >= story::kCreditsLayout.line_height_px || !r.Scalar(m_slot) || m_slot == 0u ||
            !r.Scalar(finished) || finished > 1u || r.pos != r.in.size())
            return false;
        m_roll.finished = finished != 0u;
        UpdateCamera();
        return true;
    }

private:
    // SCENA17 camera targets in field cells, with the original fixed-angle pitch.
    struct Shot {
        u32 ticks;
        f32 x;
        f32 height;
        i16 pitch;
    };
    static constexpr std::array<Shot, 16> kFlyover{{{1, 182, 6, -740},
                                                    {1, 182, 6, -740},
                                                    {90, 182, 6, -740},
                                                    {30, 176, 6, -740},
                                                    {128, 160, 6, -362},
                                                    {96, 148, 6, -362},
                                                    {64, 140, 6, -682},
                                                    {448, 84, 6, -682},
                                                    {384, 60, 4.5f, -682},
                                                    {224, 46, 8.4375f, -682},
                                                    {128, 38, 8.4375f, -810},
                                                    {208, 25, 10.5f, -810},
                                                    {100, 25, 10.5f, -810},
                                                    {121, 25, 25.625f, -810},
                                                    {15, 25, 25.625f, -810},
                                                    {60, 25, 25.625f, -810}}};
    void UpdateCamera() {
        if (m_step >= kFlyover.size()) return;
        const auto& shot = kFlyover[m_step];
        const auto& prev = kFlyover[m_step == 0u ? 0u : m_step - 1u];
        const auto t = static_cast<f32>(m_ticks + 1u) / static_cast<f32>(shot.ticks);
        const auto pitch = static_cast<i16>(std::lerp(static_cast<f32>(prev.pitch), static_cast<f32>(shot.pitch), t));
        m_field.controller.Camera().Reset({std::lerp(prev.x, shot.x, t), std::lerp(prev.height, shot.height, t), 19.5f},
                                          m_step < 4u ? 300 : 512, pitch);
    }
    void LoadRoll() {
        for (const auto* path : {"emi/scenario/scena17/00", "emi/scenario/scena17/00.bin"}) {
            m_lines = DecodeCredits(ReadSceneAsset(m_services, path));
            if (!m_lines.empty()) break;
        }
        m_roll.total_lines = static_cast<u32>(m_lines.size());
    }
    void StartRoll(const SceneHost& host) {
        const auto audio = sdk::HostServices{m_services}.Audio();
        (void)audio.StopMusic();
        constexpr usize vocal = 8u;
        if (const auto* content = host.Content();
            content && content->xa_media_ids.size() > vocal && content->xa_media_ids[vocal] != 0u) {
            (void)audio.PlayMusic(content->xa_media_ids[vocal], 1.0f, false);
        }
    }

    mutable const sdk::HostServiceTable* m_services = nullptr;
    mutable ui::RetailUiPresenter m_presenter;
    mutable ui::UiDrawBatch m_batch;
    FieldScene m_field{};
    std::vector<CreditLine> m_lines;
    story::EndingCreditsState m_roll{};
    u32 m_step = 0u;
    u32 m_ticks = 0u;
    u32 m_slot = 1u;
    bool m_confirm = false;
};

class FieldSceneNode final : public BuiltinSceneNodeBase<FieldScene, SceneKind::Field> {
public:
    FieldSceneNode() = default;
    FieldSceneNode(FieldScene initial, const FieldMap* area, u32 area_index)
        : BuiltinSceneNodeBase(std::move(initial)), m_suspended_area(area), m_suspended_area_index(area_index) {}

    [[nodiscard]] StrView SceneId() const noexcept override {
        if (m_is_suspended && IsDevRoomArea(m_suspended.area_id)) return kSceneIdDevRoom;
        if (m_has_initial && IsDevRoomArea(m_initial.area_id)) return kSceneIdDevRoom;
        return m_dev_room_flag ? kSceneIdDevRoom : kSceneIdField;
    }

    void OnEnter(SceneHost& host) override {
        BuiltinSceneNodeBase::OnEnter(host);
        if (const auto* f = ResolveActiveState(host)) m_dev_room_flag = IsDevRoomArea(f->area_id);
    }

    void OnSuspend(SceneHost& host) override {
        if (const auto* f = ResolveActiveState(host)) {
            m_dev_room_flag = IsDevRoomArea(f->area_id);
            m_suspended_area = host.CurrentArea();
            m_suspended_area_index = host.CurrentAreaIndex();
        }
        BuiltinSceneNodeBase::OnSuspend(host);
    }

    void OnResume(SceneHost& host) override {
        BuiltinSceneNodeBase::OnResume(host);
        host.RestoreSuspendedFieldArea(m_suspended_area, m_suspended_area_index);
        if (auto* f = ResolveActiveState(host)) {
            m_dev_room_flag = IsDevRoomArea(f->area_id);
            host.OnFieldResumed(*f);
        }
    }

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if (auto* st = ResolveActiveState(host)) host.StepFieldScene(*st, input);
    }

    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 alpha) const override {
        if (const auto* st = ResolveState(host)) host.RenderFieldScene(services, *st, alpha);
    }

    [[nodiscard]] bool SerializeFrame(const SceneHost& host, std::vector<byte>& out) const override {
        const auto* st = ResolveState(host);
        return st != nullptr && SerializeFieldStatePayload(*st, out);
    }

    [[nodiscard]] bool DeserializeFrame(SceneHost& host, ByteSpan payload) override {
        auto* st = ResolveActiveState(host);
        if (st == nullptr || !DeserializeFieldStatePayload(host, *st, payload)) return false;
        m_dev_room_flag = IsDevRoomArea(st->area_id);
        m_suspended_area = host.CurrentArea();
        m_suspended_area_index = host.CurrentAreaIndex();
        return true;
    }

    [[nodiscard]] const FieldScene* SuspendedFieldPtr() const noexcept {
        return m_is_suspended ? &m_suspended : nullptr;
    }

private:
    const FieldMap* m_suspended_area = nullptr;
    u32 m_suspended_area_index = kDaunaMineAreaId;
    bool m_dev_room_flag = false;
};

template <bool kIsVictory> class SimpleBannerSceneNode final : public IScene {
public:
    [[nodiscard]] StrView SceneId() const noexcept override {
        return kIsVictory ? kSceneIdBattleVictory : kSceneIdGameOver;
    }
    [[nodiscard]] const char* ModeName(const SceneHost& /*host*/) const noexcept override {
        return kIsVictory ? "BattleVictory" : "GameOver";
    }
    [[nodiscard]] bool RendersLowerScene() const noexcept override { return kIsVictory; }
    void OnEnter(SceneHost& host) override {
        if constexpr (!kIsVictory) host.ActiveScene().emplace<CustomScenePlaceholder>();
    }
    void OnExit(SceneHost& /*host*/) override {}
    void OnSuspend(SceneHost& /*host*/) override {}
    void OnResume(SceneHost& host) override {
        if constexpr (!kIsVictory) host.ActiveScene().emplace<CustomScenePlaceholder>();
    }
    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if ((input.pressed & (sdk::kInputConfirm | sdk::kInputCancel)) != 0u) {
            if constexpr (kIsVictory) {
                (void)host.PopScene();
            } else {
                host.EnterTitle(nullptr);
            }
        }
    }
    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 /*alpha*/) const override {
        if constexpr (!kIsVictory) {
            if (!sdk::SupportsRender(services)) return;
            if (!m_presenter.IsUploaded() && host.Content()) (void)m_presenter.Upload(services, *host.Content());
            m_batch.Clear();
            m_batch.SetClearColor({0.02f, 0.02f, 0.04f, 1.0f});
            const auto canvas = ui::UICanvas::MakeCanvas(kDefaultViewportW, kDefaultViewportH);
            constexpr ui::ChromeRect kBox{64.0f, 82.0f, 192.0f, 72.0f};
            constexpr sdk::ColorRGBA kTitleColor{0.96f, 0.34f, 0.34f, 1.0f};
            constexpr sdk::ColorRGBA kHintColor{0.92f, 0.92f, 0.96f, 1.0f};
            m_presenter.DrawWindow(m_batch, ui::WindowSkin{}, canvas, kBox, ui::kDefaultWindowLayer);
            (void)m_presenter.DrawText(m_batch, canvas, 114.0f, 98.0f, 14.0f, "GAME OVER", kTitleColor);
            (void)m_presenter.DrawText(m_batch, canvas, 82.0f, 126.0f, 9.0f, "Press Confirm to Return", kHintColor);
            (void)m_batch.Submit(services);
        }
    }
    [[nodiscard]] bool SerializeFrame(const SceneHost& /*host*/, std::vector<byte>& out) const override {
        BinaryWriter{out}.Scalar(kSimpleFrameVersion);
        return true;
    }
    [[nodiscard]] bool DeserializeFrame(SceneHost& /*host*/, ByteSpan payload) override {
        return ValidateExactVersionPayload(payload, 0u);
    }

private:
    mutable ui::UICanvas m_presenter{};
    mutable ui::UiDrawBatch m_batch{};
};

class ShisuCookingSceneNode final : public IScene {
public:
    [[nodiscard]] StrView SceneId() const noexcept override { return kSceneIdShisu; }
    [[nodiscard]] const char* ModeName(const SceneHost& /*host*/) const noexcept override { return "Shisu"; }

    void OnEnter(SceneHost& host) override {
        host.ActiveScene().emplace<CustomScenePlaceholder>();
        u32 best_mackerel_cm = 40u;
        constexpr u32 kMackerelFishId = 77u;
        for (const auto& rec : host.MinigameState().fishing.record_cm) {
            if (rec.id == kMackerelFishId && rec.value > 0u) {
                best_mackerel_cm = rec.value;
                break;
            }
        }
        m_shisu.Begin(host.Inventory(), best_mackerel_cm, host.ScalingState().vanilla_caps);
        host.PlaySfxCue(sfx::kConfirm);
    }

    void OnExit(SceneHost& /*host*/) override { m_shisu.Close(); }
    void OnSuspend(SceneHost& /*host*/) override {}
    void OnResume(SceneHost& host) override { host.ActiveScene().emplace<CustomScenePlaceholder>(); }

    void Tick(SceneHost& host, const SceneTickInput& input) override {
        if (!m_shisu.IsActive() || m_shisu.Focus() == field::ShisuMenuFocus::Finished) {
            if ((input.pressed & (sdk::kInputConfirm | sdk::kInputCancel)) != 0u) {
                (void)host.PopScene();
            }
            return;
        }
        if (m_shisu.Focus() == field::ShisuMenuFocus::Command && (input.pressed & sdk::kInputCancel) != 0u) {
            m_shisu.Close();
            host.PlaySfxCue(sfx::kCancel);
            (void)host.PopScene();
            return;
        }
        const field::ShisuResult res = m_shisu.Tick(input.repeated, input.pressed, host.Inventory());
        if (res.completed) {
            if (res.passed) {
                host.Flags().Set(story::Id(story::StoryFlag::ShisuDishServed));
                host.PlaySfxCue(sfx::kVictory);
                host.ShowToast(std::format("Shisu served! Score {} (Rank {})", res.dish_score, res.dish_rank));
            } else {
                host.PlaySfxCue(sfx::kError);
                host.ShowToast(std::format("Shisu fell short (Score {}).", res.dish_score));
            }
            (void)host.PopScene();
        }
    }

    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 /*alpha*/) const override {
        if (!sdk::SupportsRender(services)) return;
        if (!m_presenter.IsUploaded() && host.Content() != nullptr) (void)m_presenter.Upload(services, *host.Content());
        m_emitter.BeginFrame();
        m_shisu.Render(m_emitter);
        m_batch.Clear();
        m_batch.SetClearColor({0.06f, 0.08f, 0.14f, 1.0f});
        const auto canvas = ui::UICanvas::MakeCanvas(kDefaultViewportW, kDefaultViewportH);
        constexpr ui::ChromeRect kBox{20.0f, 18.0f, 280.0f, 204.0f};
        constexpr sdk::ColorRGBA kGold{0.98f, 0.86f, 0.42f, 1.0f};
        constexpr sdk::ColorRGBA kText{0.94f, 0.94f, 0.98f, 1.0f};
        constexpr sdk::ColorRGBA kHilite{0.48f, 0.96f, 0.62f, 1.0f};
        m_presenter.DrawWindow(m_batch, ui::WindowSkin{}, canvas, kBox, ui::kDefaultWindowLayer);
        (void)m_presenter.DrawText(m_batch, canvas, 32.0f, 28.0f, 12.0f, "PARCH SHISU COOKING", kGold);
        const Str stats = std::format("Topping {}  |  Mix {}/{}", m_shisu.ToppingSize(), m_shisu.MixRounds(),
                                      field::ShisuScene::kMaxMixRounds);
        (void)m_presenter.DrawText(m_batch, canvas, 32.0f, 48.0f, 9.0f, stats, kText);

        const bool cmd_focus = m_shisu.Focus() == field::ShisuMenuFocus::Command;
        const Str mix_lbl = (cmd_focus && m_shisu.CommandCursor() == 0u) ? "> [Mix]" : "  [Mix]";
        const Str fin_lbl = (cmd_focus && m_shisu.CommandCursor() == 1u) ? "> [Finish]" : "  [Finish]";
        (void)m_presenter.DrawText(m_batch, canvas, 36.0f, 68.0f, 10.0f, mix_lbl,
                                   (cmd_focus && m_shisu.CommandCursor() == 0u) ? kHilite : kText);
        (void)m_presenter.DrawText(m_batch, canvas, 148.0f, 68.0f, 10.0f, fin_lbl,
                                   (cmd_focus && m_shisu.CommandCursor() == 1u) ? kHilite : kText);

        constexpr std::array<StrView, field::ShisuScene::kIngredientCount> kNames{"Mackerel", "Shaly Seed", "Vinegar",
                                                                                  "Horseradish"};
        const auto& held = m_shisu.HeldCounts();
        const auto& used = m_shisu.UsedCounts();
        for (usize i = 0u; i < field::ShisuScene::kIngredientCount; ++i) {
            const bool sel = m_shisu.Focus() == field::ShisuMenuFocus::Ingredients && m_shisu.IngredientCursor() == i;
            const Str line = std::format("{} {:<12} Used:{:2}  Held:{}", sel ? ">" : " ", kNames[i], used[i], held[i]);
            (void)m_presenter.DrawText(m_batch, canvas, 36.0f, 96.0f + static_cast<f32>(i) * 18.0f, 9.0f, line,
                                       sel ? kHilite : kText);
        }
        (void)m_presenter.DrawText(m_batch, canvas, 32.0f, 180.0f, 8.0f, m_shisu.StatusText(), kGold);
        (void)m_presenter.DrawText(m_batch, canvas, 32.0f, 198.0f, 8.0f, "D-Pad: Pick  Confirm: Add/Mix  Cancel: Exit",
                                   kText);
        (void)m_batch.Submit(services);
    }

    [[nodiscard]] bool SerializeFrame(const SceneHost& /*host*/, std::vector<byte>& out) const override {
        BinaryWriter{out}.Scalar(kSimpleFrameVersion);
        return true;
    }

    [[nodiscard]] bool DeserializeFrame(SceneHost& /*host*/, ByteSpan payload) override {
        return ValidateExactVersionPayload(payload, 0u);
    }

private:
    field::ShisuScene m_shisu{};
    mutable story::PsxPrimEmitter m_emitter{};
    mutable ui::UICanvas m_presenter{};
    mutable ui::UiDrawBatch m_batch{};
};

using BattleSceneNode = BuiltinSceneNode<BattleScene, BattleTraits>;
using CampSceneNode = BuiltinSceneNode<CampSceneState, CampTraits>;
using MenuSceneNode = BuiltinSceneNode<MenuScene, MenuTraits>;
using InnSceneNode = BuiltinSceneNode<InnScene, InnTraits>;
using ShopSceneNode = BuiltinSceneNode<ShopScene, ShopTraits>;
using WorldMapSceneNode = BuiltinSceneNode<WorldMapScene, WorldMapTraits>;
using FishingSceneNode = BuiltinSceneNode<FishingScene, FishingTraits>;
using FairyVillageSceneNode = BuiltinSceneNode<FairyVillageScene, FairyVillageTraits>;
using GameOverSceneNode = SimpleBannerSceneNode<false>;
using BattleVictorySceneNode = SimpleBannerSceneNode<true>;

struct BuiltinFactoryEntry {
    StrView id;
    std::unique_ptr<IScene> (*create)();
};

template <typename NodeT> std::unique_ptr<IScene> CreateNode() {
    return std::make_unique<NodeT>();
}

constexpr std::array<BuiltinFactoryEntry, 15> kBuiltinSceneTable{{
    {kSceneIdTitle, &CreateNode<TitleSceneNode>},
    {kEndingSceneId, &CreateNode<EndingCreditsScene>},
    {kSceneIdField, &CreateNode<FieldSceneNode>},
    {kSceneIdDevRoom, &CreateNode<FieldSceneNode>},
    {kSceneIdBattle, &CreateNode<BattleSceneNode>},
    {kSceneIdBattleVictory, &CreateNode<BattleVictorySceneNode>},
    {kSceneIdGameOver, &CreateNode<GameOverSceneNode>},
    {kSceneIdCamp, &CreateNode<CampSceneNode>},
    {kSceneIdMenu, &CreateNode<MenuSceneNode>},
    {kSceneIdInn, &CreateNode<InnSceneNode>},
    {kSceneIdShop, &CreateNode<ShopSceneNode>},
    {kSceneIdWorldMap, &CreateNode<WorldMapSceneNode>},
    {kSceneIdFishing, &CreateNode<FishingSceneNode>},
    {kSceneIdFairyVillage, &CreateNode<FairyVillageSceneNode>},
    {kSceneIdShisu, &CreateNode<ShisuCookingSceneNode>},
}};

} // namespace

void RegisterBuiltinScenes(SceneFactory& factory) {
    for (const auto& entry : kBuiltinSceneTable) {
        (void)factory.Upsert(entry.id, kBuiltinPackId, 0u, entry.create);
    }
}

void EnterEndingCredits(SceneHost& host, const sdk::HostServiceTable* services) {
    (void)host.ResetSceneStack(std::make_unique<EndingCreditsScene>(services));
}

void StartNewGame(SceneHost& host, StrView name, const ui::title::TitleConfigOptions& options) {
    save::SaveGame game{};
    game.hero_name = name.empty() ? Str{"Ryu"} : Str{name};
    game.config.message_speed = static_cast<::core::i8>(options.message_speed);
    game.config.window_style = options.window_style;
    game.config.window_clut = options.window_clut;
    game.config.mono_sound = options.mono_sound;
    game.config.autorun = options.autorun;
    game.config.controller_preset = options.controller_preset;
    game.rng = {
        .retail_seed = 0x19970911u, .sideband_seed = 0x19970911u, .rng_mode = static_cast<u8>(host.Rng().Policy())};
    game.field.area_id = story::Id(story::Area::DaunaMineWhelp);
    game.field.area_slug = "area024";
    game.field.player_x_fixed = (host.Content() != nullptr ? 99 : 8) << 16;
    game.field.player_z_fixed = (host.Content() != nullptr ? 17 : 8) << 16;
    game.field.player_facing = 3u;
    host.Inventory() = {};
    (void)host.ApplySaveGame(game);
    EnsureStarterPartyAbilities(host);
}

std::unique_ptr<IScene> MakeTitleSceneNode(const sdk::HostServiceTable* services) {
    return std::make_unique<TitleSceneNode>(services);
}
std::unique_ptr<IScene> MakeFieldSceneNode(FieldScene initial, const FieldMap* area, u32 area_index) {
    return std::make_unique<FieldSceneNode>(std::move(initial), area, area_index);
}
std::unique_ptr<IScene> MakeBattleSceneNode(BattleScene initial) {
    return std::make_unique<BattleSceneNode>(std::move(initial));
}
std::unique_ptr<IScene> MakeCampSceneNode(CampSceneState initial) {
    return std::make_unique<CampSceneNode>(std::move(initial));
}
std::unique_ptr<IScene> MakeMenuSceneNode(MenuScene initial) {
    return std::make_unique<MenuSceneNode>(std::move(initial));
}
std::unique_ptr<IScene> MakeInnSceneNode(InnScene initial) {
    return std::make_unique<InnSceneNode>(std::move(initial));
}
std::unique_ptr<IScene> MakeShopSceneNode(ShopScene initial) {
    return std::make_unique<ShopSceneNode>(std::move(initial));
}
std::unique_ptr<IScene> MakeWorldMapSceneNode(WorldMapScene initial) {
    return std::make_unique<WorldMapSceneNode>(std::move(initial));
}
std::unique_ptr<IScene> MakeFishingSceneNode(FishingScene initial) {
    return std::make_unique<FishingSceneNode>(std::move(initial));
}
std::unique_ptr<IScene> MakeFairyVillageSceneNode(FairyVillageScene initial) {
    return std::make_unique<FairyVillageSceneNode>(std::move(initial));
}

const FieldScene* TryGetSuspendedField(const IScene* scene) noexcept {
    if (scene == nullptr || scene->BuiltinKind() != SceneKind::Field) return nullptr;
    return static_cast<const FieldSceneNode*>(scene)->SuspendedFieldPtr();
}

} // namespace bof3::scene
