#define ENGINE_IMPLEMENT_GAME_MODULE
#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/data/disc_content_compiler.hpp>
#include <bof3/systems/save/memory_card.hpp>
#include <bof3/view/modern_game_session.hpp>
#include <bof3/view/spell_visuals.hpp>
#include <bof3/view/ui_action_router.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/math/primitives_3d.hpp>
#include <engine/core/raii/scope_exit.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/text.hpp>
#include <engine/sim/dev_command_registry.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <expected>
#include <format>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <sdk/game_api.h>
#include <stdexcept>
#include <utility>

namespace bof3::view {
namespace {

using ::core::byte;
using ::core::ByteSpan;
using sim_world::GamePhase;

// Paths originate in the disc compiler and its frozen area catalog, never in commands.
class MountedDisc {
public:
    explicit MountedDisc(const sdk::HostServiceTable* services) : m_host{services} {}

    [[nodiscard]] Opt<sdk::FileStat> Find(StrView rel) const { return Stat(Path(rel)); }

    [[nodiscard]] Opt<std::vector<byte>> ReadFile(StrView rel) const {
        const auto path = Path(rel);
        const auto info = Stat(path);
        if (!info) return std::nullopt;
        std::vector<byte> bytes(static_cast<usize>(info->size));
        usize size = 0u;
        if (!m_host.VFS().ReadFile(path.c_str(), reinterpret_cast<u8*>(bytes.data()), bytes.size(), &size) ||
            size != bytes.size())
            return std::nullopt;
        return bytes;
    }

private:
    [[nodiscard]] static Str Path(StrView rel) { return "disc/" + ::core::ToUpperAscii(rel); }

    [[nodiscard]] Opt<sdk::FileStat> Stat(const Str& path) const {
        sdk::FileStat info{};
        if (!m_host.VFS().StatFile(path.c_str(), &info) || !info.exists || info.is_directory || info.size == 0u ||
            !std::in_range<usize>(info.size))
            return std::nullopt;
        return info;
    }

