#include "builtin_scenes.hpp"

#include <bof3/assets/schema/serde.hpp>

#include "host_internal.hpp"
#include "scene_frame_codec.hpp"

#include <array>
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

struct BattleTraits {
    static constexpr StrView kId = kSceneIdBattle;
    static constexpr SceneKind kKind = SceneKind::Battle;
    static void Step(SceneHost& h, BattleScene& s, const SceneTickInput& in) { h.StepBattleScene(s, in); }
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

class TitleSceneNode final : public IScene {
public:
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
        if (auto* st = std::get_if<TitleScene>(&host.ActiveScene())) host.StepTitleScene(*st, input);
    }
    void Render(const SceneHost& host, const sdk::HostServiceTable* services, f64 /*alpha*/) const override {
        if (const auto* st = std::get_if<TitleScene>(&host.ActiveScene())) host.RenderTitleScene(services, *st);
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
    ui::title::TitleConfigOptions m_saved_config{};
    bool m_has_saved_config = false;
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
    void Render(const SceneHost& /*host*/, const sdk::HostServiceTable* /*services*/, f64 /*alpha*/) const override {}
    [[nodiscard]] bool SerializeFrame(const SceneHost& /*host*/, std::vector<byte>& out) const override {
        BinaryWriter{out}.Scalar(kSimpleFrameVersion);
        return true;
    }
    [[nodiscard]] bool DeserializeFrame(SceneHost& /*host*/, ByteSpan payload) override {
        return ValidateExactVersionPayload(payload, 0u);
    }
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

constexpr std::array<BuiltinFactoryEntry, 13> kBuiltinSceneTable{{
    {kSceneIdTitle, &CreateNode<TitleSceneNode>},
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
}};

} // namespace

void RegisterBuiltinScenes(SceneFactory& factory) {
    for (const auto& entry : kBuiltinSceneTable) {
        (void)factory.Upsert(entry.id, kBuiltinPackId, 0u, entry.create);
    }
}

std::unique_ptr<IScene> MakeTitleSceneNode() {
    return std::make_unique<TitleSceneNode>();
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
