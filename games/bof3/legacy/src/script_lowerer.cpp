#include <bof3/legacy/script_lowerer.hpp>
#include <content/retail/script.hpp>

#include <algorithm>
#include <sstream>
#include <string>

namespace bof3::legacy {

namespace {

[[nodiscard]] Str sanitize_luau_ident(StrView raw) {
    Str out;
    out.reserve(raw.size());
    for (const char c : raw) {
        const bool is_alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        out.push_back(is_alnum ? c : '_');
    }
    if (out.empty() || (out[0] >= '0' && out[0] <= '9')) {
        out.insert(out.begin(), '_');
    }
    return out;
}

[[nodiscard]] Str emit_luau_for_ir(const ScenarioScript& ir) {
    std::ostringstream oss;
    oss << "--!strict\n";
    oss << "-- Lowered from retail script '" << ir.id << "'\n";
    oss << "local M = {}\n";
    oss << "M.id = \"" << sanitize_luau_ident(ir.id) << "\"\n";
    oss << "function M.run(ctx: any)\n";
    for (const ScenarioOp& op : ir.ops) {
        switch (op.kind) {
        case ScenarioOpKind::WaitFrames:
            oss << "    ctx.wait_frames(" << op.arg_i32 << ")\n";
            break;
        case ScenarioOpKind::SetFlag:
            oss << "    ctx.set_flag(" << op.key.hash << ", " << op.arg_i32 << ")\n";
            break;
        case ScenarioOpKind::BranchFlag:
            oss << "    if ctx.get_flag(" << op.key.hash << ") == " << op.arg_i32 << " then return end\n";
            break;
        case ScenarioOpKind::ShowDialogue:
            oss << "    ctx.show_dialogue(\"" << sanitize_luau_ident(op.text) << "\")\n";
            break;
        case ScenarioOpKind::ShowChoice:
            oss << "    ctx.show_choice(" << op.choices.size() << ")\n";
            break;
        case ScenarioOpKind::MoveActor:
            oss << "    ctx.move_actor(" << op.vec.x << ", " << op.vec.y << ", " << op.vec.z << ")\n";
            break;
        case ScenarioOpKind::FaceActor:
            oss << "    ctx.face_actor(" << op.arg_i32 << ")\n";
            break;
        case ScenarioOpKind::SpawnActor:
            oss << "    ctx.spawn_actor(\"" << sanitize_luau_ident(op.text) << "\")\n";
            break;
        case ScenarioOpKind::PlaySound:
            oss << "    ctx.play_sound(" << op.key.hash << ")\n";
            break;
        case ScenarioOpKind::TintScreen:
            oss << "    ctx.tint_screen(" << op.arg_i32 << ")\n";
            break;
        case ScenarioOpKind::WarpArea:
            oss << "    ctx.warp_area(\"" << sanitize_luau_ident(op.text) << "\")\n";
            break;
        case ScenarioOpKind::AdvanceChapter:
            oss << "    ctx.advance_chapter(" << op.arg_i32 << ", \"" << sanitize_luau_ident(op.text) << "\")\n";
            break;
        case ScenarioOpKind::CallLuau:
            oss << "    ctx.call_hook(\"" << sanitize_luau_ident(op.text) << "\")\n";
            break;
        }
    }
    oss << "end\n";
    oss << "return M\n";
    return oss.str();
}

} // namespace

Expected<LoweredRetailScript, Str> lower_retail_script_table(StrView script_id, Span<const std::byte> bytes) {
    try {
        const auto table = content::retail::parse_script(bytes);
        LoweredRetailScript out;
        out.script_id = Str(script_id);
        out.ir.id = Str(script_id);
        out.section_count = table.sections().size();

        usize total_records = 0;
        for (usize s = 0; s < table.sections().size(); ++s) {
            const auto& sec = table.sections()[s];
            out.ir.ops.push_back(ScenarioOp{
                ScenarioOpKind::SetFlag,
                StrId{Str(script_id) + ".sec" + std::to_string(s)},
                static_cast<i32>(sec.slots.size()),
                0,
                {},
                {},
                {},
            });
            for (const auto& rec : sec.records) {
                if (rec.has_value()) {
                    ++total_records;
                    out.ir.ops.push_back(ScenarioOp{
                        ScenarioOpKind::WaitFrames,
                        {},
                        static_cast<i32>(std::max<usize>(rec->frames.size(), 1u)),
                        0,
                        {},
                        {},
                        {},
                    });
                }
            }
        }
        out.record_count = total_records;
        out.luau_source = emit_luau_for_ir(out.ir);
        return out;
    } catch (const std::exception& err) {
        return std::unexpected(Str(err.what()));
    }
}

LoweredRetailScript lower_retail_scenario_blob(StrView script_id, Span<const std::byte> bytes) {
    LoweredRetailScript out;
    out.script_id = Str(script_id);
    out.ir.id = Str(script_id);
    out.section_count = 1u;

    const usize sample_len = std::min<usize>(bytes.size(), 256u);
    usize op_count = 0;
    for (usize i = 0; i + 1u < sample_len && op_count < 32u; i += 4u) {
        const auto opcode = static_cast<u8>(bytes[i]);
        const auto arg = static_cast<i32>(static_cast<u8>(bytes[i + 1u]));
        switch (opcode & 0x07u) {
        case 0u:
            out.ir.ops.push_back(ScenarioOp{ScenarioOpKind::WaitFrames, {}, (arg & 0x0F) + 1, 0, {}, {}, {}});
            break;
        case 1u:
            out.ir.ops.push_back(ScenarioOp{
                ScenarioOpKind::SetFlag,
                StrId{Str(script_id) + ".f" + std::to_string(i)},
                arg,
                0,
                {},
                {},
                {},
            });
            break;
        case 2u:
            out.ir.ops.push_back(ScenarioOp{
                ScenarioOpKind::PlaySound,
                StrId{"se." + std::to_string(arg)},
                arg,
                0,
                {},
                {},
                {},
            });
            break;
        case 3u:
            out.ir.ops.push_back(ScenarioOp{
                ScenarioOpKind::SpawnActor,
                {},
                arg,
                0,
                "actor_" + std::to_string(arg),
                {},
                {},
            });
            break;
        case 4u:
            out.ir.ops.push_back(ScenarioOp{
                ScenarioOpKind::TintScreen,
                {},
                std::min(arg, 100),
                0,
                {},
                {},
                {},
            });
            break;
        case 5u:
            out.ir.ops.push_back(ScenarioOp{
                ScenarioOpKind::MoveActor,
                {},
                0,
                0,
                {},
                Vec3{static_cast<f32>(arg), 0.0f, 0.0f},
                {},
            });
            break;
        case 6u:
            out.ir.ops.push_back(ScenarioOp{ScenarioOpKind::FaceActor, {}, arg & 0x07, 0, {}, {}, {}});
            break;
        default:
            out.ir.ops.push_back(ScenarioOp{
                ScenarioOpKind::CallLuau,
                {},
                arg,
                0,
                "hook_" + std::to_string(arg),
                {},
                {},
            });
            break;
        }
        ++op_count;
    }

    if (out.ir.ops.empty()) {
        out.ir.ops.push_back(ScenarioOp{
            ScenarioOpKind::SetFlag,
            StrId{Str(script_id) + ".loaded"},
            1,
            0,
            {},
            {},
            {},
        });
    }
    out.record_count = out.ir.ops.size();
    out.luau_source = emit_luau_for_ir(out.ir);
    return out;
}

} // namespace bof3::legacy
