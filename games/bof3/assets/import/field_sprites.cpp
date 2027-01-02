#include <bof3/assets/formats/addresses.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/strings.hpp>

#include "field_actors_internal.hpp"
#include "sprite_raster.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace bof3::assets::import {
namespace {

using namespace bof3::assets::formats;
using sim::RenderImage;
using sprites::FrameBounds;
using sprites::kSpriteLoopDelayBit;

constexpr usize kDirections = 8u;
constexpr usize kFieldRecords = 2u * kDirections;
constexpr u32 kAreaUploadAddr = 0x0e001000u;
constexpr u32 kAreaPaletteAddr = 0x80035800u;
constexpr u16 kAreaMinTexPage = 7u;
constexpr u32 kAreaTexPageWords = 64u;
constexpr u32 kAreaPaletteBase = 4096u;
constexpr u32 kAreaTextureFileType = 3u;
constexpr i32 kMaxLayeredWidth = 1024;
constexpr i32 kMaxLayeredHeight = 512;

void AccumulateLayerBounds(const SpriteAnimation& clip, SpriteLayer layer, BattleClip& result, FrameBounds& bounds) {
    const bool first = result.steps.empty();
    if (clip.steps.empty() || (!first && clip.steps.size() != result.steps.size())) {
        throw std::runtime_error("incompatible boss animation");
    }
    u32 tick = 0;
    for (usize i = 0; i < clip.steps.size(); ++i) {
        const auto step = clip.steps[i];
        tick += step.delay;
        if (step.delay >= kSpriteLoopDelayBit || (!first && tick != result.steps[i].end_tick)) {
            throw std::runtime_error("invalid boss animation timing");
        }
        if (first) result.steps.push_back({tick, static_cast<u32>(i)});
        const auto& cells = clip.frames.at(step.target);
        if (cells.empty()) throw std::runtime_error("missing boss layer");
        sprites::Extend(bounds, cells, layer.x, layer.y);
    }
}

// GuardianWings from the sibling enhanced field renderer. The original sprite
// ends at the retail screen edge. Only coordinates are stored here. Every
// contour samples this actor's own texture page and palette.
using sprites::RasterRegion;
struct WingJoint {
    u8 u, v, size;
};
struct WingContour {
    Span<const RasterRegion> cells;
    WingJoint parent;
    Opt<WingJoint> unless_present;
};

// Inclusive runs are ordered from the attachment joint toward the tip.
// Bend moves the highlight sideways, depth selects a row from the donor.
struct OutlineRow {
    i32 left;
    i32 right;
    i32 bend;
    i32 depth;
};

struct OutlineOrigin {
    i32 x;
    i32 y;
    i32 u;
    i32 v;
};

// A rib narrows to a single highlight between two ink edges. Use the
// existing dark outline texel from this actor's page on both sides.
template <usize Covered = 0, bool LeftEdge = true, usize Rows>
consteval auto Outline(OutlineOrigin origin, const OutlineRow (&bounds)[Rows]) {
    static_assert(Covered < Rows);
    constexpr i32 kInkU = 120;
    constexpr usize kRuns = LeftEdge ? 3u : 2u;
    std::array<RasterRegion, (Rows - Covered) * kRuns> result{};
    for (usize i = Covered; i < Rows; ++i) {
        const auto [left, right, bend, depth] = bounds[i];
        const i32 y = origin.y - static_cast<i32>(i - Covered);
        const auto base = (i - Covered) * kRuns;
        if constexpr (LeftEdge) result[base] = {origin.x + left - 1, y, kInkU, 0, 1, 1};
        result[base + kRuns - 2u] = {origin.x + left, y, origin.u + left - bend, origin.v + depth, right - left + 1, 1};
        result[base + kRuns - 1u] = {origin.x + right + 1, y, kInkU, 0, 1, 1};
    }
    return result;
}

constexpr std::span<const WingContour> GuardianWings() noexcept {
    // Each run samples the actor's current page and CLUT. The two ribs move
    // independently and the raised stance already includes the outer strip.
    static constexpr RasterRegion kSpur[] = {
        {-6, 8, 0, 24, 8, 32},  {-7, 29, 0, 43, 1, 12}, {-8, 31, 0, 43, 1, 10},
        {-9, 33, 0, 44, 1, 9},  {-10, 35, 0, 45, 1, 7}, {-11, 37, 0, 45, 1, 6},
        {-12, 39, 0, 46, 1, 5}, {-13, 41, 0, 46, 1, 3}, {-14, 43, 0, 53, 1, 2},
    };
    // Open, raised and bent wings expose the same curled tip at different joints.
    static constexpr OutlineRow kTipRows[] = {
        {-25, 15, 0, 1}, {-24, 15, 0, 2},  {-22, 15, 0, 3},  {-20, 15, 0, 4},  {-18, 15, 0, 5},
        {-15, 15, 0, 6}, {-13, 15, 0, 7},  {-10, 15, 0, 8},  {-7, 15, 0, 9},   {-5, 15, 0, 10},
        {-2, 15, 0, 11}, {1, 15, 0, 12},   {3, 15, 1, 13},   {5, 15, 2, 14},   {6, 15, 3, 15},
        {7, 16, 4, 16},  {8, 16, 5, 17},   {9, 17, 6, 18},   {10, 17, 7, 19},  {12, 18, 8, 20},
        {13, 18, 9, 21}, {14, 19, 10, 22}, {16, 19, 11, 23}, {18, 20, 12, 23}, {20, 20, 13, 23},
    };
    // Let the tapered membrane continue under transparent holes in the vein strip.
    static constexpr RasterRegion kVeins[] = {{-23, 0, 216, 0, 27, 6}};
    static constexpr auto kCrest = Outline({0, 5, 46, 0}, kTipRows);
    static constexpr auto kRaised = Outline<4>({-6, -1, 46, 0}, kTipRows);
    static constexpr auto kBent = Outline<2>({5, -1, 46, 0}, kTipRows);
    static constexpr OutlineRow kRimRows[] = {
        {16, 24, 0, 0},  {16, 24, 0, 1},  {16, 23, 0, 2},  {16, 23, 0, 3},  {16, 22, 0, 4},  {16, 22, 0, 5},
        {16, 21, 0, 6},  {16, 21, 0, 7},  {16, 20, 0, 8},  {16, 20, 0, 9},  {16, 19, 0, 10}, {16, 19, 0, 11},
        {16, 18, 0, 12}, {16, 18, 0, 13}, {16, 17, 0, 11}, {16, 16, 0, 10},
    };
    static constexpr auto kRim = Outline<0, false>({0, 6, 137, 120}, kRimRows);
    // The tattered edge follows the spar. Only the raised and bent stances
    // open a gap between the fringe and the inner membrane.
    static constexpr RasterRegion kWeb[] = {
        {2, -1, 64, 1, 8, 1},  {3, -2, 64, 2, 8, 1}, {4, -3, 64, 3, 8, 1}, {6, -4, 64, 4, 6, 1}, {8, -5, 64, 5, 4, 1},
        {10, -6, 64, 6, 2, 1}, {-1, 0, 66, 2, 6, 1}, {-1, 1, 64, 0, 1, 9}, {0, 10, 64, 0, 1, 3}, {1, 13, 64, 0, 1, 1},
    };
    static constexpr RasterRegion kFringe[] = {
        {-2, -41, 2, 22, 3, 1},   {-5, -40, 1, 23, 6, 1},   {-8, -39, 1, 22, 9, 1},  {-10, -38, 1, 14, 11, 1},
        {-12, -37, 1, 15, 13, 1}, {-13, -36, 1, 16, 14, 1}, {-14, -35, 1, 16, 1, 1}, {-9, -35, 6, 17, 10, 1},
        {-8, -34, 7, 18, 9, 1},   {-7, -33, 7, 19, 8, 1},   {-5, -32, 8, 20, 6, 1},  {-4, -31, 6, 21, 5, 1},
        {-3, -30, 4, 22, 5, 1},   {-2, -29, 1, 23, 4, 1},   {0, -28, 64, 0, 2, 1},   {2, -27, 64, 1, 1, 1},
    };
    // The far wing has its own moving hinge and a darker membrane.
    static constexpr OutlineRow kSpineRows[] = {
        {1, 41, -1, 0},  {2, 41, -1, 1},  {3, 40, 0, 2},   {4, 40, 0, 3},   {6, 39, 1, 4},
        {8, 39, 2, 5},   {10, 38, 3, 6},  {13, 38, 3, 7},  {15, 37, 3, 6},  {17, 37, 4, 5},
        {19, 36, 4, 4},  {21, 36, 4, 3},  {23, 35, 5, 2},  {24, 35, 5, 1},  {25, 34, 5, 0},
        {26, 34, 6, 1},  {27, 34, 6, 2},  {28, 34, 7, 3},  {29, 34, 8, 4},  {30, 34, 9, 5},
        {31, 34, 10, 6}, {32, 34, 11, 7}, {33, 35, 12, 7}, {34, 35, 13, 7}, {35, 35, 14, 7},
    };
    static constexpr auto kSpine = Outline({0, -1, 4, 80}, kSpineRows);
    static constexpr RasterRegion kShoulder[] = {{30, 0, 74, 83, 12, 2}};
    static constexpr RasterRegion kRaisedShoulder[] = {{35, 0, 74, 83, 12, 2}};
    static constexpr auto kRaisedSpine = Outline({5, -1, 4, 80}, kSpineRows);
    static constexpr WingJoint kFoldJoint{40, 0, 10};
    static constexpr WingJoint kWebJoint{104, 152, 0};
    static constexpr WingJoint kSpar{160, 0, 7};
    static constexpr WingJoint kWingBase{0, 0, 0};
    static constexpr WingJoint kOpenJoint{64, 16, 1};
    static constexpr WingJoint kRaisedJoint{192, 16, 0};
    static constexpr WingJoint kBackJoint{168, 64, 11};
    static constexpr WingJoint kRaisedBack{0, 80, 3};
    static constexpr WingContour kWings[] = {
        {kSpur, kSpar, {}},
        {kFringe, kSpar, {}},
        {kCrest, kOpenJoint, {}},
        {kRim, kOpenJoint, {}},
        {kVeins, kOpenJoint, {}},
        {kRaised, kRaisedJoint, {}},
        {kBent, kFoldJoint, kWingBase},
        {kWeb, kWebJoint, {}},
        {kSpine, kBackJoint, kRaisedBack},
        {kShoulder, kBackJoint, kRaisedBack},
        {kRaisedSpine, kRaisedBack, {}},
        {kRaisedShoulder, kRaisedBack, {}},
    };
    return kWings;
}

void VisitWings(Span<const SpriteCell> cells, const auto& emit) {
    const auto find = [cells](WingJoint joint) {
        return std::ranges::find_if(
            cells, [joint](SpriteCell c) { return c.u == joint.u && c.v == joint.v && c.size_flags == joint.size; });
    };
    const auto contours = GuardianWings();
    if (find(contours.front().parent) == cells.end()) return;
    for (const auto& contour : contours) {
        const auto anchor = find(contour.parent);
        if (anchor == cells.end() || (contour.unless_present && find(*contour.unless_present) != cells.end())) continue;
        for (auto part : contour.cells) {
            part.x += anchor->x;
            part.y += anchor->y;
            emit(part);
        }
    }
}

BattleClip AnimateGuardian(const SpriteAnimation& clip, const auto& sample, FrameBounds& bounds) {
    BattleClip result;
    const auto frames = sprites::ResolveFrames(clip, result, bounds);
    for (auto index : frames) {
        VisitWings(clip.frames[index], [&](const RasterRegion& r) {
            bounds.left = std::min(bounds.left, r.x);
            bounds.top = std::min(bounds.top, r.y);
            bounds.right = std::max(bounds.right, r.x + r.w);
            bounds.bottom = std::max(bounds.bottom, r.y + r.h);
        });
    }
    for (auto index : frames) {
        const auto& cells = clip.frames[index];
        auto image = sprites::Canvas(bounds);
        // Draw the extensions behind the original pose so overlapping rows
        // retain their authored colors and enter the shadow pass only once.
        VisitWings(cells, [&](const RasterRegion& r) { sprites::PaintRegion(image, sample, bounds, r, false); });
        for (auto cell : cells) sprites::PaintCell(image, sample, bounds, cell, false);
        result.frames.push_back(std::move(image));
    }
    return result;
}

FieldSpriteClip DecodeFieldClip(StrView path, u32 id, usize slot, const SpriteAnimation& clip, bool mirror,
                                const auto& sample, bool guardian = false) {
    FrameBounds bounds;
    auto animation = guardian ? AnimateGuardian(clip, sample, bounds) : sprites::Animate(clip, mirror, sample, &bounds);
    if (!animation.Sample(0u)) throw std::runtime_error("empty field sprite animation");
    // A clip has one immutable RGBA strip. Its frame views and projected textures share the bytes.
    auto pixels = std::make_shared<std::vector<byte>>();
    pixels->reserve(animation.frames.size() * animation.frames.front().rgba.size());
    for (auto& frame : animation.frames) {
        const auto rgba = std::move(frame.rgba);
        const usize offset = pixels->size();
        pixels->insert(pixels->end(), rgba.begin(), rgba.end());
        frame.view = ::core::ByteSpan{*pixels}.subspan(offset);
    }
    const u64 revision = ::core::Fnv1a64(::core::ByteSpan{*pixels});
    return {id, slot, Str{path}, -bounds.left, -bounds.top, revision, std::move(pixels), std::move(animation)};
}

FieldSpriteClip DecodePartyClip(StrView path, u32 id, const SpriteSection& section, usize slot) {
    // Garr's walk directory stops after the front pose. Mirror the matching opposite side.
    const bool reverse = slot >= section.records.size();
    const usize record = reverse ? kFieldRecords - (slot - kDirections) : slot;
    return sprites::FromSheet(section, record, reverse, [&](const auto& clip, bool mirror, const auto& sample) {
        return DecodeFieldClip(path, id, slot, clip, mirror, sample);
    });
}

const FieldSpriteClip* CachedClip(auto& cache, auto key, const auto& decode) {
    if (const auto* cached = cache.find(key)) return *cached ? &**cached : nullptr;
    try {
        auto sprite = decode();
        const usize bytes = sprite.pixels->size();
        if (cache.Put(key, std::move(sprite), bytes)) return &cache.find(key)->value();
    } catch (const std::exception&) {
        // Script-only slots can reference a missing frame or another resident texture.
        cache.Put(key, std::nullopt);
    }
    return nullptr;
}

usize RouteOffset(::core::ByteSpan module, ::core::ByteSpan header, usize table, u32 index) {
    const auto directory = actors::OffsetOf(header, table);
    if (!directory) return {};
    return actors::OffsetOf(actors::Region(module, directory + index * sizeof(u32), sizeof(u32)), 0u);
}

} // namespace

