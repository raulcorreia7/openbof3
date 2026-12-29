#include <bof3/render/scene/session.hpp>
#include <bof3/story/areas/area.hpp>

#include "host_internal.hpp"

#include <format>
#include <limits>
#include <utility>

namespace bof3 {

struct Session::Impl {
    // The host creates a temporary context for each entry, script and tick.
    // Keep the area simulation with the session across those calls.
    struct AreaBinding {
        scene::SceneHost& host;
        decltype(story::AreaProgram::on_enter) enter;
        decltype(story::AreaProgram::on_tick) tick;
        decltype(story::AreaProgram::on_area_script) script;
        story::AreaPuzzleState puzzle{};
        story::DesertNavState desert{};

        static AreaBinding& Resume(story::AreaScriptContext& ctx) {
            auto& binding = *static_cast<AreaBinding*>(ctx.program->userdata);
            ctx.puzzle = binding.puzzle;
            ctx.desert_nav = binding.desert;
            const auto& vars = binding.host.ScenarioState().script_vars;
            ctx.puzzle.script_var_0 = vars[0];
            ctx.puzzle.script_var_1 = vars[1];
            ctx.puzzle.script_var_2 = vars[2];
            if (const auto* field = std::get_if<scene::FieldScene>(&binding.host.ActiveScene())) {
                ctx.puzzle.facing = field->controller.Leader().facing;
                if (field->last_dialogue_choice >= 0)
                    ctx.puzzle.message_choice = static_cast<u8>(field->last_dialogue_choice);
            }
            const auto& roster = binding.host.Roster();
            if (const auto* leader = roster.Find(roster.leader))
                ctx.puzzle.leader_character_id = static_cast<u8>(leader->identity.character_id);
            const auto* area = binding.host.CurrentArea();
            if (area && ctx.player_cell_x >= 0 && ctx.player_cell_y >= 0 &&
                std::cmp_less(ctx.player_cell_x, area->width) && std::cmp_less(ctx.player_cell_y, area->height)) {
                const usize index =
                    static_cast<usize>(ctx.player_cell_y) * area->width + static_cast<usize>(ctx.player_cell_x);
                if (index < area->cell_codes.size()) ctx.puzzle.cell_type = area->cell_codes[index];
            }
            return binding;
        }

        void Save(const story::AreaScriptContext& ctx) {
            puzzle = ctx.puzzle;
            desert = ctx.desert_nav;
            auto& vars = host.ScenarioState().script_vars;
            vars[0] = static_cast<u8>(puzzle.script_var_0);
            vars[1] = static_cast<u8>(puzzle.script_var_1);
            vars[2] = static_cast<u8>(puzzle.script_var_2);
            if (puzzle.pending_warp_area <= std::numeric_limits<u16>::max() && !host.FadeState().active) {
                const auto area = static_cast<u16>(puzzle.pending_warp_area);
                const auto cell = puzzle.pending_warp_cell;
                host.BeginFieldWarpFade(area, std::format("area{:03d}", area),
                                        ::core::Vec3{static_cast<f32>(cell.x), 0.0f, static_cast<f32>(cell.y)});
                puzzle.pending_warp_area = std::numeric_limits<u32>::max();
            }
        }
    };

    std::vector<AreaBinding> areas{};
    scene::SceneHost host{};

    Impl() {
        auto& programs = host.Areas();
        areas.reserve(programs.Count());
        for (const auto& entry : programs.Entries()) {
            auto* program = programs.FindMutable(entry.id);
            if (!program || program->userdata ||
                (!story::HasCustomAreaCallback(entry.id) && entry.id != story::Id(story::Area::DesertOfDeath)))
                continue;
            auto& binding = areas.emplace_back(host, program->on_enter, program->on_tick, program->on_area_script);
            program->userdata = &binding;
            program->on_enter = [](story::AreaScriptContext& ctx) {
                auto& area = *static_cast<AreaBinding*>(ctx.program->userdata);
                area.puzzle = {};
                area.desert = {};
                AreaBinding::Resume(ctx);
                if (area.enter) area.enter(ctx);
                area.Save(ctx);
            };
            program->on_tick = [](story::AreaScriptContext& ctx) {
                const bool held = ctx.puzzle.input_held;
                auto& area = AreaBinding::Resume(ctx);
                ctx.puzzle.input_held = held;
                if (area.tick) area.tick(ctx);
                area.Save(ctx);
            };
            program->on_area_script = [](story::AreaScriptContext& ctx, u8 index) -> u8 {
                auto& area = AreaBinding::Resume(ctx);
                const u8 facing = area.script ? area.script(ctx, index) : ctx.result_facing;
                area.Save(ctx);
                return facing;
            };
        }
    }
};

Session::Session() : m_impl(::core::memory::MakeHeapBox<Impl>()) {}
Session::~Session() = default;
Session::Session(Session&&) noexcept = default;
Session& Session::operator=(Session&&) noexcept = default;

bool Session::Load(const sdk::HostServiceTable* services, bool is_reload) {
    return m_impl->host.Load(services, is_reload);
}

void Session::Quiesce(const sdk::HostServiceTable* services, bool is_reload) noexcept {
    m_impl->host.Quiesce(services, is_reload);
}

void Session::Unload(const sdk::HostServiceTable* services, bool is_reload) noexcept {
    m_impl->host.Unload(services, is_reload);
}

void Session::Tick(const sdk::HostServiceTable* services, ::core::f64 engine_dt) {
    m_impl->host.Tick(services, engine_dt);
}

void Session::RenderExtract(const sdk::HostServiceTable* services, ::core::f64 alpha) const {
    m_impl->host.RenderExtract(services, alpha);
}

::core::usize Session::Serialize(std::vector<::core::byte>& out_bytes) const {
    return m_impl->host.Serialize(out_bytes);
}

bool Session::Deserialize(::core::ByteSpan bytes) {
    return m_impl->host.Deserialize(bytes);
}

bool Session::ReloadMods(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths,
                         ::core::usize mod_count) {
    return m_impl->host.ReloadMods(services, mod_paths, mod_count);
}

bool Session::QueryDomainJSON(::core::StrView domain_name, char* out_json, ::core::usize capacity,
                              ::core::usize* out_size) const {
    return m_impl->host.QueryDomainJson(domain_name, out_json, capacity, out_size);
}

bool Session::ExecDevCommand(::core::StrView command_line, char* out_reply, ::core::usize capacity,
                             ::core::usize* out_size) {
    return m_impl->host.ExecDevCommand(command_line, out_reply, capacity, out_size);
}

const char* Session::ActiveModeName() const noexcept {
    return m_impl->host.ActiveModeName();
}

::core::u64 Session::TickCount() const noexcept {
    return m_impl->host.TickCount();
}

::core::u64 Session::ReloadCount() const noexcept {
    return m_impl->host.ReloadCount();
}

} // namespace bof3