    sdk::HostServices m_host;
};

[[nodiscard]] Opt<u8> Direction(const sdk::GameInput& raw, GamePhase phase) {
    constexpr u32 kUp = sdk::kInputUp;
    constexpr u32 kDown = sdk::kInputDown;
    constexpr u32 kLeft = sdk::kInputLeft;
    constexpr u32 kRight = sdk::kInputRight;
    constexpr std::array kCompass{kUp, kUp | kRight, kRight, kRight | kDown, kDown, kDown | kLeft, kLeft, kLeft | kUp};
    static_assert(kCompass.size() == sim_field::kFacingCount);
    const bool walking = phase == GamePhase::Field || phase == GamePhase::WorldMap;
    const auto mask = walking ? raw.held_mask : (raw.pressed_mask | raw.repeated_mask);
    const auto direction = mask & (kUp | kDown | kLeft | kRight);
    const auto index = static_cast<usize>(std::ranges::find(kCompass, direction) - kCompass.begin());
    if (index == kCompass.size()) return {};
    // Game_GetInput maps screen up to field north-west. Menus and the world map use screen directions.
    const auto north = phase == GamePhase::Field ? sim_field::Facing::UpLeft : sim_field::Facing::Up;
    return static_cast<u8>((index + std::to_underlying(north)) % kCompass.size());
}

void ReadFieldControls(SessionInput& input, const sdk::GameInput& raw) {
    constexpr ::core::f32 kLookThreshold = 0.35f;
    input.switch_leader = (raw.pressed_mask & (sdk::kInputPrevious | sdk::kInputLeader)) != 0u;
    input.field_skill = (raw.pressed_mask & (sdk::kInputAuxWest | sdk::kInputAction)) != 0u;
    input.open_menu |= (raw.pressed_mask & sdk::kInputAuxNorth) != 0u;
    input.jump = false;
    const bool shoulder = (raw.held_mask & sdk::kInputNext) != 0u;
    if (shoulder) {
        const auto axis = [&raw](u32 neg, u32 pos) {
            return static_cast<i8>(((raw.held_mask & pos) != 0u) - ((raw.held_mask & neg) != 0u));
        };
        input.orbit_y = axis(sdk::kInputUp, sdk::kInputDown);
        input.orbit_x = axis(sdk::kInputLeft, sdk::kInputRight);
        input.move_active = false;
    }
    if (std::abs(raw.look_x) >= kLookThreshold) input.orbit_x = raw.look_x < 0.0f ? -1 : 1;
    input.viewing = (shoulder || input.orbit_x != 0) && (raw.held_mask & sdk::kInputRightStick) == 0u;
}

[[nodiscard]] SessionInput TranslateInput(const sdk::GameInput& raw, GamePhase phase) {
    const auto pressed = [&raw](u32 mask) { return (raw.pressed_mask & mask) != 0u; };
    const auto held = [&raw](u32 mask) { return (raw.held_mask & mask) != 0u; };
    SessionInput input{};
    if (const auto dir = Direction(raw, phase)) {
        input.move_facing = *dir;
        input.move_active = true;
    }
    input.confirm = pressed(sdk::kInputConfirm);
    input.cancel = pressed(sdk::kInputCancel);
    input.dash = held(sdk::kInputDash | sdk::kInputCancel);
    input.interact = input.confirm;
    input.open_menu = pressed(sdk::kInputMenu | sdk::kInputPartyMenu);
    input.open_world_map = pressed(sdk::kInputSelect);
    input.jump = pressed(sdk::kInputAuxWest);
    if (phase == GamePhase::Field) ReadFieldControls(input, raw);
    input.battle_defend = pressed(sdk::kInputAuxNorth);
    input.battle_escape = input.cancel;
    if (phase == GamePhase::Battle || phase == GamePhase::Shop || phase == GamePhase::Camp) {
        input.move_active = false;
        input.menu_delta = static_cast<i8>(pressed(sdk::kInputDown) - pressed(sdk::kInputUp));
        input.option_delta = static_cast<i8>(pressed(sdk::kInputRight) - pressed(sdk::kInputLeft));
        input.target_delta = static_cast<i8>(pressed(sdk::kInputNext) - pressed(sdk::kInputPrevious));
        input.toggle_sale = pressed(sdk::kInputAuxWest);
    }
    input.skip_or_fast_forward = held(sdk::kInputMenu);
    input.fishing = {.hold_left_or_down = held(sdk::kInputLeft | sdk::kInputDown),
                     .press_left_or_down = pressed(sdk::kInputLeft | sdk::kInputDown),
                     .hold_up_or_right = held(sdk::kInputUp | sdk::kInputRight),
                     .hold_reel = held(sdk::kInputConfirm),
                     .press_reel = input.confirm,
                     .press_tech = input.jump,
                     .lock_cast = held(sdk::kInputAuxNorth)};
    return input;
}

constexpr u16 kInitialField = MineEntrance::kArea;

struct Spawn {
    i32 x, y;
    sim_field::Facing facing = sim_field::Facing::Down;
};

enum class AreaEntry : u8 { Default, FreePreview, Opening };

[[nodiscard]] Opt<Spawn> FindPreviewSpawn(const sim_field::FieldMapGrid& map, const SceneProjector& scene, u16 area,
                                          u32 leader, sim_field::ScriptRuntimeContext context, AreaEntry entry) {
    constexpr i32 kCell = sim_field::kCoordOne;
    context.area_id = area;
    context.leader_character_id = static_cast<u8>(leader);
    // Scene_ModeStart frames the crystal from inside its blocked footprint. Only free previews need a walking cell.
    if (area == kInitialField && map.InBounds(MineEntrance::kX, MineEntrance::kY)) {
        sim_field::Offset2I32 cell{MineEntrance::kX, MineEntrance::kY};
        if (entry == AreaEntry::FreePreview) {
            cell = scene.FindClearPreviewCell(map, context, cell);
            if (map.IsCellBlocked(cell.x, cell.y)) return {};
        }
        return Spawn{cell.x * kCell, cell.y * kCell, sim_field::Facing::Right};
    }
    const auto width = static_cast<i32>(map.Width());
    const auto height = static_cast<i32>(map.Height());
    const i32 cx = width / 2;
    const i32 cy = height / 2;
    Opt<Spawn> best;
    auto best_rank = std::pair{true, std::numeric_limits<i32>::max()};
    for (i32 y = 0; y < height; ++y) {
        for (i32 x = 0; x < width; ++x) {
            const i32 dist = (x - cx) * (x - cx) + (y - cy) * (y - cy);
            if (map.IsCellBlocked(x, y)) continue;
            const bool visible = scene.HasVisibleFieldTile(area, static_cast<u32>(x), static_cast<u32>(y));
            const auto rank = std::pair{!visible, dist};
            if (rank >= best_rank) continue;
            const Spawn point{x * sim_field::kCoordOne, y * sim_field::kCoordOne};
            if (map.TestPlacementCellsBlocked(point.x, point.y, false)) continue;
            best_rank = rank;
            best = point;
        }
    }
    if (!best || best_rank.first) return best;
    const auto cell = scene.FindClearPreviewCell(map, std::move(context), {best->x / kCell, best->y / kCell});
    return Spawn{cell.x * kCell, cell.y * kCell};
}

struct AreaSource {
    const data::AreaPrototype* area;
    std::vector<byte> bytes;
    [[nodiscard]] FieldAreaSource View(::core::ByteSpan executable) const {
        return {area->emi_path, bytes, executable};
    }
};

struct BattleRequest {
    u16 area{};
    u32 enemy{};
    u32 character{};
    u32 ability{};
    u32 seed = 1u;
};

constexpr StrView kPreviewAreaUsage = "preview_area AREA [CHARACTER_ID [opening]]";

template <std::unsigned_integral T> [[nodiscard]] bool NextNumber(StrView& args, T& value) {
    const auto token = ::core::ParseIntegerExact<T>(sim::NextDevArg(args));
    if (!token) return false;
    value = *token;
    return true;
}

constexpr StrView kPreviewBattleUsage = "preview_battle AREA ENEMY_ID CHARACTER_ID ABILITY_ID [SEED]";

[[nodiscard]] Opt<BattleRequest> ParseBattleRequest(StrView args) {
    if (args.contains('"')) return {};
    BattleRequest request{};
    if (!NextNumber(args, request.area) || !NextNumber(args, request.enemy) || !NextNumber(args, request.character) ||
        !NextNumber(args, request.ability))
        return {};
    if (!::core::TrimAscii(args).empty() && (!NextNumber(args, request.seed) || !::core::TrimAscii(args).empty()))
        return {};
    return request;
}

[[nodiscard]] std::expected<sim_battle::Combatant, StrView> PreviewCaster(const ModernGameSession& game, u32 id) {
    const auto* member = game.Party().FindCharacterById(id);
    if (!member || !std::in_range<u8>(id)) return std::unexpected("character missing from roster");
    const auto& catalog = game.Catalog();
    const auto& characters = catalog.Characters().All();
    const auto hero = std::ranges::find(characters, member->character_id, &data::CharacterPrototype::retail_index);
    if (hero == characters.end() || !hero->active) return std::unexpected("character unavailable");
    const auto& stats = member->derived_stats;
    sim_battle::Combatant caster{
        .prototype_id = hero->id,
        .name = member->name,
        .character_id = static_cast<u8>(id),
        .level = member->level,
        .hp = member->hp,
        .max_hp = stats.max_hp,
        .ap = member->ap,
        .max_ap = stats.max_ap,
        .fatigue = member->fatigue,
        .willpower = member->willpower,
        .stats =
            {
                .power = stats.power,
                .defense = stats.defense,
                .agility = stats.agility,
                .intelligence = stats.intelligence,
                .reprisal_chance = stats.reprisal_chance,
                .critical_chance = stats.critical_chance,
                .evasion = stats.evasion,
                .accuracy = stats.accuracy,
                .resistances = stats.resistances,
            },
        .status = member->status,
    };
    if (!caster.CanAct()) return std::unexpected("character cannot act");
    if (member->equip.weapon) {
        const auto* weapon = catalog.Weapons().Find(std::format("weapon_{}", member->equip.weapon));
        if (!weapon) return std::unexpected("equipped weapon unavailable");
        caster.weapon_elements = static_cast<u16>(weapon->elements);
    }
    return caster;
}

[[nodiscard]] StrView CheckPreviewAbility(const ModernGameSession& game, const sim_battle::Combatant& caster, u32 id) {
    if (!id || !game.Catalog().Abilities().Find(std::format("ability_{}", id))) return "ability unavailable";
    if (id < visuals::kSpellVisualRecipes.size() &&
        visuals::kSpellVisualRecipes[id].motif_id == visuals::kReservedSpellMotif)
        return "reserved ability";
    if (id == sim_battle::kAbilityAccessionId || id == sim_battle::kAbilityRestoreFormId)
        return "ability requires a dragon form or gene selection";
    const auto& spells = game.Battle().Spells();
    const auto spec = spells.ResolveSpec(id);
    if (!spec || spec->kind == sim_battle::SpellEffectKind::NoOp) return "ability effect unavailable";
    if (spec->kind == sim_battle::SpellEffectKind::Revive) return "revive requires a fallen ally";
    if (spells.ComputeEffectiveApCost(*spec, caster) > caster.ap) return "insufficient AP";
    return {};
}

[[nodiscard]] std::expected<sim_battle::BattleStartConfig, StrView> PrepareBattle(const ModernGameSession& game,
                                                                                  const BattleRequest& request) {
    const auto& catalog = game.Catalog();
    const auto* area = catalog.Areas().Find(std::format("area_{:03}", request.area));
    if (!request.area || !area) return std::unexpected("area unavailable");
    const auto* enemy = catalog.Enemies().FindByRuntimeId(request.enemy);
    constexpr i64 kPlaceholderHp = std::numeric_limits<u16>::max();
    if (!enemy || enemy->hp <= 0 || enemy->hp == kPlaceholderHp) return std::unexpected("enemy unavailable");
    if (enemy->area_path != area->emi_path) return std::unexpected("enemy belongs to another area");
    auto caster = PreviewCaster(game, request.character);
    if (!caster) return std::unexpected(caster.error());
    const auto error = CheckPreviewAbility(game, *caster, request.ability);
    if (!error.empty()) return std::unexpected(error);
    caster->known_abilities.push_back(request.ability);
    sim_battle::BattleStartConfig config{.area_id = request.area, .rng_seed = request.seed};
    config.party.push_back(std::move(*caster));
    config.enemies.push_back(sim_battle::BuildEnemyFromPrototype(*enemy, 0u));
    return config;
}

[[nodiscard]] Str BattleStatus(const ModernGameSession& game) {
    if (game.Phases().Current() != GamePhase::Battle) return R"({"active":false})";
    const auto& state = game.Battle().State();
    ::core::json::Writer w;
    w.BeginObject();
    w.Key("active").value(true);
    w.Key("area").value(state.area_id);
    w.Key("round").value(state.round);
    w.Key("cursor").value(game.BattlePhaseStatus().command_cursor);
    w.Key("rng").value(state.rng.state);
    w.Key("outcome").value(static_cast<u8>(state.outcome));
    w.Key("combatants").BeginArray();
    for (const auto& actor : state.combatants) {
        w.BeginObject();
        w.Key("slot").value(actor.slot);
        w.Key("id").value(actor.prototype_id);
        w.Key("name").value(actor.name);
        w.Key("hp").value(actor.hp);
        w.Key("ap").value(actor.ap);
        w.Key("status").value(actor.status);
        if (actor.IsPlayer() && !actor.known_abilities.empty()) w.Key("ability").value(actor.known_abilities.front());
        w.EndObject();
    }
    w.EndArray().EndObject();
    return w.Take();
}

using CommandResult = sim::DevCommandResult;

[[nodiscard]] bool NextScalar(StrView& args, f32& out) {
    const auto token = sim::NextDevArg(args);
    if (token.empty()) return false;
    const auto* const end = std::to_address(token.end());
    const auto result = std::from_chars(std::to_address(token.begin()), end, out);
    return result.ec == std::errc{} && result.ptr == end && std::isfinite(out);
}

void WriteCell(::core::json::Writer& w, const sim_field::FieldMapGrid& map, usize index) {
    const auto x = static_cast<i32>(index % map.Width());
    const auto z = static_cast<i32>(index / map.Width());
    const auto& cell = *map.TileAt(x, z);
    w.BeginObject().Key("x").value(x).Key("z").value(z);
    w.Key("y").value(cell.corners.front() * kFieldCornerStep);
    w.Key("code").value(cell.code).Key("grid").value(cell.grid);
    w.Key("corners").BeginArray();
    for (auto corner : cell.corners) w.value(corner * kFieldCornerStep);
    w.EndArray().EndObject();
}

void WriteModel(::core::json::Writer& w, const FieldModelPose& pose) {
    w.BeginObject().Key("id").value(pose.id).Key("name").value(pose.name).Key("modelIndex").value(pose.model);
    w.Key("x").value(pose.position.x).Key("y").value(pose.position.y).Key("z").value(pose.position.z);
    w.Key("yaw").value(pose.yaw).Key("scale").value(pose.scale);
    w.Key("scriptBytes").value(pose.script_bytes).Key("conditions").value(pose.conditions).EndObject();
}

CommandResult FieldInfo(ModernGameSession& game, StrView args) {
    const auto& map = game.Field().Map();
    const auto id = game.Field().CurrentAreaId();
    const auto* area = game.SceneView().AttachedArea(id);
    if (!area || map.Empty() || !area->terrain) return CommandResult::Err("no mounted field");
    const usize cells = static_cast<usize>(map.Width()) * map.Height();
    const usize total = cells + area->placements.size();
    usize offset{};
    if ((!args.empty() && !NextNumber(args, offset)) || !::core::TrimAscii(args).empty() || offset >= total)
        return CommandResult::Err("field_info [OFFSET]");
    // The full escaped reply must fit the host's 64 KiB command buffer.
    constexpr usize kPage = 128u;
    const auto end = std::min(total, offset + kPage);
    const auto& player = game.World().State();
    ::core::json::Writer w;
    w.BeginObject().Key("area").value(id).Key("width").value(map.Width()).Key("height").value(map.Height());
    w.Key("player").BeginObject().Key("x").value(player.CellX()).Key("z").value(player.CellY()).EndObject();
    w.Key("next").value(end < total ? end : 0u);
    w.Key("cells").BeginArray();
    for (; offset < std::min(cells, end); ++offset) WriteCell(w, map, offset);
    w.EndArray().Key("models").BeginArray();
    for (; offset < end; ++offset) WriteModel(w, area->placements[offset - cells]);
    w.EndArray().EndObject();
    auto json = w.Take();
    return CommandResult::Ok(json, json);
}

[[nodiscard]] bool ValidTransform(const FieldModelPose& pose, const CachedEmiAreaAsset& area) {
    constexpr f32 kLimit = 128.f;
    constexpr f32 kMaxScale = 8.f;
    constexpr f32 kTurn = 360.f;
    const auto& p = pose.position;
    return p.x >= -0.5f && p.x <= static_cast<f32>(area.map_width) - 0.5f && p.z >= -0.5f &&
           p.z <= static_cast<f32>(area.map_height) - 0.5f && p.y >= -kLimit && p.y <= kLimit - 1.f &&
           std::abs(pose.yaw) <= kTurn && pose.scale >= 1.f / kMaxScale && pose.scale <= kMaxScale;
}

Vec3 WorldPoint(sdk::Float3 p) {
    return {p.x, p.y, p.z};
}

// Field cameras use the renderer's Y-up orbit and perspective lens.
struct FieldLens {
    sdk::CameraView camera;
    Vec3 right, forward, up, eye;
    f32 aspect, focal;