Opt<ScrollRamp> CameraScrollRamp(::core::ByteSpan emi, ::core::ByteSpan executable, u16 area, u8 index) {
    // Area_ScrollStartRoute uses a separate directory. Only consume a ramp up to its first event wait.
    constexpr usize kCameraTable = 0x1cu;
    constexpr u8 kMoveMode = 0xe8u;
    constexpr u8 kRamp = 0xf3u;
    constexpr u8 kWait = 0xa1u;
    constexpr usize kRampOffset = 2u;
    constexpr usize kHeightOffset = 5u;
    constexpr usize kWaitOffset = 7u;
    if (area >= field::kAreaCount) return {};
    try {
        const auto module = formats::SliceEmiEntry(emi, actors::kOverlayBase);
        if (!module) return {};
        const auto header = actors::Region(*module, actors::HeaderOffset(executable, area), actors::kFieldHeaderBytes);
        const auto offset = RouteOffset(*module, header, kCameraTable, index);
        if (!offset) return {};
        const auto script = actors::Region(*module, offset, kWaitOffset + 2u);
        if (script.front() != byte{kMoveMode} || script[kRampOffset] != byte{kRamp} ||
            script[kWaitOffset] != byte{kWait})
            return {};
        return ScrollRamp{
            std::to_integer<u8>(script[1]),
            std::to_integer<u8>(script[kRampOffset + 1u]),
            std::to_integer<u8>(script[kRampOffset + 2u]),
            static_cast<i16>(actors::Big(script, kHeightOffset)),
        };
    } catch (const std::exception&) {
        return {};
    }
}

