#include <bof3/legacy/script_lowerer.hpp>
#include <content/retail/addresses.hpp>
#include <content/retail/messages.hpp>
#include <content/retail/script.hpp>
#include <foundation/base/bytes.hpp>

#include "catalog.hpp"
#include "field_conditions.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <sstream>
#include <variant>

namespace bof3::legacy {
namespace {
using content::localization::TextCode;
using content::localization::TextControl;
using content::retail::usa_addresses;
using foundation::base::load_be;
using foundation::base::read_le;

void append_luau_string(std::ostringstream& oss, StrView text) {
    oss << '"';
    for (const char c : text) {
        if (c == '\\') {
            oss << "\\\\";
        } else if (c == '"') {
            oss << "\\\"";
        } else if (c == '\n') {
            oss << "\\n";
        } else if (c == '\r') {
            oss << "\\r";
        } else if (c == '\t') {
            oss << "\\t";
        } else if (static_cast<u8>(c) < 0x20u) {
            oss << ' ';
        } else {
            oss << c;
        }
    }
    oss << '"';
}

Str resolve_symbol_key(const ScenarioOp& op, StrView prefix) {
    if (!op.text.empty()) return op.text;
    return std::format("{}_{:016x}", prefix, op.key.hash);
}

void emit_luau_op(std::ostringstream& oss, const ScenarioOp& op, usize index, StrView indent) {
    switch (op.kind) {
    case ScenarioOpKind::WaitFrames:
        oss << indent << "ctx.wait_frames(" << op.arg_i32 << ")\n";
        break;
    case ScenarioOpKind::ShowDialogue:
        oss << indent << "ctx.show_message(" << op.arg_i32 << ")\n";
        break;
    case ScenarioOpKind::ShowChoice: {
        oss << indent << "local _choices_" << index << ": ScenarioChoiceList = {";
        for (usize i = 0; i < op.choices.size(); ++i) {
            if (i > 0u) oss << ", ";
            append_luau_string(oss, op.choices[i]);
        }
        oss << "}\n" << indent << "local _ = ctx.show_choice(_choices_" << index << ")\n";
        break;
    }
    case ScenarioOpKind::SetFlag:
        oss << indent << "ctx.set_flag(";
        append_luau_string(oss, resolve_symbol_key(op, "flag"));
        oss << ", " << op.arg_i32 << ")\n";
        break;
    case ScenarioOpKind::BranchFlag:
        break;
    case ScenarioOpKind::MoveActor:
        oss << indent << "ctx.move_actor(";
        append_luau_string(oss, op.text.empty() ? StrView{"actor"} : StrView{op.text});
        oss << ", " << op.vec.x << ", " << op.vec.y << ", " << op.vec.z << ")\n";
        break;
    case ScenarioOpKind::FaceActor:
        oss << indent << "ctx.face_actor(";
        append_luau_string(oss, op.text.empty() ? StrView{"actor"} : StrView{op.text});
        oss << ", " << op.arg_i32 << ")\n";
        break;
    case ScenarioOpKind::PlaySound:
        oss << indent << "ctx.play_sound(";
        append_luau_string(oss, resolve_symbol_key(op, "se"));
        oss << ")\n";
        break;
    case ScenarioOpKind::TintScreen:
        oss << indent << "ctx.tint_screen(" << op.arg_i32 << ")\n";
        break;
    case ScenarioOpKind::WarpArea:
        oss << indent << "ctx.warp_area(";
        append_luau_string(oss, op.text);
        oss << ", " << op.vec.x << ", " << op.vec.y << ", " << op.vec.z << ")\n";
        break;
    case ScenarioOpKind::AdvanceChapter:
        oss << indent << "ctx.advance_chapter(" << op.arg_i32 << ", ";
        append_luau_string(oss, op.text);
        oss << ")\n";
        break;
    case ScenarioOpKind::SpawnActor:
    case ScenarioOpKind::CallLuau:
        break;
    }
}

// Emits a strict-typed Luau scenario module whose run context mirrors ScenarioOpKind without inline table types.
Str emit_luau_for_ir(const ScenarioScript& ir) {
    std::ostringstream oss;
    oss << "--!strict\n"
        << "export type ScenarioChoiceList = { string }\n\n"
        << "export type ScenarioRunContext = {\n"
        << "\twait_frames: (frames: number) -> (),\n"
        << "\tshow_message: (message_id: number) -> (),\n"
        << "\tshow_choice: (choices: ScenarioChoiceList) -> number,\n"
        << "\tset_flag: (key: string, value: number) -> (),\n"
        << "\tget_flag: (key: string) -> number,\n"
        << "\tmove_actor: (actor_id: string, x: number, y: number, z: number) -> (),\n"
        << "\tface_actor: (actor_id: string, facing: number) -> (),\n"
        << "\tplay_sound: (sound_id: string) -> (),\n"
        << "\ttint_screen: (level: number) -> (),\n"
        << "\twarp_area: (area_id: string, x: number, y: number, z: number) -> (),\n"
        << "\tadvance_chapter: (chapter_index: number, scenario_id: string) -> (),\n"
        << "}\n\n"
        << "local M = {}\n"
        << "M.id = \"";
    for (const char c : ir.id) {
        const bool safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        oss << (safe ? c : '_');
    }
    oss << "\"\n\nfunction M.run(ctx: ScenarioRunContext): ()\n";

    const bool has_branches =
        std::ranges::any_of(ir.ops, [](const ScenarioOp& op) { return op.kind == ScenarioOpKind::BranchFlag; });
    if (!has_branches) {
        for (usize i = 0; i < ir.ops.size(); ++i) emit_luau_op(oss, ir.ops[i], i, "\t");
    } else {
        oss << "\tlocal ip: number = 1\n"
            << "\tlocal steps: number = 0\n"
            << "\twhile ip <= " << ir.ops.size() << " and steps < 4096 do\n"
            << "\t\tsteps += 1\n";
        for (usize i = 0; i < ir.ops.size(); ++i) {
            const auto& op = ir.ops[i];
            oss << "\t\tif ip == " << (i + 1u) << " then\n";
            if (op.kind == ScenarioOpKind::BranchFlag) {
                const usize target = std::min(op.branch_target, ir.ops.size()) + 1u;
                oss << "\t\t\tif ctx.get_flag(";
                append_luau_string(oss, resolve_symbol_key(op, "flag"));
                oss << ") == " << op.arg_i32 << " then\n"
                    << "\t\t\t\tip = " << target << "\n"
                    << "\t\t\telse\n"
                    << "\t\t\t\tip += 1\n"
                    << "\t\t\tend\n";
            } else {
                emit_luau_op(oss, op, i, "\t\t\t");
                oss << "\t\t\tip += 1\n";
            }
            oss << "\t\t\tcontinue\n\t\tend\n";
        }
        oss << "\t\tbreak\n\tend\n";
    }
    oss << "end\n\nreturn M\n";
    return oss.str();
}

// Resolves a MIPS jal with an immediate register assignment in its branch delay slot.
Opt<u32> delay_slot_imm_call(ByteSpan bytes, usize offset, u32 jal_word, u32 addiu_prefix) {
    if (read_le<u32>(bytes, offset) != jal_word) return {};
    const auto arg = read_le<u32>(bytes, offset + 4);
    if (!arg || (*arg & 0xffff0000u) != addiu_prefix) return {};
    return *arg & 0xffffu;
}

struct Message {
    Str text;
    std::vector<Str> choices;
};

void append_control(Str& text, const TextControl& op) {
    // Character indices in the seven USA STATUS records.
    static constexpr auto names =
        std::to_array<StrView>({"{hero_name}", "Nina", "Garr", "Teepo", "Rei", "Momo", "Peco"});
    switch (op.code) {
    case TextCode::newline:
        text += '\n';
        break;
    case TextCode::page:
        text += '\f';
        break;
    case TextCode::insert: {
        const auto id = std::to_integer<usize>(op.operand.value());
        if (id < names.size()) text += names[id];
        break;
    }
    case TextCode::variable:
        text += "…";
        break;
    default:
        break;
    }
}

Message decode_message(ByteSpan bytes) {
    using namespace content::localization;
    const auto decoded = decode_text(TextEncoding::message, bytes);
    Message result;
    bool selecting = false;
    usize remaining = 0;
    Str current;
    for (const auto& token : decoded.tokens) {
        if (const auto* ch = std::get_if<char32_t>(&token)) {
            if (*ch == U'：')
                current += ':';
            else if (*ch == U'，')
                current += ',';
            else if (*ch < 128)
                current += static_cast<char>(*ch);
            continue;
        }
        const auto* op = std::get_if<TextControl>(&token);
        if (!op) continue;
        if (op->code == TextCode::choice) {
            result.text = std::move(current);
            current.clear();
            selecting = true;
        } else if (selecting && op->code == TextCode::box) {
            remaining = std::to_integer<usize>(op->operand.value()) & 0xfu;
        } else if (op->code == TextCode::end || op->code == TextCode::box_end) {
            if (!selecting) break;
            if (!current.empty()) result.choices.push_back(std::move(current));
            current.clear();
            if (remaining <= 1) break;
            --remaining;
        } else {
            append_control(current, *op);
        }
    }
    if (!selecting) result.text = std::move(current);
    return result;
}

FieldLine message_line(const FieldGuard& guard, u16 id) {
    FieldLine line{guard, {}};
    if (id < 0x1000u) line.message_index = id;
    if ((id & 0xf000u) == 0x2000u) line.system_message = id & 0xfffu;
    return line;
}
} // namespace

std::vector<Str> decode_field_messages(const content::retail::EmiArchive& archive,
                                       std::vector<std::vector<Str>>* choices) {
    const auto table = content::retail::parse_messages(entry(archive, usa_addresses.messages));
    std::vector<Message> decoded;
    decoded.reserve(table.messages.size());
    for (const auto& bytes : table.messages) decoded.push_back(decode_message(bytes));
    std::vector<Str> messages(table.slots.size());
    if (choices) choices->assign(table.slots.size(), {});
    for (usize i = 0; i < table.slots.size(); ++i) {
        if (!table.slots[i]) continue;
        const auto& value = decoded.at(*table.slots[i]);
        messages[i] = value.text;
        if (choices) (*choices)[i] = value.choices;
    }
    return messages;
}

std::vector<FieldLine> field_lines(ByteSpan overlay, usize script_table_offset, u16 ref) {
    // GAME + 0xbf9c tests bit 15 and indexes the second area header pointer.
    if (!(ref & 0x8000u)) return {message_line({}, ref)};
    if (ref == 0xffff || script_table_offset >= overlay.size()) return {};
    const auto address = read_le<u32>(overlay.subspan(script_table_offset), (ref & 0xfffu) * 4);
    if (!address) return {};
    const auto offset = *address - usa_addresses.modules[6];
    if (offset >= overlay.size()) return {};
    auto code = overlay.subspan(offset);
    SpawnState state;
    std::vector<FieldLine> lines;
    while (!code.empty()) {
        const auto op = std::to_integer<u8>(code.front());
        if (op == 0xff) {
            if (!state.branches.empty()) return {};
            return lines;
        }
        if (op == 0xd0) {
            if (code.size() < 4) return {};
            // GAME + 0x11ae8 stores dialogue and the post-dialogue action in separate actor fields.
            if (code[1] == byte{}) {
                lines.push_back(message_line(state.guard, load_be<u16>(code.data() + 2)));
            } else if ((ref & 0x4000u) && code[1] == byte{8} && code[2] == byte{0x80} && code[3] != byte{255}) {
                lines.push_back({state.guard, {}, {}, {}, std::to_integer<u32>(code[3])});
            } else if (!(ref & 0x4000u) && code[3] != byte{255}) {
                lines.push_back({state.guard, std::nullopt, std::to_integer<u32>(code[3])});
            }
            code = code.subspan(4);
            continue;
        }
        const usize length = condition_length(op);
        if (op < 0xf0 || code.size() < length) return {};
        try {
            state.control(code.first(length));
        } catch (const std::runtime_error&) {
            return {};
        }
        code = code.subspan(length);
    }
    return {};
}

Opt<usize> resolve_field_message(ByteSpan overlay, usize script_table_offset, u16 ref, Span<const u16> set_conditions) {
    FieldStory story;
    story.conditions.assign(set_conditions.begin(), set_conditions.end());
    for (const auto key : set_conditions)
        if (key < 256) story.chapter = key;
    const auto lines = field_lines(overlay, script_table_offset, ref);
    for (const auto& line : std::views::reverse(lines))
        if (!line.action_index && !line.scene_object && line.guard.matches(story, 1, 0)) return line.message_index;
    return {};
}

Expected<LoweredRetailScript, Str> lower_retail_script_table(StrView script_id, ByteSpan bytes) {
    try {
        const auto table = content::retail::parse_script(bytes);
        LoweredRetailScript out;
        out.script_id = Str(script_id);
        out.ir.id = out.script_id;
        out.section_count = table.sections().size();
        for (usize sec_idx = 0; sec_idx < table.sections().size(); ++sec_idx) {
            const auto& section = table.sections()[sec_idx];
            const Str actor_name = std::format("actor_{}", sec_idx);
            for (const auto& rec : section.records) {
                if (!rec) continue;
                ++out.record_count;
                i32 ticks = 0;
                for (const auto step : rec->steps) {
                    if (step.delay >= 128) {
                        if (ticks > 0) {
                            out.ir.ops.push_back({ScenarioOpKind::WaitFrames, {}, ticks, 0, {}, {}, {}});
                            ticks = 0;
                        }
                        out.ir.ops.push_back(
                            {ScenarioOpKind::FaceActor, {}, static_cast<i32>(step.target), 0, actor_name, {}, {}});
                        break;
                    }
                    ticks += step.delay;
                }
                if (ticks > 0) out.ir.ops.push_back({ScenarioOpKind::WaitFrames, {}, ticks, 0, {}, {}, {}});
                if (rec->frames.size() >= 2u && !rec->frames.front().empty() && !rec->frames.back().empty()) {
                    const auto& first_cell = rec->frames.front().front();
                    const auto& last_cell = rec->frames.back().front();
                    const Vec3 delta{static_cast<f32>(last_cell.x - first_cell.x) / 16.0f, 0.0f,
                                     static_cast<f32>(last_cell.y - first_cell.y) / 16.0f};
                    if (delta.x != 0.0f || delta.z != 0.0f) {
                        out.ir.ops.push_back({ScenarioOpKind::MoveActor, {}, 0, 0, actor_name, delta, {}});
                    }
                }
            }
        }
        out.luau_source = emit_luau_for_ir(out.ir);
        return out;
    } catch (const std::exception& err) {
        return std::unexpected(Str(err.what()));
    }
}

LoweredRetailScript lower_retail_scenario_blob(StrView script_id, ByteSpan bytes) {
    // USA SLUS_004.22 scenario helper call targets and immediate delay-slot register encodings.
    constexpr u32 kJalMessage = 0x0c054089u;
    constexpr u32 kJalWaitWindow = 0x0c0662f1u;
    constexpr u32 kJalSetFlag = 0x0c056d60u;
    constexpr u32 kJalClearFlag = 0x0c056d6au;
    constexpr u32 kJalTestFlag = 0x0c056d75u;
    constexpr u32 kJalSePlay = 0x0c0577c6u;
    constexpr u32 kJalBgmPlay = 0x0c058708u;
    constexpr u32 kJalPaletteTint = 0x0c0556beu;
    constexpr u32 kJalAreaChange = 0x0c067e8au;
    constexpr u32 kJalAdvanceChapter = 0x0c069e3eu;
    constexpr u32 kJalMoveActor = 0x0c06aee8u;
    constexpr u32 kJalSnapFacing = 0x0c06ee3au;
    constexpr u32 kAddiuA0Zero = 0x24040000u;
    constexpr u32 kAddiuA1Zero = 0x24050000u;
    constexpr u32 kAddiuA2Zero = 0x24060000u;

    LoweredRetailScript out;
    out.script_id = Str(script_id);
    out.ir.id = out.script_id;
    for (usize pos = 0; pos + 8 <= bytes.size(); pos += 4) {
        if (const auto id = delay_slot_imm_call(bytes, pos, kJalMessage, kAddiuA0Zero)) {
            out.ir.ops.push_back({ScenarioOpKind::ShowDialogue, {}, static_cast<i32>(*id), 0, {}, {}, {}});
        } else if (const auto frames = delay_slot_imm_call(bytes, pos, kJalWaitWindow, kAddiuA0Zero)) {
            out.ir.ops.push_back({ScenarioOpKind::WaitFrames, {}, static_cast<i32>(*frames), 0, {}, {}, {}});
        } else if (const auto bit = delay_slot_imm_call(bytes, pos, kJalSetFlag, kAddiuA1Zero)) {
            const Str name = std::format("flag_{:04x}", *bit);
            out.ir.ops.push_back({ScenarioOpKind::SetFlag, StrId{name}, 1, 0, name, {}, {}});
        } else if (const auto bit = delay_slot_imm_call(bytes, pos, kJalClearFlag, kAddiuA1Zero)) {
            const Str name = std::format("flag_{:04x}", *bit);
            out.ir.ops.push_back({ScenarioOpKind::SetFlag, StrId{name}, 0, 0, name, {}, {}});
        } else if (const auto bit = delay_slot_imm_call(bytes, pos, kJalTestFlag, kAddiuA1Zero)) {
            const Str name = std::format("flag_{:04x}", *bit);
            out.ir.ops.push_back({ScenarioOpKind::BranchFlag, StrId{name}, 1, out.ir.ops.size() + 2u, name, {}, {}});
        } else if (const auto se = delay_slot_imm_call(bytes, pos, kJalSePlay, kAddiuA0Zero)) {
            const Str name = std::format("se.{:03}", *se);
            out.ir.ops.push_back({ScenarioOpKind::PlaySound, StrId{name}, static_cast<i32>(*se), 0, name, {}, {}});
        } else if (const auto bgm = delay_slot_imm_call(bytes, pos, kJalBgmPlay, kAddiuA0Zero)) {
            const Str name = std::format("bgm.{:03}", *bgm);
            out.ir.ops.push_back({ScenarioOpKind::PlaySound, StrId{name}, static_cast<i32>(*bgm), 0, name, {}, {}});
        } else if (const auto delta = delay_slot_imm_call(bytes, pos, kJalPaletteTint, kAddiuA0Zero)) {
            out.ir.ops.push_back(
                {ScenarioOpKind::TintScreen, {}, static_cast<i32>(static_cast<i16>(*delta)), 0, {}, {}, {}});
        } else if (const auto area = delay_slot_imm_call(bytes, pos, kJalAreaChange, kAddiuA0Zero)) {
            out.ir.ops.push_back(
                {ScenarioOpKind::WarpArea, {}, static_cast<i32>(*area), 0, std::format("area{:03}", *area), {}, {}});
        } else if (read_le<u32>(bytes, pos) == kJalAdvanceChapter) {
            out.ir.ops.push_back({ScenarioOpKind::AdvanceChapter, {}, 1, 0, {}, {}, {}});
        } else if (const auto dir = delay_slot_imm_call(bytes, pos, kJalMoveActor, kAddiuA1Zero)) {
            out.ir.ops.push_back({ScenarioOpKind::MoveActor, {}, static_cast<i32>(*dir), 0, "actor", {}, {}});
        } else if (const auto facing = delay_slot_imm_call(bytes, pos, kJalSnapFacing, kAddiuA2Zero)) {
            out.ir.ops.push_back({ScenarioOpKind::FaceActor, {}, static_cast<i32>(*facing), 0, "actor", {}, {}});
        }
    }
    out.record_count = out.ir.ops.size();
    out.section_count = out.record_count == 0 ? 0u : 1u;
    out.luau_source = emit_luau_for_ir(out.ir);
    return out;
}
} // namespace bof3::legacy