    explicit FieldLens(const ProjectedSceneFrame& scene) : camera(scene.camera) {
        const auto pitch = camera.angles.x;
        const auto yaw = camera.angles.z;
        right = {std::cos(yaw), 0.f, -std::sin(yaw)};
        forward = {-std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
        up = math::Cross(right, forward);
        eye = WorldPoint(camera.target) - forward * camera.distance;
        aspect = static_cast<f32>(scene.viewport_width) / static_cast<f32>(scene.viewport_height);
        constexpr auto kClassic = static_cast<f32>(sim_field::kCameraClassicWidth) / sim_field::kCameraVirtualHeight;
        constexpr auto kMaxHalfAngle = std::numbers::pi_v<f32> / 3.f;
        focal = aspect >= kClassic ? camera.focal_length
                                   : std::max(camera.focal_length / kClassic * aspect, 1.f / std::tan(kMaxHalfAngle));
    }

    // Leave the ray unnormalized so t measures camera depth.
    Ray Unproject(f32 x, f32 y) const {
        return {eye, forward + (right * ((2.f * x - 1.f) * aspect) + up * (1.f - 2.f * y)) / focal};
    }
    Opt<Vec2> Project(Vec3 point) const {
        const auto delta = point - eye;
        const auto depth = math::Dot(delta, forward);
        if (depth < camera.near_plane || depth > camera.far_plane) return {};
        const auto scale = 0.5f * focal / depth;
        const Vec2 p{0.5f + math::Dot(delta, right) * scale / aspect, 0.5f - math::Dot(delta, up) * scale};
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) return {};
        return p;
    }
};

void WritePoint(::core::json::Writer& w, const FieldModelPose& pose, u32 vertex, const Opt<FieldLens>& lens) {
    const auto local = pose.Local(vertex);
    const auto world = FieldTransform(pose).World(local);
    const auto xyz = [&](StrView name, Vec3 v) {
        w.Key(name).BeginArray().value(v.x).value(v.y).value(v.z).EndArray();
    };
    w.BeginObject().Key("id").value(vertex);
    w.Key("x").value(world.x).Key("y").value(world.y).Key("z").value(world.z);
    xyz("local", local);
    xyz("original", pose.shape->positions[vertex]);
    w.Key("screen");
    const auto screen = lens ? lens->Project(WorldPoint(world)) : std::nullopt;
    if (screen)
        w.BeginArray().value(screen->x).value(screen->y).EndArray();
    else
        w.NullValue();
    w.EndObject();
}

CommandResult GeometryPage(const FieldModelPose& pose, StrView args, const Opt<FieldLens>& lens) {
    usize offset{};
    const auto& shape = *pose.shape;
    const auto total = std::max(shape.positions.size(), shape.quads.size());
    if ((!args.empty() && !NextNumber(args, offset)) || !::core::TrimAscii(args).empty() || offset >= total)
        return CommandResult::Err("field_geometry ID [OFFSET]");
    // Both vertex and face streams advance together, below the escaped SDK reply limit.
    constexpr usize kPage = 64u;
    const auto end = std::min(total, offset + kPage);
    ::core::json::Writer w;
    w.BeginObject().Key("id").value(pose.id).Key("next").value(end < total ? end : 0u);
    w.Key("vertices").BeginArray();
    for (auto v = offset; v < std::min(end, shape.positions.size()); ++v)
        WritePoint(w, pose, static_cast<u32>(v), lens);
    w.EndArray().Key("triangles").BeginArray();
    for (auto f = offset; f < std::min(end, shape.quads.size()); ++f) {
        const auto& q = shape.quads[f];
        w.BeginArray().value(q[0]).value(q[1]).value(q[2]).EndArray();
        w.BeginArray().value(q[0]).value(q[2]).value(q.back()).EndArray();
    }
    w.EndArray().EndObject();
    auto json = w.Take();
    return CommandResult::Ok(json, json);
}

bool MoveLocal(FieldModelPose& pose, u32 index, Vec3 point) {
    constexpr f32 kLimit = 128.f;
    const auto valid = [](f32 v) { return std::abs(v) <= kLimit; };
    if (index >= pose.shape->positions.size() || !valid(point.x) || !valid(point.y) || !valid(point.z)) return false;
    if (point == pose.shape->positions[index])
        pose.edits.erase(index);
    else
        pose.edits.insert_or_assign(index, point);
    return true;
}

bool MovePoint(FieldModelPose& pose, u32 index, StrView args) {
    if (index >= pose.shape->positions.size()) return false;
    if (::core::TrimAscii(args) == "reset") {
        pose.edits.erase(index);
        return true;
    }
    auto rest = args;
    const bool local = sim::NextDevArg(rest) == "local";
    if (local) args = rest;
    Vec3 point{};
    if (!NextScalar(args, point.x) || !NextScalar(args, point.y) || !NextScalar(args, point.z) ||
        !::core::TrimAscii(args).empty())
        return false;
    if (!local) {
        const FieldTransform transform(pose);
        const auto previous = pose.Local(index);
        const auto world = transform.World(previous);
        const auto requested = point;
        point = transform.Local(requested);
        // Preserve untouched axes instead of accumulating round-off on repeated drags.
        if (world.x == requested.x && world.z == requested.z) {
            point.x = previous.x;
            point.z = previous.z;
        }
        if (world.y == requested.y) point.y = previous.y;
    }
    return MoveLocal(pose, index, point);
}

struct ViewBounds {
    Vec2 low{std::numeric_limits<f32>::max()}, high{std::numeric_limits<f32>::lowest()};
    void Add(Opt<Vec2> point) {
        if (!point) return;
        low = {std::min(low.x, point->x), std::min(low.y, point->y)};
        high = {std::max(high.x, point->x), std::max(high.y, point->y)};
    }
    bool Visible() const {
        return low.x < high.x && low.y < high.y && high.x > 0 && high.y > 0 && low.x < 1 && low.y < 1;
    }
    void Write(::core::json::Writer& w) const {
        w.Key("bounds").BeginArray().value(low.x).value(low.y).value(high.x).value(high.y).EndArray();
    }
};

ViewBounds ModelBounds(const ProjectedSceneFrame& scene, const FieldLens& lens, u32 id) {
    ViewBounds box;
    for (const auto& mesh : scene.area_meshes) {
        const auto& data = mesh.Geometry(scene);
        if (data.model_faces.empty()) continue;
        for (usize i = mesh.vertex_offset; i < mesh.vertex_offset + mesh.vertex_count; i += kQuadSize) {
            if (data.model_faces[i / kQuadSize].owner != id) continue;
            for (const auto& vertex : std::span(data.vertices).subspan(i, kQuadSize))
                box.Add(lens.Project(WorldPoint(vertex.position)));
        }
    }
    return box;
}

void WriteActors(::core::json::Writer& w, const ProjectedSceneFrame& scene, const FieldLens& lens) {
    w.Key("actors").BeginArray();
    for (const auto& actor : scene.billboard_actors) {
        ViewBounds box;
        for (const auto& sprite : std::span(scene.sprites).subspan(actor.first_sprite_index, actor.sprite_count)) {
            const auto corner = WorldPoint(sprite.position) - lens.right * (sprite.pivot.x * sprite.size.x) +
                                lens.up * (sprite.pivot.y * sprite.size.y);
            box.Add(lens.Project(corner));
            box.Add(lens.Project(corner + lens.right * sprite.size.x - lens.up * sprite.size.y));
        }
        if (!box.Visible()) continue;
        w.BeginObject().Key("id").value(actor.entity_id).Key("party").value(actor.role == VisualActorRole::PartyMember);
        box.Write(w);
        w.EndObject();
    }
    w.EndArray();
}

CommandResult ProjectField(const ProjectedSceneFrame& scene, Vec3 origin, Opt<u32> model) {
    FieldLens lens(scene);
    ::core::json::Writer w;
    w.BeginObject();
    const auto axis = [&](StrView name, Vec3 offset) {
        const auto p = lens.Project(origin + offset);
        if (!p) return false;
        w.Key(name).BeginArray().value(p->x).value(p->y).EndArray();
        return true;
    };
    if (!axis("origin", {}) || !axis("x", {1, 0, 0}) || !axis("y", {0, 1, 0}) || !axis("z", {0, 0, 1}))
        return CommandResult::Ok("{}");
    if (model) {
        auto box = ModelBounds(scene, lens, *model);
        if (box.Visible()) box.Write(w);
    }
    WriteActors(w, scene, lens);
    w.EndObject();
    auto json = w.Take();
    return CommandResult::Ok(json, json);
}

bool OpaqueAt(const ProjectedTextureAtlas& atlas, const Triangle3D& tri, Vec3 point, const sdk::MeshVertex& a,
              const sdk::MeshVertex& b, const sdk::MeshVertex& c) {
    if (atlas.format != sdk::kTextureFormatRGBA8 || !atlas.width || !atlas.height) return true;
    const auto normal = math::Cross(tri.b - tri.a, tri.c - tri.a);
    const auto length_sq = math::Dot(normal, normal);
    const auto v = math::Dot(math::Cross(point - tri.a, tri.c - tri.a), normal) / length_sq;
    const auto w = math::Dot(math::Cross(tri.b - tri.a, point - tri.a), normal) / length_sq;
    const auto texel = [&](f32 start, f32 second, f32 third, u32 extent) {
        const auto coord = std::clamp(start + v * (second - start) + w * (third - start), 0.f, 1.f);
        return std::min(static_cast<u32>(coord * static_cast<f32>(extent)), extent - 1u);
    };
    const auto x = texel(a.uv.x, b.uv.x, c.uv.x, atlas.width);
    const auto y = texel(a.uv.y, b.uv.y, c.uv.y, atlas.height);
    constexpr usize kTexelBytes = 4;
    const auto alpha = (usize{y} * atlas.width + x + 1u) * kTexelBytes - 1u;
    const auto pixels = atlas.Pixels();
    return alpha >= pixels.size() || pixels[alpha] != byte{};
}

struct FieldHit {
    Ray ray;
    f32 near_depth;
    f32 depth;
    Opt<ProjectedMeshBuffers::ModelFace> model{};
    usize corner{};
    usize triangle{};
    Opt<Vec3> floor{};