::core::ByteSpan SoloPartyRoute(::core::ByteSpan emi, ::core::ByteSpan executable, u16 area, u8 scene, u32 leader) {
    // Scene_SetupParty looks up the cast first, then indexes the party routes separately from NPC scripts.
    constexpr usize kCastTable = 0x14u;
    constexpr usize kRouteTable = 0x18u;
    constexpr u8 kSolo = 1u;
    if (area >= field::kAreaCount) return {};
    try {
        const auto module = formats::SliceEmiEntry(emi, actors::kOverlayBase);
        if (!module) return {};
        const auto header = actors::Region(*module, actors::HeaderOffset(executable, area), actors::kFieldHeaderBytes);
        const auto offset = RouteOffset(*module, header, kCastTable, scene);
        if (!offset) return {};
        const auto cast = actors::Region(*module, offset, 3u);
        if (actors::Octet(cast, 0u) != kSolo || actors::Octet(cast, 1u) != leader) return {};
        const auto route = RouteOffset(*module, header, kRouteTable, actors::Octet(cast, 2u));
        if (!route || route >= module->size()) return {};
        return module->subspan(route);
    } catch (const std::exception&) {
        return {};
    }
}

struct FieldPartySprites::Member {
    Str source;
    SpriteSection section;
    mutable Opt<::core::BoundedLRUCache<u32, Opt<FieldSpriteClip>>> clips{};
};

