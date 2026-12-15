#include <bof3/scenario_content.hpp>
#include <content/retail/addresses.hpp>
#include <foundation/base/bytes.hpp>

#include "catalog.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <set>

namespace bof3::legacy {
namespace {
using content::retail::usa_addresses;
using foundation::base::read_le;

constexpr u32 base = usa_addresses.modules[7];
constexpr u32 scene_address = 0x80146874;
constexpr u32 step_address = 0x80146875;
constexpr u32 area_address = 0x80143f00;

u32 word(ByteSpan bytes, usize offset) {
    auto value = read_le<u32>(bytes, offset);
    if (!value) throw std::runtime_error("truncated scenario dispatch");
    return *value;
}

u32 offset_of(ByteSpan bytes, u32 address) {
    const auto offset = address - base;
    if (offset >= bytes.size() || offset % 4) throw std::runtime_error("invalid scenario pointer");
    return offset;
}

u32 immediate(u32 ins) {
    return static_cast<u32>(static_cast<i16>(ins & 65535u));
}

// Each dispatcher loads the selected handler from a table with lui/addu/lw.
// The last overlay uses the same tables even though it has no dialogue.
u32 table(ByteSpan bytes, u32 offset) {
    for (u32 p = offset + 8; p < offset + 80; p += 4) {
        const auto ins = word(bytes, p);
        if ((ins >> 16) != 0x8c22 || word(bytes, p - 4) != 0x00220821) continue;
        const auto hi = word(bytes, p - 8);
        if ((hi >> 16) == 0x3c01) return offset_of(bytes, (hi << 16) + immediate(ins));
    }
    throw std::runtime_error("missing scenario dispatcher");
}

struct Path {
    u32 pc;
    ScenarioTarget next;
    std::array<Opt<u32>, 32> reg{};
    std::vector<u32> messages;
    std::vector<u16> flags;
    Opt<ScenarioWarp> warp;
    Opt<u32> encounter;
    bool unresolved = false;
    bool advance_chapter = false;
};

// Only propagate known constants through the overlay. No native instructions,
// pointers, function calls or executable memory cross the import boundary.
void propagate(ByteSpan bytes, Path& path, u32 ins, Opt<u32> area) {
    const u32 op = ins >> 26;
    const u32 rs = (ins >> 21) & 31u;
    const u32 rt = (ins >> 16) & 31u;
    const u32 rd = (ins >> 11) & 31u;
    auto& regs = path.reg;
    const auto a = regs[rs];
    const auto b = regs[rt];
    Opt<u32> value;
    if (op == 0) {
        if (!rd) return;
        const u32 fn = ins & 63u;
        if (fn == 0 && b) value = *b << ((ins >> 6) & 31u);
        if (fn == 2 && b) value = *b >> ((ins >> 6) & 31u);
        if (fn == 33 && a && b) value = *a + *b;
        if (fn == 35 && a && b) value = *a - *b;
        if (fn == 37 && a && b) value = *a | *b;
        regs[rd] = value;
        return;
    }
    if (op == 40) {
        if (!a) return;
        const auto address = *a + immediate(ins);
        if (address != step_address && address != scene_address) return;
        if (!b)
            path.unresolved = true;
        else if (address == step_address)
            path.next.step = *b & 255u;
        else
            path.next.scene = *b & 255u;
        return;
    }
    if (!rt || op >= 40) return;
    if (op == 15) value = ins << 16;
    if (a) {
        const u32 sum = *a + immediate(ins);
        if (op == 9) value = sum;
        if (op == 10) value = static_cast<i32>(*a) < static_cast<i32>(immediate(ins)) ? 1u : 0u;
        if (op == 11) value = *a < immediate(ins) ? 1u : 0u;
        if (op == 12) value = *a & (ins & 65535u);
        if (op == 13) value = *a | (ins & 65535u);
        if (op == 35 && sum == 0x8014686c) value = 0x8014686c;
        if (op == 35 && sum >= base && sum - base + 4 <= bytes.size()) value = word(bytes, sum - base);
        if (op == 32 || op == 36) {
            if (sum == step_address) value = path.next.step;
            if (sum == scene_address) value = path.next.scene;
        }
        if (op == 37 && sum == area_address) value = area;
    }
    regs[rt] = value;
}

void call(Path& path, u32 addr) {
    const auto& r = path.reg;
    if (addr == 0x80150224) {
        if (r[4])
            path.messages.push_back(*r[4]);
        else
            path.unresolved = true;
    }
    if (addr == 0x8019fa28) {
        if (r[4] && r[5] && r[6] && r[7])
            path.warp = ScenarioWarp{*r[4], Vec2{static_cast<i32>(*r[5]), static_cast<i32>(*r[6])} / 65536.f, *r[7]};
        else
            path.unresolved = true;
    }
    // GAME + 0x120f8 requests a chapter change on the next field load.
    if (addr == 0x801a78f8) path.advance_chapter = true;
    if (addr == 0x801c7a54) path.encounter = r[4];
    if (addr == 0x8015b580 && r[5]) {
        if (r[4] == 0x8014686c && *r[5] < 64) path.flags.push_back(static_cast<u16>(0x0200u + *r[5]));
        if (r[4] == 0x80144f28 && *r[5] < 256) path.flags.push_back(static_cast<u16>(0x0c00u + *r[5]));
    }
    for (u32 i = 1; i < 16; ++i) path.reg[i].reset();
    path.reg[24].reset();
    path.reg[25].reset();
}

// Unresolved conditions split control flow. A path that waits in the current
// state without side effects contributes no transition. Never infer fallthrough
// to the next numbered scene.
ScenarioStep lower_step(ByteSpan bytes, u32 offset, ScenarioTarget current, Opt<u32> area = {}) {
    ScenarioStep out;
    Path start{};
    start.pc = offset;
    start.next = current;
    start.reg[0] = 0;
    std::vector<Path> paths{start};
    std::set<std::array<u32, 3>> visited;
    while (!paths.empty()) {
        auto path = std::move(paths.back());
        paths.pop_back();
        while (visited.insert({path.pc, path.next.scene, path.next.step}).second) {
            if (path.pc >= bytes.size() || path.pc % 4) {
                out.dynamic = true;
                break;
            }
            const u32 ins = word(bytes, path.pc);
            const auto op = ins >> 26;
            const auto rs = path.reg[(ins >> 21) & 31u];
            const auto rt = path.reg[(ins >> 16) & 31u];
            path.pc += 4;
            const bool indirect = op == 0 && ((ins & 63u) == 8 || (ins & 63u) == 9);
            if (!indirect && (op == 0 || op > 7)) {
                propagate(bytes, path, ins, area);
                continue;
            }
            propagate(bytes, path, word(bytes, path.pc), area);
            path.pc += 4;
            const u32 target = 0x80000000u | ((ins & 0x03ffffffu) << 2);
            if (op == 3 || (indirect && (ins & 63u) == 9)) {
                call(path, op == 3 ? target : rs.value_or(0));
            } else if (ins == 0x03e00008) {
                if (path.next == current && path.messages.empty() && !path.warp && !path.encounter &&
                    path.flags.empty())
                    break;
                if (!out.exits.empty() &&
                    (out.messages != path.messages || out.warp != path.warp || out.encounter != path.encounter ||
                     out.set_flags != path.flags || out.advance_chapter != path.advance_chapter))
                    out.dynamic = true;
                if (!std::ranges::contains(out.exits, path.next)) out.exits.push_back(path.next);
                out.dynamic |= path.unresolved;
                out.messages = std::move(path.messages);
                out.warp = path.warp;
                out.encounter = path.encounter;
                out.advance_chapter = path.advance_chapter;
                out.set_flags = std::move(path.flags);
                break;
            } else if (indirect || op == 2) {
                const auto next = indirect ? rs : Opt<u32>{target};
                if (!next || *next < base || *next - base >= bytes.size()) {
                    out.dynamic = true;
                    break;
                }
                path.pc = *next - base;
            } else {
                const auto branch = path.pc - 4 + immediate(ins) * 4;
                if (rs && rt && (op == 4 || op == 5)) {
                    if ((*rs == *rt) == (op == 4)) path.pc = branch;
                } else {
                    paths.push_back(path);
                    paths.back().pc = branch;
                }
            }
        }
    }
    return out;
}

ScenarioChapter lower(ByteSpan bytes, u32 directory, u32 index) {
    const auto root = offset_of(bytes, directory);
    const auto main = table(bytes, offset_of(bytes, word(bytes, root)));
    const auto actor = table(bytes, offset_of(bytes, word(bytes, root + 4)));
    const auto dispatch = offset_of(bytes, word(bytes, main + 8));
    // The credits overlay has an extra dispatch level indexed by byte 0x80146873.
    const auto modes = table(bytes, dispatch);
    const auto scenes =
        word(bytes, dispatch + 4) == 0x80426873 ? table(bytes, offset_of(bytes, word(bytes, modes + 4))) : modes;
    ScenarioChapter chapter;
    chapter.id = std::format("scena{:02}", index);
    for (auto pos = scenes; pos < actor; pos += 4) {
        const auto address = word(bytes, pos);
        if (address == 0) {
            bool has_more = false;
            for (auto probe = pos + 4; probe < actor; probe += 4) {
                const auto next = word(bytes, probe);
                if (next == 0) continue;
                has_more = next >= base && next - base < bytes.size();
                break;
            }
            if (has_more) {
                chapter.scenes.emplace_back();
                continue;
            }
            break;
        }
        if (address < base || address - base >= bytes.size()) break;
        const auto handler = offset_of(bytes, address);
        const auto id = static_cast<u32>(chapter.scenes.size());
        auto& scene = chapter.scenes.emplace_back();
        u32 count = 1;
        u32 bound = 1;
        for (u32 p = handler; p < handler + 256; p += 4) {
            const auto ins = word(bytes, p);
            if (ins == 0x03e00008) break;
            if ((ins >> 26) == 11 && (ins & 65535u) <= 256) bound = std::max(1u, ins & 65535u);
            if (ins == 0x00400008) {
                count = bound;
                break;
            }
        }
        for (u32 step = 0; step < count; ++step) {
            const auto& lowered = scene.steps.emplace_back(lower_step(bytes, handler, {id, step}));
            // The ending overlay uses the extra dispatch level and a frame
            // counter in place of the ordinary sequence index.
            if (modes != scenes) continue;
            for (const auto& next : lowered.exits)
                if (next.scene == id) count = std::max(count, next.step + 1);
        }
    }
    if (chapter.scenes.empty()) throw std::runtime_error("empty scenario dispatch");
    // A field entry is a scene selected by the chapter's initialization routine
    // for a concrete area. Discard effects shared by every area.
    const auto enter = offset_of(bytes, word(bytes, main + 4));
    const auto common = lower_step(bytes, enter, {0, 0}, 65535u);
    for (u32 area = 0; area < 200; ++area) {
        const auto init = lower_step(bytes, enter, {0, 0}, area);
        for (const auto& target : init.exits) {
            if (target.scene >= chapter.scenes.size() || std::ranges::contains(common.exits, target)) continue;
            const auto& scene = chapter.scenes[target.scene];
            if (target.step >= scene.steps.size() || scene.steps[target.step].dynamic ||
                scene.steps[target.step].exits.size() != 1)
                continue;
            chapter.entries.emplace_back(area, target);
        }
    }
    // Warp landings are independent, explicit playback checkpoints. Only add
    // targets whose scene has a resolved continuation in the new area.
    for (const auto& scene : chapter.scenes) {
        for (const auto& step : scene.steps) {
            if (!step.warp || step.dynamic || step.exits.size() != 1 || step.warp->area >= 200) continue;
            const auto target = step.exits.front();
            if (target.scene >= chapter.scenes.size()) continue;
            const auto& next = chapter.scenes[target.scene].steps;
            if (target.step >= next.size() || next[target.step].dynamic || next[target.step].exits.size() != 1)
                continue;
            const auto checkpoint = std::pair{step.warp->area, target};
            if (!std::ranges::contains(chapter.entries, checkpoint)) chapter.entries.push_back(checkpoint);
        }
    }
    // GAME + 0x12078 calls directory[1] with the interacting actor. Its byte
    // at +122 indexes this secondary table independently of scene dispatch.
    for (u32 p = actor; p + 4 <= bytes.size(); p += 4) {
        const auto address = word(bytes, p);
        if (address < base || address - base >= bytes.size() || address % 4) break;
        chapter.interactions.push_back(lower_step(bytes, address - base, {0, 0}));
    }
    // SCENA00 + 0x43a0 loads a step from a byte table indexed by room.
    // These are conditional edges and cannot be selected as menu checkpoints.
    if (index == 0) {
        const auto room_steps = offset_of(bytes, (word(bytes, 0x43a8) << 16) + immediate(word(bytes, 0x43b0)));
        auto& steps = chapter.scenes.at(6).steps;
        for (u32 room = 0; room < 5; ++room) {
            const auto target = read_le<u8>(bytes, room_steps + room);
            if (!target || *target >= steps.size()) throw std::runtime_error("invalid mine room dispatch");
            steps.front().exits.push_back({6, *target});
        }
    }
    return chapter;
}
// Field actors run scripts concurrently with the scenario overlay. GAME's E3
// handler (+0x14244) reads the following local message slot. The A1/A2 and
// A8/A9 barriers synchronize the tracks through 0x80146864 and 0x80146866.
// Keep the verified instruction positions in each track, never scan operands
// for byte patterns or assume the message slots are consecutive.
void opening_tracks(const DiscCueReader& disc, ScenarioCampaign& campaign) {
    const auto exe = disc.read_file("slus_004.22");
    if (!exe) throw std::runtime_error(exe.error());
    const auto tracks = [&](u32 chapter, u32 area, u32 scene, std::initializer_list<std::array<u32, 3>> calls,
                            u32 header_slot = 16) {
        const auto archive = read_archive(disc, std::format("bin/world00/area{:03}.emi", area));
        const auto overlay = entry(archive, usa_addresses.modules[6]);
        const auto local = [&](u32 address) {
            const auto offset = address - usa_addresses.modules[6];
            if (offset >= overlay.size()) throw std::runtime_error("invalid actor script address");
            return offset;
        };
        const auto header = local(word(*exe, 0xe9974 + area * 4));
        const auto table_offset = local(word(overlay, header + header_slot));
        for (const auto& [step, script, pc] : calls) {
            const auto code = local(word(overlay, table_offset + script * 4));
            const auto command = read_le<u16>(overlay, code + pc);
            if (!command || (*command & 255u) != 0xe3) throw std::runtime_error("missing opening actor message");
            campaign.chapters.at(chapter).scenes.at(scene).steps.at(step).messages.push_back(*command >> 8);
        }
    };
    const auto mixed_tracks = [&](u32 chapter, u32 area, u32 scene, std::initializer_list<std::array<u32, 4>> calls) {
        const auto archive = read_archive(disc, std::format("bin/world00/area{:03}.emi", area));
        const auto overlay = entry(archive, usa_addresses.modules[6]);
        const auto local = [&](u32 address) {
            const auto offset = address - usa_addresses.modules[6];
            if (offset >= overlay.size()) throw std::runtime_error("invalid actor script address");
            return offset;
        };
        const auto header = local(word(*exe, 0xe9974 + area * 4));
        for (const auto& [step, slot, script, pc] : calls) {
            const auto table_offset = local(word(overlay, header + slot));
            const auto code = local(word(overlay, table_offset + script * 4));
            const auto command = read_le<u16>(overlay, code + pc);
            if (!command || (*command & 255u) != 0xe3) throw std::runtime_error("missing opening actor message");
            campaign.chapters.at(chapter).scenes.at(scene).steps.at(step).messages.push_back(*command >> 8);
        }
    };
    tracks(0, 4, 2, {{2, 4, 2}, {2, 4, 8}, {6, 10, 7}, {6, 9, 28}, {6, 10, 23}, {6, 9, 71}});
    tracks(0, 24, 5, {{3, 3, 6}, {3, 2, 20}, {3, 3, 42}, {3, 2, 37}, {3, 2, 60}, {13, 15, 40}, {15, 16, 43}});
    tracks(0, 24, 8, {{0, 17, 10}, {0, 17, 15}, {0, 17, 36}});
    tracks(0, 24, 6, {{11, 18, 3}, {11, 18, 8}, {21, 20, 9}, {21, 20, 16}, {31, 22, 9}});
    tracks(0, 2, 7, {{1, 8, 3}, {1, 8, 9}, {7, 7, 20}});

    // WoodsArrival uses script 9 at barriers 4 and 28, interrupting
    // Rei's longer track. The cabin then alternates speakers on A1/A2.
    tracks(1, 9, 1,
           {{0, 0, 5},
            {2, 2, 32},
            {2, 9, 2},
            {2, 7, 9},
            {2, 7, 36},
            {2, 7, 61},
            {2, 7, 83},
            {2, 7, 97},
            {2, 7, 119},
            {2, 7, 131},
            {2, 7, 155},
            {2, 9, 8},
            {2, 7, 186}});
    tracks(1, 10, 2, {{0, 0, 10}, {0, 0, 18}, {1, 1, 9},  {1, 1, 18}, {1, 1, 29}, {1, 1, 38}, {1, 1, 42},
                      {1, 1, 48}, {1, 1, 50}, {2, 4, 12}, {2, 3, 16}, {2, 4, 22}, {2, 3, 25}, {2, 3, 47},
                      {2, 4, 71}, {3, 6, 20}, {3, 6, 27}, {3, 6, 34}, {9, 8, 47}, {9, 8, 78}, {10, 9, 6}});
    // McNeil arrival (Scene 11 steps 1..4) and departure (steps 15..17) run
    // across AREA007 NPC scripts; Farm arrival (step 19) runs on AREA014 party scripts.
    tracks(1, 7, 11,
           {{1, 0, 36},
            {1, 2, 4},
            {1, 1, 20},
            {1, 0, 101},
            {1, 1, 41},
            {1, 2, 8},
            {1, 1, 61},
            {1, 0, 149},
            {1, 1, 94},
            {16, 1, 121},
            {16, 1, 130},
            {16, 3, 2}});
    tracks(1, 14, 11,
           {{19, 1, 10},
            {19, 3, 29},
            {19, 2, 33},
            {19, 2, 43},
            {19, 3, 44},
            {19, 1, 46},
            {19, 3, 83},
            {19, 2, 62},
            {19, 3, 108}},
           20);
    // Yraall Road intro (Scene 3 steps 0..4) and Bunyan ambush (steps 10..22).
    mixed_tracks(1, 19, 3,
                 {{1, 20, 4, 28},
                  {1, 20, 3, 31},
                  {1, 20, 3, 46},
                  {11, 20, 5, 2},
                  {11, 20, 5, 7},
                  {11, 20, 5, 18},
                  {11, 20, 7, 24},
                  {11, 20, 6, 33},
                  {11, 20, 7, 44},
                  {11, 20, 5, 135},
                  {11, 20, 7, 66},
                  {11, 16, 0, 24},
                  {11, 16, 0, 43},
                  {11, 16, 0, 59},
                  {11, 20, 7, 96},
                  {11, 20, 7, 118},
                  {11, 20, 6, 114},
                  {11, 20, 7, 137}});
    // Bunyan's Cabin lockpick indoor entry (Scene 5 step 11).
    mixed_tracks(
        1, 8, 5,
        {{11, 16, 3, 27}, {11, 20, 10, 12}, {11, 16, 4, 20}, {11, 16, 3, 92}, {11, 16, 3, 125}, {11, 20, 10, 124}});
    // Bunyan's Cabin raid: food found (step 2), outdoor confrontation (step 11),
    // firewood briefing (step 16), retry (step 21), and completion (step 25).
    mixed_tracks(1, 8, 6, {{2, 16, 8, 34},    {2, 16, 8, 170},  {2, 20, 13, 47},  {2, 16, 8, 61},   {2, 16, 8, 90},
                           {2, 16, 8, 221},   {2, 20, 13, 134}, {2, 20, 13, 152}, {2, 16, 9, 126},  {11, 20, 16, 42},
                           {11, 16, 1, 96},   {11, 16, 1, 117}, {11, 20, 17, 19}, {11, 20, 17, 21}, {11, 16, 1, 131},
                           {11, 16, 1, 141},  {11, 16, 1, 161}, {11, 20, 17, 64}, {11, 16, 1, 179}, {11, 20, 17, 81},
                           {11, 20, 17, 130}, {16, 16, 1, 210}, {16, 16, 11, 3},  {16, 20, 20, 18}, {16, 20, 19, 25},
                           {16, 16, 11, 14},  {21, 20, 22, 17}, {25, 16, 11, 39}, {25, 20, 23, 27}, {25, 16, 11, 62},
                           {25, 20, 24, 31},  {25, 20, 24, 39}});
    // Mt. Glaus (Scene 8): sunset (step 1), cabin reunion (step 14), Nue ambush (step 55).
    mixed_tracks(1, 23, 8,
                 {{1, 20, 27, 27},
                  {1, 20, 28, 39},
                  {1, 20, 28, 42},
                  {14, 20, 12, 13},
                  {14, 20, 13, 32},
                  {14, 20, 13, 53},
                  {14, 20, 12, 53},
                  {55, 16, 1, 31},
                  {55, 16, 1, 54},
                  {55, 16, 1, 64},
                  {55, 20, 25, 52},
                  {55, 16, 1, 88}});
    // Nue Cave (Scene 9): waterfall theory (step 8) and Nue confrontation (step 31).
    mixed_tracks(1, 22, 9, {{8, 20, 0, 116}, {8, 20, 0, 125}, {31, 16, 13, 80}, {31, 16, 13, 82}});
    // Cedar Woods House morning (Scene 12 step 1).
    mixed_tracks(1, 5, 12,
                 {{1, 20, 10, 14},
                  {1, 20, 13, 10},
                  {1, 20, 13, 35},
                  {1, 20, 12, 37},
                  {1, 20, 10, 35},
                  {1, 20, 12, 60},
                  {1, 20, 13, 82},
                  {1, 20, 12, 108},
                  {1, 20, 13, 103},
                  {1, 20, 12, 143}});
    // McNeil Village post-Nue arrival (Scene 13 step 1).
    mixed_tracks(1, 0, 13,
                 {{1, 20, 9, 58},
                  {1, 20, 8, 27},
                  {1, 20, 9, 84},
                  {1, 20, 8, 104},
                  {1, 20, 9, 219},
                  {1, 20, 9, 229},
                  {1, 20, 8, 131},
                  {1, 20, 8, 136},
                  {1, 20, 8, 154},
                  {1, 16, 3, 23},
                  {1, 20, 8, 166}});
    // Farm Loki heist briefing and nightfall departure to McNeil Manor (Scene 14 steps 4 and 8).
    mixed_tracks(1, 13, 14,
                 {{4, 20, 9, 10},
                  {4, 20, 9, 32},
                  {4, 16, 1, 6},
                  {4, 20, 10, 18},
                  {4, 20, 9, 44},
                  {4, 20, 9, 51},
                  {8, 20, 9, 116},
                  {8, 20, 9, 149},
                  {8, 20, 9, 166}});
}
} // namespace

void load_campaign(const DiscCueReader& disc, ScenarioCampaign& campaign) {
    const auto archive = read_archive(disc, "bin/etc/game.emi");
    const auto game = entry(archive, usa_addresses.game);
    // GAME + 0x12028 takes the chapter-indexed overlay directory from 0x801c8454.
    constexpr u32 directory = 0x801c8454 - usa_addresses.game;
    ScenarioCampaign out;
    // GAME + 0x32254 indexes the four-byte battle records up to the archive directory.
    for (u32 p = 0x37f8c; p < 0x3806c; p += 4) {
        const auto row = word(game, p);
        out.encounters.push_back({row & 255u, (row >> 8) & 255u, (row >> 16) & 255u, row >> 24});
    }
    for (u32 i = 0; i < 20; ++i) {
        const auto scenario = read_archive(disc, std::format("bin/scenario/scena{:02}.emi", i));
        out.chapters.push_back(lower(entry(scenario, base), word(game, directory + i * 4), i));
    }
    opening_tracks(disc, out);
    for (auto& chapter : out.chapters) {
        for (const auto& scene : chapter.scenes) {
            for (const auto& step : scene.steps) {
                if (step.dynamic || step.exits.size() != 1) continue;
                chapter.message_count += static_cast<u32>(step.messages.size());
                chapter.warp_count += step.warp ? 1u : 0u;
                chapter.encounter_count += step.encounter ? 1u : 0u;
                chapter.transition_count++;
            }
        }
    }
    campaign = std::move(out);
}
} // namespace bof3::legacy