    void Test(const ProjectedAreaMesh& mesh, const ProjectedSceneFrame& scene, const ProjectedTextureAtlas& atlas) {
        const auto& data = mesh.Geometry(scene);
        const auto indices = std::span(data.indices).subspan(mesh.index_offset, mesh.index_count);
        const auto vertices = std::span(data.vertices).subspan(mesh.vertex_offset, mesh.vertex_count);
        constexpr usize kTriangle = 3;
        for (usize i = 0; i + kTriangle <= indices.size(); i += kTriangle) {
            const auto& a = vertices[indices[i]];
            const auto& b = vertices[indices[i + 1]];
            const auto& c = vertices[indices[i + 2]];
            const Triangle3D tri{WorldPoint(a.position), WorldPoint(b.position), WorldPoint(c.position)};
            const auto hit = IntersectRayTriangle(ray, tri);
            if (!hit || *hit < near_depth || *hit >= depth || !OpaqueAt(atlas, tri, ray.at(*hit), a, b, c)) continue;
            depth = *hit;
            model.reset();
            floor.reset();
            if (!data.model_faces.empty()) {
                model = data.model_faces[(mesh.vertex_offset + indices[i]) / kQuadSize];
                const auto point = ray.at(*hit);
                const auto distance = [&](u32 idx) {
                    const auto delta = WorldPoint(vertices[idx].position) - point;
                    return math::Dot(delta, delta);
                };
                corner = std::ranges::min(indices.subspan(i, kTriangle), {}, distance) % kQuadSize;
                triangle = i / kTriangle % 2u;
            } else if (!mesh.is_occluder) {
                floor = tri.Centroid();
            }
        }
    }
};

CommandResult PickField(const ProjectedSceneFrame& scene, const CachedEmiAreaAsset& area, f32 x, f32 y) {
    FieldHit hit{FieldLens(scene).Unproject(x, y), scene.camera.near_plane, scene.camera.far_plane};
    for (const auto& mesh : scene.area_meshes) {
        const auto atlas =
            std::ranges::find(area.textures, mesh.material.albedo_tex_id, &ProjectedTextureAtlas::texture_id);
        if (atlas != area.textures.end()) hit.Test(mesh, scene, *atlas);
    }
    if (hit.model) {
        const auto id = hit.model->owner;
        const auto pose = std::ranges::find(area.placements, id, &FieldModelPose::id);
        const auto vertex = pose->shape->quads[hit.model->quad][hit.corner];
        const auto triangle = 2u * hit.model->quad + hit.triangle;
        return CommandResult::Ok(std::format(R"({{"id":{},"vertex":{},"triangle":{}}})", id, vertex, triangle));
    }
    if (hit.floor) {
        const auto col = std::lround(hit.floor->x);
        const auto row = std::lround(hit.floor->z);
        if (col >= 0 && row >= 0 && std::cmp_less(col, area.map_width) && std::cmp_less(row, area.map_height))
            return CommandResult::Ok(std::format(R"({{"x":{},"z":{}}})", col, row));
    }
    return CommandResult::Ok("{}");
}

using FloorEdit = FieldPreviewEdits::Height;
using PatchSet = std::map<u16, FieldPreviewEdits>;
using JsonValue = ::core::json::Value;

::core::Expected<FloorEdit, Str> TranslateFloor(const sim_field::FieldMapGrid& map, u32 x, u32 z, f64 y) {
    if (x >= map.Width() || z >= map.Height() || y < std::numeric_limits<::core::i8>::min() * kFieldCornerStep ||
        y > std::numeric_limits<::core::i8>::max() * kFieldCornerStep ||
        std::trunc(y / kFieldCornerStep) != y / kFieldCornerStep)
        return std::unexpected(Str{"expected a cell and height in eighths of a tile"});
    const auto* tile = map.TileAt(static_cast<i32>(x), static_cast<i32>(z));
    if (!tile || !tile->grid) return std::unexpected(Str{"no terrain at this cell"});
    FloorEdit edit{x, z, tile->corners, tile->corners};
    const auto delta = static_cast<i32>(y / kFieldCornerStep) - edit.corners.front();
    for (auto& corner : edit.corners) {
        if (!std::in_range<::core::i8>(corner + delta)) return std::unexpected(Str{"corner height out of range"});
        corner = static_cast<::core::i8>(corner + delta);
    }
    return edit;
}

void ApplyCorners(sim_field::FieldMapGrid& grid, const FieldPreviewEdits& edits, bool revert = false) {
    for (const auto& cell : edits.heights) {
        if (auto* tile = grid.TileAt(static_cast<i32>(cell.x), static_cast<i32>(cell.z)))
            tile->corners = revert ? cell.original : cell.corners;
    }
}

using PatchRows = std::map<u16, JsonValue::Array>;

const JsonValue& Required(const JsonValue& row, StrView key) {
    if (const auto* value = row.find(key)) return *value;
    throw std::runtime_error(std::format("missing {}", key));
}

u32 Index(const JsonValue& row, StrView key) {
    const auto n = Required(row, key).AsU64();
    if (!n || !std::in_range<u32>(*n)) throw std::runtime_error(std::format("invalid {}", key));
    return static_cast<u32>(*n);
}

f32 Scalar(const JsonValue& value) {
    const auto n = value.AsF64();
    if (!n || !(std::abs(*n) <= std::numeric_limits<f32>::max()))
        throw std::runtime_error("expected finite coordinate");
    return static_cast<f32>(*n);
}

constexpr StrView kEditsManifest = "field/edits.json";

void AppendPatch(PatchRows& out, StrView text) {
    const auto json = ::core::json::ParseText(text);
    constexpr usize kHeaderFields = 3u;
    if (!json || !json->IsObject() || json->AsObject()->size() != kHeaderFields || Index(*json, "schema") != 1u)
        throw std::runtime_error("expected schema 1 with area and edits");
    const auto area = Index(*json, "area");
    const auto* edits = Required(*json, "edits").AsArray();
    if (!std::in_range<u16>(area) || !edits || edits->empty()) throw std::runtime_error("invalid area or empty edits");
    auto& rows = out[static_cast<u16>(area)];
    rows.insert(rows.end(), edits->begin(), edits->end());
}

PatchRows ReadPatches(const sdk::HostServiceTable* host, Span<const sdk::StrView> requested) {
    PatchRows out;
    if (!(host->capability_flags & sdk::kServiceCapPackVFS)) return out;
    const auto order = sim::ReadScriptPackOrder(host, requested);
    if (!order) throw std::runtime_error(order.error());
    usize remaining = ::core::kBytesPerMiB;
    for (const auto& prefix : *order) {
        const auto pack = sim::OpenScriptPack(host, prefix);
        if (!pack) throw std::runtime_error("cannot open " + prefix);
        const auto text = io::ReadText(*pack, kEditsManifest, ::core::kBytesPerMiB);
        if (!text && text.error() == io::VfsError::NotFound) continue;
        try {
            if (!text || text->size() > remaining) throw std::runtime_error("cannot read within 1 MiB budget");
            remaining -= text->size();
            AppendPatch(out, *text);
        } catch (const std::exception& e) {
            throw std::runtime_error(std::format("{}/{}: {}", prefix, kEditsManifest, e.what()));
        }
    }
    return out;
}

void BindFloors(const JsonValue::Array& rows, const sim_field::FieldMapGrid& grid, FieldPreviewEdits& out) {
    std::map<std::pair<u32, u32>, FloorEdit> floors;
    for (const auto& row : rows) {
        if (row.find("id")) continue;
        const auto x = Index(row, "x");
        const auto z = Index(row, "z");
        const auto y = Required(row, "y").AsF64();
        constexpr usize kFloorFields = 3u;
        if (!y || row.AsObject()->size() != kFloorFields) throw std::runtime_error("expected x, y and z");
        auto edit = TranslateFloor(grid, x, z, *y);
        if (!edit) throw std::runtime_error(std::format("cell {},{}: {}", x, z, edit.error()));
        floors[{x, z}] = *edit;
    }
    for (const auto& entry : floors) out.heights.push_back(entry.second);
}

void BindModel(FieldModelPose& pose, const CachedEmiAreaAsset& area, const JsonValue& row) {
    constexpr usize kVertexFields = 3u;
    constexpr usize kTransformFields = 6u;
    if (row.find("vertex")) {
        const auto vertex = Index(row, "vertex");
        const auto* local = Required(row, "local").AsArray();
        if (row.AsObject()->size() != kVertexFields || !local || local->size() != static_cast<usize>(Vec3::length()) ||
            !MoveLocal(pose, vertex, {Scalar(local->front()), Scalar(local->at(1)), Scalar(local->back())}))
            throw std::runtime_error(std::format("invalid vertex {} on model {}", vertex, pose.id));
        return;
    }
    const auto scalar = [&](StrView key) { return Scalar(Required(row, key)); };
    pose.position = {scalar("x"), scalar("y"), scalar("z")};
    pose.yaw = scalar("yaw");
    pose.scale = scalar("scale");
    if (row.AsObject()->size() != kTransformFields || !ValidTransform(pose, area))
        throw std::runtime_error(std::format("invalid transform on model {}", pose.id));
}

void BindModels(const JsonValue::Array& rows, const CachedEmiAreaAsset& area, FieldPreviewEdits& out) {
    std::map<u32, FieldModelPose> models;
    for (const auto& row : rows) {
        if (!row.find("id")) continue;
        const auto id = Index(row, "id");
        const auto source = std::ranges::lower_bound(area.placements, id, {}, &FieldModelPose::id);
        if (source == area.placements.end() || source->id != id)
            throw std::runtime_error(std::format("unknown placement {}", id));
        BindModel(models.try_emplace(id, *source).first->second, area, row);
    }
    for (auto& entry : models) {
        entry.second.shape.reset(); // Rebind from disc on area entry, keeping only the edits.
        out.models.push_back(std::move(entry.second));
    }
}

class PreviewSession {
public:
    explicit PreviewSession(const sdk::HostServiceTable* services) : m_disc{services} {}