StrView FieldPartySprites::BattleArchive(u32 id) noexcept {
    // Prefer the same sections as the full party importer when several groups contain a member.
    constexpr std::array<StrView, 5> kGroups{
        "BIN/BPLCHAR/BPLD012.EMI", "BIN/BPLCHAR/BPLD034.EMI", "BIN/BPLCHAR/BPLD567.EMI",
        "BIN/BPLCHAR/BPLD278.EMI", "BIN/BPLCHAR/BPLD349.EMI",
    };
    constexpr std::array<usize, 10> kByCharacter{0, 0, 0, 1, 1, 2, 2, 3, 3, 4};
    return id < kByCharacter.size() ? kGroups[kByCharacter[id]] : StrView{};
}

bool FieldPartySprites::AttachBattleReady(u32 id, ::core::ByteSpan bytes) {
    const auto path = BattleArchive(id);
    if (path.empty()) return false;
    try {
        const auto entry = SliceEmiEntry(bytes, kUsaAddresses.sprite_magic, 1u);
        if (!entry) return false;
        const auto packed = ParsePackedSprite(*entry);
        const auto sections = packed.Sprite().Sections();
        const auto digit = static_cast<char>('0' + id);
        constexpr StrView kPrefix = "BIN/BPLCHAR/BPLD";
        const auto index = path.substr(kPrefix.size(), sprites::kPartyGroupSize).find(digit);
        if (sections.size() != sprites::kPartyGroupSize || index >= sections.size()) return false;
        const auto record = sprites::ReadyRecord(digit);
        if (record >= sections[index].records.size()) return false;
        auto clip = DecodePartyClip(path, id, sections[index], record);
        if (m_ready.size() <= id) m_ready.resize(id + 1u);
        m_ready[id] = std::make_shared<FieldSpriteClip>(std::move(clip));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool FieldPartySprites::Attach(StrView path, ::core::ByteSpan bytes) {
    constexpr StrView kIds = "0123456789A";
    constexpr StrView kPrefix = "BIN/PLCHAR/PL";
    constexpr StrView kSuffix = ".EMI";
    const auto name = ::core::ToUpperAscii(path);
    if (!name.starts_with(kPrefix) || !name.ends_with(kSuffix) ||
        name.size() != kPrefix.size() + sprites::kPartyGroupSize + kSuffix.size())
        return false;
    try {
        const auto entry = SliceEmiEntry(bytes, kUsaAddresses.sprite_magic, 1u);
        if (!entry) return false;
        const auto packed = ParsePackedSprite(*entry);
        const auto sections = packed.Sprite().Sections();
        if (sections.size() != sprites::kPartyGroupSize) return false;

        // A character can appear in several groups. Replace the group only after all sections validate.
        auto members = m_members;
        members.resize(kIds.size());
        for (usize i = 0u; i < sections.size(); ++i) {
            const auto id = kIds.find(name[kPrefix.size() + i]);
            constexpr usize kLastFrontWalk = kDirections + kDirections / 2u;
            if (id == StrView::npos || sections[i].records.size() <= kLastFrontWalk) return false;
            members[id] = std::make_shared<Member>(Str{path}, sections[i]);
        }
        m_members = std::move(members);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

const FieldSpriteClip* FieldPartySprites::Find(u32 id, u16 slot) const {
    if (id >= m_members.size() || !m_members[id]) return nullptr;
    const auto& member = *m_members[id];
    if (slot >= kFieldRecords && slot >= member.section.records.size()) return nullptr;
    // Scripted poses often outnumber movement clips six to one. Rasterize only those that play.
    constexpr usize kPoseCount = 32u;
    constexpr usize kPoseBudget = 2u * ::core::kBytesPerMiB;
    auto& cache = member.clips ? *member.clips : member.clips.emplace(kPoseCount, kPoseBudget);
    return CachedClip(cache, slot, [&] { return DecodePartyClip(member.source, id, member.section, slot); });
}

AreaSprites::AreaSprites(const EmiArchive& archive)
    : m_table(ParseActors(Entry(archive, kUsaAddresses.actors))),
      m_scripts(ParseScript(Entry(archive, kUsaAddresses.area_script))),
      m_texture(ParseTexture(kAreaUploadAddr, Entry(archive, kAreaUploadAddr, kAreaTextureFileType))),
      m_colors(ParsePalette(kAreaPaletteAddr, Entry(archive, kAreaPaletteAddr))) {
    m_table.ValidateSections(m_scripts.Sections().size());
}

std::shared_ptr<const AreaSprites> AreaSprites::TryLoad(const EmiArchive& archive) {
    try {
        return std::make_shared<AreaSprites>(archive);
    } catch (const std::exception&) {
        // Field geometry can be present without a complete actor bank.
        return {};
    }
}

bool AreaSprites::Available(u16 actor_id, usize slot) const {
    const auto actor = std::ranges::find(m_table.actors, actor_id, &ActorDefinition::id);
    if (actor == m_table.actors.end()) return false;
    const auto& section = m_scripts.Sections()[actor->script_section];
    if (slot >= section.slots.size()) return false;
    const auto& clip = section.records.at(section.slots[slot]);
    return clip && !clip->frames.empty() && !clip->frames.front().empty();
}

template <class Draw> auto AreaSprites::FromArea(u16 actor_id, usize slot, const Draw& draw) const {
    const auto actor = std::ranges::find(m_table.actors, actor_id, &ActorDefinition::id);
    if (actor == m_table.actors.end() || actor->texture_page < kAreaMinTexPage || actor->texture_mode == 0u) {
        throw std::runtime_error("invalid area actor " + std::to_string(actor_id));
    }
    const auto& section = m_scripts.Sections()[actor->script_section];
    const auto& clip = section.records.at(section.slots.at(slot));
    if (!clip) throw std::runtime_error("missing area actor pose");
    // All four modes use 8-bit texels. CLUT selectors are measured in palettes of different widths.
    constexpr std::array<u32, 5> kPaletteWidths{0u, 256u, 32u, 64u, 128u};
    const u32 base_color = kPaletteWidths.at(actor->texture_mode) * actor->clut_select;
    if (base_color < kAreaPaletteBase) throw std::runtime_error("invalid area palette");
    const u32 base_x = (u32{actor->texture_page} - kAreaMinTexPage) * kAreaTexPageWords;
    return draw(*clip, [&](u32 x, u32 y) {
        const u32 offset = (y + actor->texture_v) * m_texture.image.width + base_x + x / 2u;
        const u32 word = m_texture.image.words.at(offset);
        const u32 index = (word >> ((x & 1u) * 8u)) & 0xFFu;
        return m_colors.colors.at(base_color - kAreaPaletteBase + index);
    });
}

const FieldSpriteClip* AreaSprites::BattleSprite(StrView path, u16 actor_id, u16 slot) const {
    return LoadPose(path, actor_id, slot, actor_id == kGuardianActor);
}

const FieldSpriteClip* AreaSprites::FieldClip(StrView path, u16 actor_id, u16 slot) const {
    return LoadPose(path, actor_id, slot, false);
}

const FieldSpriteClip* AreaSprites::LoadPose(StrView path, u16 actor_id, u16 slot, bool complete) const {
    // The full 16-bit actor and slot pair must remain distinct from the completed pose.
    constexpr u32 kActorShift = 16u;
    constexpr u64 kCompletedPose = u64{1} << 32u;
    const u64 key = (u64{actor_id} << kActorShift) | slot | (complete ? kCompletedPose : 0u);
    auto& cache = m_field_clips ? *m_field_clips : m_field_clips.emplace();
    return CachedClip(cache, key, [&] {
        return FromArea(actor_id, slot, [&](const auto& clip, const auto& sample) {
            return DecodeFieldClip(path, actor_id, slot, clip, false, sample, complete);
        });
    });
}

RenderImage AreaSprites::Render(u16 actor_id, usize slot, bool mirror, usize frame) const {
    return FromArea(actor_id, slot, [&](const auto& clip, const auto& sample) {
        return sprites::Composite(clip.frames.at(frame), mirror, sample);
    });
}

BattleClip AreaSprites::Animation(u16 actor_id, usize slot) const {
    return FromArea(actor_id, slot,
                    [](const auto& clip, const auto& sample) { return sprites::Animate(clip, false, sample); });
}

// Synchronized components share a timer and a local pivot. Preserve the union
// of their bounds across the cycle so the image never shifts between frames.
BattleClip AreaSprites::LayeredAnimation(Span<const SpriteLayer> layers) const {
    BattleClip result;
    FrameBounds bounds;
    for (const auto layer : layers) {
        FromArea(layer.actor, layer.slot,
                 [&](const auto& clip, const auto&) { AccumulateLayerBounds(clip, layer, result, bounds); });
    }
    if (layers.empty() || bounds.right - bounds.left > kMaxLayeredWidth ||
        bounds.bottom - bounds.top > kMaxLayeredHeight) {
        throw std::runtime_error("invalid boss bounds");
    }
    result.frames.resize(result.steps.size(), sprites::Canvas(bounds));
    for (const auto layer : layers) {
        auto local = bounds;
        local.left -= layer.x;
        local.top -= layer.y;
        FromArea(layer.actor, layer.slot, [&](const auto& clip, const auto& sample) {
            for (usize i = 0; i < clip.steps.size(); ++i) {
                for (const auto& cell : clip.frames.at(clip.steps[i].target)) {
                    sprites::PaintCell(result.frames[i], sample, local, cell, false);
                }
            }
        });
    }
    return result;
}

} // namespace bof3::assets::import
