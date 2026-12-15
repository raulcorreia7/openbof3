#include <bof3/legacy/script_lowerer.hpp>
#include <content/retail/addresses.hpp>
#include <content/retail/messages.hpp>
#include <content/retail/script.hpp>
#include <foundation/base/bytes.hpp>

#include "catalog.hpp"
#include "field_conditions.hpp"

#include <algorithm>
#include <array>
#include <sstream>
#include <variant>

namespace bof3::legacy {
namespace {
using content::localization::TextCode;
using content::localization::TextControl;
using content::retail::usa_addresses;
using foundation::base::load_be;
using foundation::base::read_le;

Str emit_luau_for_ir(const ScenarioScript& ir) {
    std::ostringstream oss;
    oss << "--!strict\nlocal M = {}\nM.id = \"";
    for (const char c : ir.id) {
        const bool safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        oss << (safe ? c : '_');
    }
    oss << "\"\nfunction M.run(ctx: any)\n";
    for (const auto& op : ir.ops) {
        if (op.kind == ScenarioOpKind::WaitFrames) oss << "    ctx.wait_frames(" << op.arg_i32 << ")\n";
        if (op.kind == ScenarioOpKind::ShowDialogue) oss << "    ctx.show_message(" << op.arg_i32 << ")\n";
    }
    oss << "end\nreturn M\n";
    return oss.str();
}

// The USA executable reads a 16-bit offset from 0x80010000 + 2 * a0 at 0x80150224.
// Resolve only calls that assign an immediate message slot in the branch delay slot.
Opt<u32> local_message_call(ByteSpan bytes, usize offset) {
    constexpr u32 jal_message = 0x0c054089;
    constexpr u32 addiu_a0_zero = 0x24040000;
    if (read_le<u32>(bytes, offset) != jal_message) return {};
    const auto arg = read_le<u32>(bytes, offset + 4);
    if (!arg || (*arg & 0xffff0000u) != addiu_a0_zero) return {};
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
        for (const auto& section : table.sections()) {
            for (const auto& rec : section.records) {
                if (!rec) continue;
                ++out.record_count;
                i32 ticks = 0;
                for (const auto step : rec->steps) {
                    if (step.delay >= 128) break;
                    ticks += step.delay;
                }
                if (ticks > 0) out.ir.ops.push_back({ScenarioOpKind::WaitFrames, {}, ticks, 0, {}, {}, {}});
            }
        }
        out.luau_source = emit_luau_for_ir(out.ir);
        return out;
    } catch (const std::exception& err) {
        return std::unexpected(Str(err.what()));
    }
}

LoweredRetailScript lower_retail_scenario_blob(StrView script_id, ByteSpan bytes) {
    LoweredRetailScript out;
    out.script_id = Str(script_id);
    out.ir.id = out.script_id;
    for (usize pos = 0; pos + 8 <= bytes.size(); pos += 4) {
        const auto id = local_message_call(bytes, pos);
        if (id) out.ir.ops.push_back({ScenarioOpKind::ShowDialogue, {}, static_cast<i32>(*id), 0, {}, {}, {}});
    }
    out.record_count = out.ir.ops.size();
    out.section_count = out.record_count == 0 ? 0u : 1u;
    out.luau_source = emit_luau_for_ir(out.ir);
    return out;
}
} // namespace bof3::legacy