    [[nodiscard]] bool Start(const sdk::HostServiceTable* services) {
#ifdef BOF3_DEFER_CONTENT_MOUNT
        // The static host reloads on mount. Session commands are available before gameplay starts.
        if (!m_disc.Find("SLUS_004.22")) return RegisterCommands();
#endif
        auto executable = m_disc.ReadFile("SLUS_004.22");
        if (!executable) return false;
        m_executable = std::move(*executable);
        auto catalog = data::DiscContentCompiler::CompileFromDisc(m_disc);
        if (!catalog) throw std::runtime_error(catalog.error());
        m_patches = LoadPatches(services, {}, *catalog);
        auto loaded = m_session->LoadCatalogWithMods(std::move(*catalog), services);
        if (!loaded) throw std::runtime_error(loaded.error());
        for (const auto path : SceneProjector::kPartyArchives) {
            const auto bytes = m_disc.ReadFile(path);
            if (!bytes || !m_session->SceneView().AttachPartyEmiBytes(path, *bytes)) return false;
        }
        m_session->Field().Sequencer().State().step = MineEntrance::kStep;
        return EnterArea(kInitialField, MineEntrance::kWhelp) && RegisterCommands();
    }

    [[nodiscard]] bool Save(std::vector<byte>& bytes) {
        // Preview edits belong to the editor. Serialize the original collision corners alongside the game state.
        const auto swap_corners = [this] {
            auto& map = m_session->Field().Map();
            for (auto& edit : m_edits.heights) {
                if (auto* tile = map.TileAt(static_cast<i32>(edit.x), static_cast<i32>(edit.z)))
                    std::swap(tile->corners, edit.original);
            }
        };
        swap_corners();
        const auto restore = ::core::raii::ScopeExit{swap_corners};
        return m_session->SerializeModernState(bytes);
    }

    [[nodiscard]] bool Restore(ByteSpan bytes) {
        Opt<SceneProjector> replacement;
        const auto prepare_area = [this, &replacement](u16 id) {
            if (m_edits.Empty() && id == m_session->Field().CurrentAreaId() &&
                m_session->SceneView().HasAttachedAreaEmi(id))
                return true;
            auto source = ReadArea(id);
            return source && replacement.emplace().AttachFieldArea(id, source->View(m_executable), PatchFor(id));
        };
        if (!m_session->DeserializeModernStateIf(bytes, prepare_area)) return false;
        m_focus.reset();
        m_edits = PatchFor(m_session->Field().CurrentAreaId());
        ApplyCorners(m_session->Field().Map(), m_edits);
        m_lens.reset();
        if (replacement) m_session->SceneView().ReplaceAreas(std::move(*replacement));
        if (const auto* area = m_session->SceneView().AttachedArea(m_session->Field().CurrentAreaId()))
            m_session->BindTravel(*area);
        if (m_session->Phases().Current() == GamePhase::Battle) {
            for (const auto& actor : m_session->Battle().State().combatants)
                if (actor.IsPlayer()) (void)m_session->SceneView().LoadBattleReady(actor.character_id, m_disc);
        }
        return true;
    }

    void Reload(const sdk::HostServiceTable* host, Span<const sdk::StrView> requested) {
        // Resolve against the same pinned VFS before the script/catalog transaction commits.
        auto patches = LoadPatches(host, requested, m_session->Catalog());
        const auto id = m_session->Field().CurrentAreaId();
        Opt<SceneProjector> replacement;
        FieldPreviewEdits edits;
        if (patches.contains(id) || m_patches.contains(id)) {
            if (const auto it = patches.find(id); it != patches.end()) edits = it->second;
            auto source = ReadArea(id);
            if (!source || !replacement.emplace().AttachFieldArea(id, source->View(m_executable), edits))
                throw std::runtime_error("cannot refresh patched field");
        }
        auto result = m_session->ReloadMods(host, requested);
        if (!result) throw std::runtime_error(result.error());
        m_patches = std::move(patches);
        if (!replacement) return;
        auto& grid = m_session->Field().Map();
        ApplyCorners(grid, m_edits, true);
        ApplyCorners(grid, edits);
        m_edits = std::move(edits);
        m_session->SceneView().ReplaceAreas(std::move(*replacement));
        m_session->BindTravel(*m_session->SceneView().AttachedArea(id));
    }

    [[nodiscard]] bool HasContent() const noexcept { return !m_executable.empty(); }

    void Advance(const sdk::HostServiceTable& host, sdk::GameInput raw) {
        const auto phase = m_session->Phases().Current();
        StrView command;
        m_actions.DrainActions(&host, &command);
        const auto pulse = m_actions.ConsumeSyntheticInputMask();
        raw.pressed_mask |= pulse & ~m_previous_pulse;
        raw.held_mask |= pulse;
        m_previous_pulse = pulse;
        const bool card =
            phase == GamePhase::Camp &&
            ((raw.pressed_mask & sdk::kInputSelect) ||
             (m_session->CampState().menu_cursor == kCampSave.slot && (raw.pressed_mask & sdk::kInputConfirm)));
        if (m_browser || (card && sdk::SupportsProfileSaves(&host))) {
            Browser(host, m_browser ? raw.pressed_mask : 0);
            return;
        }
        auto input = TranslateInput(raw, phase);
        if (phase == GamePhase::Battle && !command.empty()) {
            const auto index = std::ranges::find(kBattleCommands, command) - kBattleCommands.begin();
            if (std::cmp_less(index, kBattleCommands.size()))
                input.menu_delta =
                    static_cast<i8>(index) - static_cast<i8>(m_session->BattlePhaseStatus().command_cursor);
        }
        m_session->Step(input);
        if (const auto link = m_session->TakeTransition(); link && !m_session->Party().field_order.empty()) {
            const Spawn spawn{link->dest_x_fixed, link->dest_y_fixed,
                              static_cast<sim_field::Facing>(link->dest_facing % sim_field::kFacingCount)};
            (void)EnterArea(link->target_area_id, m_session->Party().field_order.front(), AreaEntry::Default, spawn);
        }
    }

    [[nodiscard]] ModernGameSession& Game() { return *m_session; }
    [[nodiscard]] const ModernRenderFrame& RenderFrame(f64 alpha, u32 width, u32 height, bool reframe) {
        m_view = {alpha, width, height, reframe};
        m_session->RenderVisualsInto(alpha, width, height, m_render_frame, {m_focus, reframe});
        m_lens.emplace(m_render_frame.scene);
        return m_render_frame;
    }
    [[nodiscard]] const AudioProjectionResult& ProjectAudioFrame() {
        m_session->ProjectAudioInto(m_audio_frame);
        return m_audio_frame;
    }

    [[nodiscard]] Str Query(StrView domain) const {
        const auto& game = *m_session;
        const auto phase = sim_world::GamePhaseName(game.Phases().Current());
        const auto& world = game.World().State();
        const auto area = game.Field().CurrentAreaId();
        if (domain == "battle") return BattleStatus(game);
        if (domain == "catalog") {
            const auto& catalog = game.Catalog();
            return std::format(R"({{"total":{},"areas":{},"sha256":"{}"}})", catalog.Counts().Total(),
                               catalog.Areas().ActiveCount(), catalog.DigestHex());
        }
        if (domain == "oracle") {
            return std::format(
                R"({{"active_mode":"{}","area":"area{:03}","game_tick":{},"x":{},"y":{},"state_sha256":"{}"}})", phase,
                area, game.TickCount(), world.CellX(), world.CellY(), game.ComputeStateDigest().hex);
        }
        if (domain != "stats" && domain != "world") return {};
        const auto* leader = game.Field().Leader();
        return std::format(
            R"({{"backend":"modern","active_mode":"{}","mode":"{}","area":{},"ticks":{},"pos_x":{},"pos_y":{},)"
            R"("leader":{},"facing":{},"zenny":{},"vanilla":{}}})",
            phase, phase, area, game.TickCount(), world.CellX(), world.CellY(), leader ? leader->character_id : 0u,
            world.facing, game.Party().zenny, game.IsVanilla());
    }

    [[nodiscard]] Str Execute(StrView line) { return m_commands.Execute(line); }

private:
    [[nodiscard]] const FieldPreviewEdits& PatchFor(u16 id) const {
        if (const auto it = m_patches.find(id); it != m_patches.end()) return it->second;
        static const FieldPreviewEdits empty{};
        return empty;
    }

    [[nodiscard]] PatchSet LoadPatches(const sdk::HostServiceTable* host, Span<const sdk::StrView> requested,
                                       const data::PrototypeCatalog& catalog) const {
        PatchSet patches;
        if (!m_session->Policy().mod_hooks) return patches;
        for (const auto& [id, rows] : ReadPatches(host, requested)) {
            try {
                auto source = ReadArea(id, &catalog);
                if (!source) throw std::runtime_error("area is missing");
                const auto map = assets::formats::SliceEmiEntry(source->bytes, assets::formats::kUsaAddresses.map);
                if (!map) throw std::runtime_error("missing field map");
                const auto grid = sim_field::FieldMapGrid::ParseMapBundleBytes(*map);
                if (!grid) throw std::runtime_error("invalid field map");
                auto& edits = patches[id];
                BindFloors(rows, *grid, edits);
                SceneProjector staged;
                if (!staged.AttachFieldArea(id, source->View(m_executable), edits))
                    throw std::runtime_error("invalid field geometry");
                BindModels(rows, *staged.AttachedArea(id), edits);
            } catch (const std::exception& e) {
                throw std::runtime_error(std::format("{} area {}: {}", kEditsManifest, id, e.what()));
            }
        }
        return patches;
    }

    [[nodiscard]] Opt<AreaSource> ReadArea(u16 id, const data::PrototypeCatalog* catalog = nullptr) const {
        const auto* area = (catalog ? *catalog : m_session->Catalog()).Areas().Find(std::format("area_{:03}", id));
        if (!area || !area->width || !area->height) return std::nullopt;
        auto raw = m_disc.ReadFile(area->emi_path);
        if (!raw) return std::nullopt;
        return AreaSource{area, std::move(*raw)};
    }

    [[nodiscard]] bool EnterArea(u16 id, u32 leader, AreaEntry entry = AreaEntry::Default, Opt<Spawn> destination = {},
                                 Opt<sim_party::PartySimulationState> party = {}) {
        if (!m_session->SceneView().HasPartySprite(leader)) return false;
        auto source = ReadArea(id);
        if (!source) return false;
        const auto map = assets::formats::SliceEmiEntry(source->bytes, assets::formats::kUsaAddresses.map);
        if (!map) return false;
        auto grid = sim_field::FieldMapGrid::ParseMapBundleBytes(*map);
        if (!grid) return false;
        SceneProjector projector;
        const auto& edits = PatchFor(id);
        ApplyCorners(*grid, edits);
        if (!projector.AttachFieldArea(id, source->View(m_executable), edits)) return false;
        const auto spawn =
            destination ? destination
                        : FindPreviewSpawn(*grid, projector, id, leader, m_session->Field().MakeScriptContext(), entry);
        if (!spawn || !grid->InBounds(spawn->x / sim_field::kCoordOne, spawn->y / sim_field::kCoordOne)) return false;
        auto& field = m_session->Field();
        const bool opening = entry == AreaEntry::Opening;
        const bool leaving_opening =
            field.CurrentAreaId() == kInitialField && (field.GameFlags() & sim_field::kGameFlagScriptActive);
        Opt<sim_field::FieldActorRecord> actor;
        Opt<sim_field::FieldCamera> camera;
        if (opening) {
            camera = MineEntrance::Camera(*grid, projector);
            if (!camera) return false;
            // Scene_EnterMineWhelp invokes Scene_SetupParty(0) on the first mine entrance.
            const auto route = assets::import::SoloPartyRoute(source->bytes, m_executable, id, 0u, leader);
            actor = m_session->SceneView().OpeningActor(route, leader, spawn->facing);
            if (!actor || actor->x_fixed >= grid->Width() * sim_field::kCoordOne ||
                actor->y_fixed >= grid->Height() * sim_field::kCoordOne)
                return false;
        }
        m_edits = edits;
        m_lens.reset();
        m_focus.reset();
        if (party)
            m_session->RestoreParty(std::move(*party));
        else if (!destination)
            m_session->Party().field_order.assign(1u, leader);
        m_session->World().State().current_area_id = id;
        m_session->SceneView().ReplaceAreas(std::move(projector));
        (void)field.LoadArea(id, std::move(*grid), actor ? actor->x_fixed : spawn->x, actor ? actor->y_fixed : spawn->y,
                             std::to_underlying(spawn->facing));
        ConfigureEntrance(actor, camera, leaving_opening);
        ActivateArea(id, *spawn);
        return true;
    }
    void ConfigureEntrance(const Opt<sim_field::FieldActorRecord>& actor, const Opt<sim_field::FieldCamera>& camera,
                           bool leaving_opening) {
        auto& field = m_session->Field();
        const bool opening = actor.has_value();
        field.SetGameFlags(field.GameFlags() & static_cast<u16>(~sim_field::kGameFlagScriptActive));
        auto& scenario = field.Sequencer().State();
        if (leaving_opening || opening) {
            scenario.sub_step = 0u;
            scenario.timer = opening ? MineEntrance::kFadeTicks : 0u;
        }
        if (actor) {
            field.Camera() = *camera;
            scenario.scenario_id = 0u;
            scenario.step = MineEntrance::kStep;
            (void)field.Actors().Spawn(*actor);
            field.Leader()->SetPosZInt(actor->PosZInt());
            field.Leader()->hidden = true;
            field.SetGameFlags(field.GameFlags() | sim_field::kGameFlagScriptActive);
            m_session->StartFieldRoutes();
        }
    }
    void ActivateArea(u16 id, const Spawn& spawn) {
        const bool region = sim_world::FindWorldMapRegion(id) < sim_world::kWorldMapRegionCount;
        m_session->World().State().SetCell(spawn.x / sim_field::kCoordOne, spawn.y / sim_field::kCoordOne);
        m_session->World().State().facing = std::to_underlying(spawn.facing);
        m_session->BindTravel(*m_session->SceneView().AttachedArea(id));
        m_session->Phases().Reset(region ? GamePhase::WorldMap : GamePhase::Field, id);
        m_session->NotifyCameraCut();
    }

    [[nodiscard]] sim::DevCommandResult PreviewArea(StrView args) {
        u16 id{};
        if (args.contains('"') || !NextNumber(args, id)) return sim::DevCommandResult::Err(kPreviewAreaUsage);
        u32 leader = id == kInitialField ? MineEntrance::kWhelp : 0u;
        if (!::core::TrimAscii(args).empty() && !NextNumber(args, leader))
            return sim::DevCommandResult::Err(kPreviewAreaUsage);
        const auto suffix = ::core::TrimAscii(args);
        const bool opening = id == kInitialField && leader == MineEntrance::kWhelp && suffix == "opening";
        if (!suffix.empty() && !opening) return sim::DevCommandResult::Err(kPreviewAreaUsage);
        if (!EnterArea(id, leader, opening ? AreaEntry::Opening : AreaEntry::FreePreview))
            return sim::DevCommandResult::Err("area or character unavailable");
        return sim::DevCommandResult::Ok(std::format("ok: area {}", id), Query("world"));
    }

    [[nodiscard]] sim::DevCommandResult PreviewBattle(StrView args) {
        using Result = sim::DevCommandResult;
        const auto request = ParseBattleRequest(args);
        if (!request) return Result::Err(kPreviewBattleUsage);
        if (!m_session->SceneView().HasPartySprite(request->character)) return Result::Err("character unavailable");
        auto config = PrepareBattle(*m_session, *request);
        if (!config) return Result::Err(config.error());
        (void)m_session->SceneView().LoadBattleReady(request->character, m_disc);
        const auto area = request->area;
        if (area != m_session->Field().CurrentAreaId() || !m_session->SceneView().HasAttachedAreaEmi(area)) {
            if (!EnterArea(area, request->character)) return Result::Err("area map or scene unavailable");
        } else {
            m_session->Phases().Reset(GamePhase::Field, area);
        }
        m_session->Battle().StartBattle(std::move(*config));
        if (!m_session->TransitionPhase({sim_world::PhaseTransitionOp::Push, GamePhase::Battle, area}))
            return Result::Err("battle transition rejected");
        m_focus.reset();
        return Result::Ok("ok: battle", BattleStatus(*m_session));
    }

    [[nodiscard]] bool ApplyFieldEdits(FieldPreviewEdits edits) {
        const auto id = m_session->Field().CurrentAreaId();
        if (m_session->Phases().Current() != GamePhase::Field) return false;
        const auto source = ReadArea(id);
        SceneProjector staged;
        if (!source || !staged.AttachFieldArea(id, source->View(m_executable), edits)) return false;
        m_session->SceneView().ReplaceAreas(std::move(staged));
        m_edits = std::move(edits);
        return true;
    }

    CommandResult SetFieldHeight(StrView args) {
        u32 x{};
        u32 z{};
        f32 y{};
        auto& map = m_session->Field().Map();
        if (!NextNumber(args, x) || !NextNumber(args, z) || !NextScalar(args, y) || !::core::TrimAscii(args).empty())
            return CommandResult::Err("field_height X Z Y (height in eighths of a tile)");
        auto edit = TranslateFloor(map, x, z, y);
        if (!edit) return CommandResult::Err(edit.error());
        if (edit->corners == edit->original) return CommandResult::Ok("ok: field_height");
        auto edits = m_edits;
        const auto existing =
            std::ranges::find_if(edits.heights, [&](const auto& cell) { return cell.x == x && cell.z == z; });
        if (existing == edits.heights.end())
            edits.heights.push_back(*edit);
        else if (existing->original == edit->corners)
            edits.heights.erase(existing);
        else
            existing->corners = edit->corners;
        if (!ApplyFieldEdits(std::move(edits))) return CommandResult::Err("field unavailable");
        map.TileAt(static_cast<i32>(x), static_cast<i32>(z))->corners = edit->corners;
        return CommandResult::Ok("ok: field_height");
    }

    [[nodiscard]] const FieldModelPose* Model(StrView& args) const {
        if (m_session->Phases().Current() != GamePhase::Field) return nullptr;
        const auto* area = m_session->SceneView().AttachedArea(m_session->Field().CurrentAreaId());
        u32 id{};
        if (!area || !NextNumber(args, id)) return nullptr;
        const auto found = std::ranges::find(area->placements, id, &FieldModelPose::id);
        return found == area->placements.end() ? nullptr : &*found;
    }

    bool UpdateModel(FieldModelPose pose) {
        if (!m_session->SceneView().UpdateFieldModel(m_session->Field().CurrentAreaId(), pose)) return false;
        const auto existing = std::ranges::find(m_edits.models, pose.id, &FieldModelPose::id);
        if (existing == m_edits.models.end())
            m_edits.models.push_back(std::move(pose));
        else
            *existing = std::move(pose);
        return true;
    }

    CommandResult InspectGeometry(StrView args) const {
        const auto* pose = Model(args);
        if (!pose) return CommandResult::Err("unknown field model");
        return GeometryPage(*pose, args, m_lens);
    }

    CommandResult SetVertex(StrView args) {
        const auto* found = Model(args);
        if (!found) return CommandResult::Err("unknown field model");
        auto pose = *found;
        if (::core::TrimAscii(args) == "reset") {
            pose.edits.clear();
            if (!UpdateModel(std::move(pose))) return CommandResult::Err("field unavailable");
            return CommandResult::Ok("{}");
        }
        u32 vertex{};
        if (!NextNumber(args, vertex) || !MovePoint(pose, vertex, args))
            return CommandResult::Err("field_vertex ID VERTEX [local] X Y Z | ID [VERTEX] reset");
        ::core::json::Writer w;
        WritePoint(w, pose, vertex, m_lens);
        if (!UpdateModel(std::move(pose))) return CommandResult::Err("field unavailable");
        auto json = w.Take();
        return CommandResult::Ok(json, json);
    }

    CommandResult SetFieldModel(StrView args) {
        const auto* found = Model(args);
        if (!found) return CommandResult::Err("unknown field model");
        const auto* area = m_session->SceneView().AttachedArea(m_session->Field().CurrentAreaId());
        auto pose = *found;
        if (!NextScalar(args, pose.position.x) || !NextScalar(args, pose.position.y) ||
            !NextScalar(args, pose.position.z) || !NextScalar(args, pose.yaw) || !NextScalar(args, pose.scale) ||
            !::core::TrimAscii(args).empty() || !ValidTransform(pose, *area))
            return CommandResult::Err("field_model ID X Y Z YAW SCALE");
        if (!UpdateModel(std::move(pose))) return CommandResult::Err("field unavailable");
        return CommandResult::Ok("ok: field_model");
    }

    CommandResult Project(StrView args) {
        Vec3 at{};
        Opt<u32> model{};
        if (!NextScalar(args, at.x) || !NextScalar(args, at.y) || !NextScalar(args, at.z) ||
            (!::core::TrimAscii(args).empty() && !NextNumber(args, model.emplace())) ||
            !::core::TrimAscii(args).empty())
            return CommandResult::Err("field_project X Y Z [MODEL_ID]");
        if (m_session->Phases().Current() != GamePhase::Field || !m_view.height || !m_view.width)
            return CommandResult::Err("render a mounted field first");
        m_session->RenderVisualsInto(m_view.alpha, m_view.width, m_view.height, m_render_frame,
                                     {m_focus, m_view.reframe});
        return ProjectField(m_render_frame.scene, at, model);
    }
    CommandResult Pick(StrView args) {
        const auto* area = m_session->SceneView().AttachedArea(m_session->Field().CurrentAreaId());
        if (!area || m_session->Phases().Current() != GamePhase::Field || !m_view.height || !m_view.width)
            return CommandResult::Err("render a mounted field first");
        f32 x{};
        f32 y{};
        if (!NextScalar(args, x) || !NextScalar(args, y) || !::core::TrimAscii(args).empty() || x < 0 || x > 1 ||
            y < 0 || y > 1)
            return CommandResult::Err("field_pick X Y (normalized viewport)");
        m_session->RenderVisualsInto(m_view.alpha, m_view.width, m_view.height, m_render_frame,
                                     {m_focus, m_view.reframe});
        return PickField(m_render_frame.scene, *area, x, y);
    }

    CommandResult SetFieldCamera(StrView args) {
        if (::core::TrimAscii(args) == "reset") {
            m_focus.reset();
            return CommandResult::Ok("ok: field_camera");
        }
        const auto& map = m_session->Field().Map();
        f32 x{};
        f32 z{};
        if (m_session->Phases().Current() != GamePhase::Field || !NextScalar(args, x) || !NextScalar(args, z) ||
            !::core::TrimAscii(args).empty() || x < 0 || z < 0 || x >= map.Width() || z >= map.Height())
            return CommandResult::Err("field_camera X Z | reset");
        const auto height =
            map.SampleHeight(static_cast<i32>(x * sim_field::kCoordOne), static_cast<i32>(z * sim_field::kCoordOne));
        m_focus = sdk::Float3{x, height * kFieldHeightScale, z};
        return CommandResult::Ok("ok: field_camera");
    }

    [[nodiscard]] bool RegisterFieldCommands() {
        const auto add = [this](StrView usage, Str summary, sim::DevCommandHandler handler, bool mutates = false) {
            return m_commands.RegisterCommand({.name = Str{usage.substr(0, usage.find(' '))},
                                               .category = "session",
                                               .usage = Str{usage},
                                               .summary = std::move(summary),
                                               .mutates_state = mutates},
                                              std::move(handler));
        };
        return add("field_geometry ID [OFFSET]", "Inspect mounted model vertices and triangles",
                   [this](const auto& ctx) { return InspectGeometry(ctx.args); }) &&
               add(
                   "field_vertex ID VERTEX [local] X Y Z | ID [VERTEX] reset",
                   "Move or reset model vertices for a single placement",
                   [this](const auto& ctx) { return SetVertex(ctx.args); }, true) &&
               add("field_info [OFFSET]", "Inspect mounted tiles and model placements",
                   [this](const auto& ctx) { return FieldInfo(*m_session, ctx.args); }) &&
               add("field_project X Y Z [MODEL_ID]", "Project world axes and visible bounds into the preview viewport",
                   [this](const auto& ctx) { return Project(ctx.args); }) &&
               add("field_pick X Y", "Pick a model or floor in the normalized preview viewport",
                   [this](const auto& ctx) { return Pick(ctx.args); }) &&
               add("field_camera X Z | reset", "Focus the preview on a map position or restore the original camera",
                   [this](const auto& ctx) { return SetFieldCamera(ctx.args); }) &&
               add(
                   "field_height X Z Y", "Move a preview floor and collision together",
                   [this](const auto& ctx) { return SetFieldHeight(ctx.args); }, true) &&
               add(
                   "field_model ID X Y Z YAW SCALE", "Transform a mounted model in the preview",
                   [this](const auto& ctx) { return SetFieldModel(ctx.args); }, true);
    }

    [[nodiscard]] bool RegisterBattleCommands() {
        const auto preview = [this](const sim::DevCommandContext& ctx) { return PreviewBattle(ctx.args); };
        const auto status = [this](const sim::DevCommandContext&) {
            const auto json = BattleStatus(*m_session);
            return sim::DevCommandResult::Ok(json, json);
        };
        return m_commands.RegisterCommand(
                   {
                       .name = "preview_battle",
                       .category = "session",
                       .usage = Str{kPreviewBattleUsage},
                       .summary = "Stage a mounted enemy and a party member with one ability",
                       .mutates_state = true,
                   },
                   preview) &&
               m_commands.RegisterCommand(
                   {
                       .name = "battle_status",
                       .category = "session",
                       .usage = "battle_status",
                       .summary = "Inspect the current battle and combatant slots",
                   },
                   status);
    }

    [[nodiscard]] bool RegisterCommands() {
        using Result = sim::DevCommandResult;
        const auto status = [this](const sim::DevCommandContext&) {
            const auto json = Query("world");
            return Result::Ok(json, json);
        };
        const auto preview = [this](const sim::DevCommandContext& ctx) { return PreviewArea(ctx.args); };
        const auto vanilla = [this](const sim::DevCommandContext& ctx) {
            if (ctx.args != "on" && ctx.args != "off") return Result::Err("expected on or off");
            m_session->SetPolicy(ctx.args == "on" ? kVanillaPolicy : kEnhancedPolicy);
            return Result::Ok("ok: vanilla " + Str{ctx.args}, Query("world"));
        };
        return m_commands.RegisterCommand(
                   {.name = "status", .category = "session", .usage = "status", .summary = "Inspect the running field"},
                   status) &&
               m_commands.RegisterCommand({.name = "preview_area",
                                           .category = "session",
                                           .usage = Str{kPreviewAreaUsage},
                                           .summary = "Load an area from the mounted catalog",
                                           .mutates_state = true},
                                          preview) &&
               m_commands.RegisterCommand({.name = "vanilla",
                                           .category = "session",
                                           .usage = "vanilla on|off",
                                           .summary = "Switch enhancement policy",
                                           .mutates_state = true},
                                          vanilla) &&
               RegisterFieldCommands() && RegisterBattleCommands();
    }

    struct {
        f64 alpha;
        u32 width, height;
        bool reframe;
    } m_view{};
    Opt<FieldLens> m_lens;
    PatchSet m_patches;
    FieldPreviewEdits m_edits;
    Opt<sdk::Float3> m_focus;
    bool RestoreProfile(const sdk::HostServiceTable& host) {
        auto image = save::ReadProfile(host, m_slot);
        if (!image) return false;
        sim_party::PartySimulationState party;
        if (!sim_party::RestoreFromSaveImage(*image, party, &m_session->Catalog()) || party.field_order.empty() ||
            !std::in_range<u16>(party.area_id))
            return false;
        const Spawn spawn{static_cast<i32>(party.entry_x_fixed), static_cast<i32>(party.entry_y_fixed),
                          static_cast<sim_field::Facing>(party.entry_facing)};
        const auto id = static_cast<u16>(party.area_id);
        const auto leader = party.field_order.front();
        return EnterArea(id, leader, AreaEntry::Default, spawn, std::move(party));
    }

    void ShowSlots(const sdk::HostServiceTable& host) {
        const auto ui = sdk::HostServices{&host}.UI();
        const auto slots = save::ProfileSlots(host);
        m_slot_count = static_cast<u32>(slots.size());
        (void)ui.SetValue("save_slots.size", {sdk::kUIInt, false, static_cast<i64>(slots.size()), 0.0, nullptr});
        for (usize i = 0; i < slots.size(); ++i) {
            const auto key = std::format("save_slots[{}].", i);
            (void)ui.SetValue((key + "index").c_str(), {sdk::kUIInt, false, static_cast<i64>(i + 1), 0.0, nullptr});
            (void)ui.SetValue((key + "label").c_str(), {sdk::kUIText, false, 0, 0.0, slots[i].c_str()});
        }
    }

    void WriteSlot(const sdk::HostServiceTable& host) {
        if (!m_overwrite && save::ReadProfile(host, m_slot)) {
            m_status = "Confirm overwrite";
            m_overwrite = true;
            return;
        }
        m_overwrite = false;
        m_status = m_session->SaveProfile(host, m_slot) ? "Saved" : "Cannot save slot";
        ShowSlots(host);
    }

    void Browser(const sdk::HostServiceTable& host, u32 pressed) {
        const auto ui = sdk::HostServices{&host}.UI();
        if (!m_browser) {
            if (!ui.ShowScreen("save_browser")) return;
            ShowSlots(host);
            m_browser = true;
            m_reading = false;
            m_overwrite = false;
            m_status = "Choose a slot";
        }
        if (pressed & sdk::kInputCancel) {
            (void)ui.HideScreen("save_browser");
            m_browser = false;
            return;
        }
        if (!m_slot_count) return;
        if (pressed & (sdk::kInputUp | sdk::kInputDown | sdk::kInputLeft | sdk::kInputRight)) {
            m_overwrite = false;
            m_status = "Choose a slot";
        }
        if (pressed & sdk::kInputUp) m_slot = m_slot == 1 ? m_slot_count : m_slot - 1;
        if (pressed & sdk::kInputDown) m_slot = m_slot % m_slot_count + 1;
        if (pressed & (sdk::kInputLeft | sdk::kInputRight)) m_reading = !m_reading;
        if (pressed & sdk::kInputConfirm) {
            if (m_reading && RestoreProfile(host)) {
                (void)ui.HideScreen("save_browser");
                m_browser = false;
                return;
            }
            if (m_reading)
                m_status = "Cannot load slot";
            else
                WriteSlot(host);
        }
        (void)ui.SetValue("menu.text_layout", {sdk::kUIBool, true, 0, 0.0, nullptr});
        (void)ui.SetValue("save.ready", {sdk::kUIBool, true, 0, 0.0, nullptr});
        (void)ui.SetValue("save.heading", {sdk::kUIText, false, 0, 0.0, m_reading ? "Load" : "Save"});
        (void)ui.SetValue("save.port_label", {sdk::kUIText, false, 0, 0.0, "Card 1"});
        (void)ui.SetValue("save.status", {sdk::kUIText, false, 0, 0.0, m_status});
        (void)ui.SetValue("save.selected_slot", {sdk::kUIInt, false, m_slot, 0.0, nullptr});
    }

    UiActionRouter m_actions{};
    u32 m_previous_pulse{};
    bool m_overwrite = false;
    bool m_browser = false;
    bool m_reading = false;
    u32 m_slot_count{};
    u32 m_slot = 1;
    const char* m_status = "";
    MountedDisc m_disc;
    std::vector<byte> m_executable;
    std::unique_ptr<ModernGameSession> m_session = std::make_unique<ModernGameSession>();
    ModernRenderFrame m_render_frame{};
    AudioProjectionResult m_audio_frame{};
    sim::DevCommandRegistry m_commands;
};

using Slot = std::unique_ptr<PreviewSession>;
using Host = sdk::HostServiceTable;

[[nodiscard]] Slot* Storage(const Host* host) noexcept {
    return static_cast<Slot*>(sdk::HostServices{host}.Runtime().InstanceStorage(sizeof(Slot), alignof(Slot)));
}

// Allocation and parser failures stay on the game side of the C boundary.
template <class Fn> bool WithSession(const Host* host, Fn&& fn) noexcept {
    auto* slot = Storage(host);
    if (!slot || !*slot) return false;
    try {
        return fn(**slot);
    } catch (const std::exception& e) {
        sdk::HostServices{host}.Log().Write(sdk::kLogChannelGame, sdk::kLogLevelError, __FILE__, __LINE__, e.what());
        return false;
    }
}

[[nodiscard]] bool Load(const Host* host, bool) noexcept {
    auto* slot = Storage(host);
    if (!slot || !sdk::SupportsVFS(host)) return false;
    try {
        auto session = std::make_unique<PreviewSession>(host);
        if (!session->Start(host)) return false;
        if (session->HasContent() && sdk::SupportsUI(host)) {
            auto& game = session->Game();
            constexpr u32 kInitialUiWidth = 1280u;
            constexpr u32 kInitialUiHeight = 720u;
            ModernRenderFrame frame{};
            game.RenderVisualsInto(0.0, kInitialUiWidth, kInitialUiHeight, frame);
            if (!game.AudioUiView().SubmitUiBindings(*host, frame.ui)) return false;
        }
        std::construct_at(slot, std::move(session));
        return true;
    } catch (const std::exception& e) {
        sdk::HostServices{host}.Log().Write(sdk::kLogChannelGame, sdk::kLogLevelError, __FILE__, __LINE__, e.what());
        return false;
    }
}

void Unload(const Host* host, bool) noexcept {
    if (Slot* slot = Storage(host)) std::destroy_at(slot);
}

void Tick(const Host* host, f64) noexcept {
    WithSession(host, [host](PreviewSession& instance) {
        if (!instance.HasContent()) return false;
        sdk::GameInput raw{};
        if (!sdk::HostServices{host}.Presentation().ReadInput(&raw)) return false;
        instance.Advance(*host, raw);
        return !sdk::SupportsAudio(host) || AudioUiProjector::SubmitToAudio(*host, instance.ProjectAudioFrame());
    });
}

[[nodiscard]] bool SubmitTelemetry(const Host* host, const ModernGameSession& game, const ModernRenderFrame& frame) {
    if (!sdk::SupportsFrameHUD(host)) return true;
    const auto& world = game.World().State();
    const auto* leader = game.Phases().Current() == GamePhase::WorldMap ? nullptr : game.Field().Leader();
    const auto cells = [](i32 fixed) { return static_cast<f32>(fixed) / sim_field::kCoordOne; };
    const auto area = frame.scene.area_id;
    constexpr usize kLocationBufSize = 24u;
    std::array<char, kLocationBufSize> location{};
    (void)std::snprintf(location.data(), location.size(), "area%03u", area);
    const std::array<sdk::HudCounter, 4> counters{{
        {"ticks", static_cast<usize>(game.TickCount())},
        {"area_id", area},
        {"zenny", std::in_range<usize>(game.Party().zenny) ? static_cast<usize>(game.Party().zenny) : 0u},
        {"meshes", frame.scene.meshes.size()},
    }};
    sdk::FrameHUD hud{};
    hud.active_mode = frame.ui.phase_name.c_str();
    hud.location = location.data();
    hud.pos_x = cells(leader ? leader->x_fixed : world.x_fixed);
    hud.pos_y = cells(leader ? leader->y_fixed : world.y_fixed);
    hud.pos_z = leader ? cells(leader->z_fixed) : 0.0f;
    hud.counters = counters.data();
    hud.counter_count = counters.size();
    return sdk::HostServices{host}.Presentation().SubmitHUD(&hud);
}

// Render lists replace the last submission. Pending mounts own an empty scene,
// including on hosts that display their own content between extractions.
bool SubmitIdleFrame(const Host& host) {
    const auto output = sdk::HostServices{&host}.Presentation();
    const sdk::DrawList2D overlay{};
    const sdk::FrameHUD hud{};
    return output.Draw2D(&overlay) && output.SubmitHUD(&hud) && SceneProjector::SubmitToRender(host, {});
}

void Render(const Host* host, f64 alpha) noexcept {
    WithSession(host, [host, alpha](PreviewSession& instance) {
        if (!instance.HasContent()) return SubmitIdleFrame(*host);
        sdk::GameInput raw{};
        if (!sdk::HostServices{host}.Presentation().ReadInput(&raw) || !raw.width || !raw.height) return false;
        auto& game = instance.Game();
        const bool reframe = !game.IsVanilla() && (host->capability_flags & sdk::kServiceCapPreviewReframing) != 0u;
        const auto& frame = instance.RenderFrame(alpha, raw.width, raw.height, reframe);
        return game.SubmitVisuals(*host, frame) && SubmitTelemetry(host, game, frame);
    });
}

bool Save(const Host* host, const sdk::StateWriter* writer) noexcept {
    if (!writer || !writer->write) return false;
    return WithSession(host, [writer](PreviewSession& instance) {
        std::vector<byte> bytes;
        return instance.Save(bytes) && writer->write(writer->ctx, kModernStateVersion, bytes.data(), bytes.size());
    });
}

bool Restore(const Host* host, const sdk::StateView* state) noexcept {
    if (!state || !state->data || state->schema_version != kModernStateVersion) return false;
    return WithSession(host, [state](PreviewSession& instance) {
        return instance.Restore({static_cast<const byte*>(state->data), state->size});
    });
}

bool ReloadMods(const Host* host, const sdk::StrView* paths, usize count) noexcept {
    if (!paths && count != 0u) return false;
    return WithSession(host, [=](PreviewSession& instance) {
        instance.Reload(host, {paths, count});
        return true;
    });
}

template <auto Operation>
bool Reply(const Host* host, sdk::StrView input, char* out, usize capacity, usize* size) noexcept {
    if (!input.utf8 || !input.size || !size) return false;
    *size = 0u;
    return WithSession(host, [&](PreviewSession& instance) {
        auto text = (instance.*Operation)({input.utf8, input.size});
        *size = text.size();
        if (text.empty() || !out || capacity <= text.size()) return false;
        std::memcpy(out, text.c_str(), text.size() + 1u);
        return true;
    });
}

constexpr sdk::GameModuleContract kModule{
    .abi_version = sdk::kContractABIVersion,
    .struct_size = sizeof(sdk::GameModuleContract),
    .state_schema_version = kModernStateVersion,
    .flags = sdk::kModuleFlagHotReloadable | sdk::kModuleFlagStateHandover | sdk::kModuleFlagRenderExtract |
             sdk::kModuleFlagDocumentUi,
    .game_id = "bof3.modern",
    .game_version = "1.4.0",
    .on_load = Load,
    .on_quiesce = nullptr,
    .on_unload = Unload,
    .on_tick = Tick,
    .on_render_extract = Render,
    .serialize_state = Save,
    .deserialize_state = Restore,
    .reload_mods = ReloadMods,
    .query_domain_json = Reply<&PreviewSession::Query>,
    .exec_dev_command = Reply<&PreviewSession::Execute>,
    .native_tick_hz = [](const Host*) { return 1.0 / kFixedTickSecondsF64; },
};

} // namespace
} // namespace bof3::view

extern "C" ENGINE_GAME_MODULE_EXPORT const sdk::GameModuleContract* engine_game_module_get_api(void) {
    return &bof3::view::kModule;
}
