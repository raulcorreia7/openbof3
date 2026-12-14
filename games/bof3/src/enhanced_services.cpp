#include <bof3/enhanced_services.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <string>

namespace bof3 {

namespace {

template <class T> void append_pod(std::vector<byte>& buf, const T& val) {
    const usize offset = buf.size();
    buf.resize(offset + sizeof(T));
    std::memcpy(buf.data() + offset, &val, sizeof(T));
}

template <class T> bool read_pod(ByteSpan buf, usize& cursor, T& out) noexcept {
    if (cursor + sizeof(T) > buf.size()) return false;
    std::memcpy(&out, buf.data() + cursor, sizeof(T));
    cursor += sizeof(T);
    return true;
}

void append_str(std::vector<byte>& buf, StrView s) {
    const auto len = static_cast<u32>(s.size());
    append_pod(buf, len);
    const usize offset = buf.size();
    buf.resize(offset + len);
    if (len > 0u) {
        std::memcpy(buf.data() + offset, s.data(), len);
    }
}

bool read_str(ByteSpan buf, usize& cursor, Str& out) {
    u32 len = 0;
    if (!read_pod(buf, cursor, len) || cursor + len > buf.size()) return false;
    out.assign(reinterpret_cast<const char*>(buf.data() + cursor), len);
    cursor += len;
    return true;
}

} // namespace

// --- QolConfig & EnhancedSettings ---

void QolConfig::set_speed(f32 multiplier) noexcept {
    sim_speed_multiplier = std::clamp(multiplier, 1.0f, 8.0f);
}

void EnhancedSettings::register_default_themes() {
    themes.clear();
    themes.push_back(OverlayTheme{"theme.classic_blue"_id, "Classic Blue", 0x3A86FFFFu, 0x0E1B3AE8u, 0.90f});
    themes.push_back(OverlayTheme{"theme.dragon_amber"_id, "Dragon Amber", 0xFF9F1Cu, 0x26170AE8u, 0.88f});
    themes.push_back(OverlayTheme{"theme.high_contrast"_id, "High Contrast", 0xFFFFFFFFu, 0x000000F5u, 0.96f});
    themes.push_back(OverlayTheme{"theme.slate_minimal"_id, "Slate Minimal", 0x94A3B8FFu, 0x1E293BD8u, 0.84f});
}

const OverlayTheme* EnhancedSettings::active_theme() const noexcept {
    const auto it = std::ranges::find_if(themes, [this](const OverlayTheme& t) { return t.id == active_theme_id; });
    return it == themes.end() ? nullptr : &(*it);
}

// --- SaveDiary Serialization & QuickSaveRewindService ---

std::vector<byte> serialize_save_diary_bytes(const SaveDiary& diary) {
    std::vector<byte> out;
    out.reserve(512u);
    append_pod(out, diary.schema_version);
    append_pod(out, diary.checksum);
    append_str(out, diary.slice.area_id);
    append_pod(out, diary.slice.area_width);
    append_pod(out, diary.slice.area_height);
    append_pod(out, diary.slice.player_pos.x);
    append_pod(out, diary.slice.player_pos.y);
    append_pod(out, diary.slice.player_pos.z);
    append_pod(out, diary.slice.zenny);
    append_pod(out, diary.formation);

    const auto inv_count = static_cast<u32>(diary.slice.inventory_items.size());
    append_pod(out, inv_count);
    for (const auto& [id, qty] : diary.slice.inventory_items) {
        append_pod(out, id);
        append_pod(out, qty);
    }

    const auto note_count = static_cast<u32>(diary.skill_notes.size());
    append_pod(out, note_count);
    for (const u64 s : diary.skill_notes) append_pod(out, s);

    const auto gene_count = static_cast<u32>(diary.dragon_genes.size());
    append_pod(out, gene_count);
    for (const Str& g : diary.dragon_genes) append_str(out, g);

    append_str(out, diary.slice.ecs_snapshot_json);
    return out;
}

Opt<SaveDiary> deserialize_save_diary_bytes(ByteSpan bytes) {
    usize cursor = 0;
    SaveDiary diary;
    if (!read_pod(bytes, cursor, diary.schema_version) || !read_pod(bytes, cursor, diary.checksum) ||
        !read_str(bytes, cursor, diary.slice.area_id) || !read_pod(bytes, cursor, diary.slice.area_width) ||
        !read_pod(bytes, cursor, diary.slice.area_height) || !read_pod(bytes, cursor, diary.slice.player_pos.x) ||
        !read_pod(bytes, cursor, diary.slice.player_pos.y) || !read_pod(bytes, cursor, diary.slice.player_pos.z) ||
        !read_pod(bytes, cursor, diary.slice.zenny) || !read_pod(bytes, cursor, diary.formation)) {
        return std::nullopt;
    }

    u32 inv_count = 0;
    if (!read_pod(bytes, cursor, inv_count)) return std::nullopt;
    diary.slice.inventory_items.resize(inv_count);
    for (u32 i = 0; i < inv_count; ++i) {
        if (!read_pod(bytes, cursor, diary.slice.inventory_items[i].first) ||
            !read_pod(bytes, cursor, diary.slice.inventory_items[i].second)) {
            return std::nullopt;
        }
    }

    u32 note_count = 0;
    if (!read_pod(bytes, cursor, note_count)) return std::nullopt;
    diary.skill_notes.resize(note_count);
    for (u32 i = 0; i < note_count; ++i) {
        if (!read_pod(bytes, cursor, diary.skill_notes[i])) return std::nullopt;
    }

    u32 gene_count = 0;
    if (!read_pod(bytes, cursor, gene_count)) return std::nullopt;
    diary.dragon_genes.resize(gene_count);
    for (u32 i = 0; i < gene_count; ++i) {
        if (!read_str(bytes, cursor, diary.dragon_genes[i])) return std::nullopt;
    }

    if (!read_str(bytes, cursor, diary.slice.ecs_snapshot_json)) return std::nullopt;
    return diary;
}

QuickSaveRewindService::QuickSaveRewindService(usize max_rewind_bytes) noexcept : rewind(max_rewind_bytes) {}

bool QuickSaveRewindService::record_diary_snapshot(u64 tick, const SaveDiary& diary) {
    const std::vector<byte> raw = serialize_save_diary_bytes(diary);
    return rewind.push_frame(tick, raw);
}

bool QuickSaveRewindService::rewind_diary(SaveDiary& out_diary, u64* out_tick) {
    std::vector<byte> raw;
    if (!rewind.step_back(raw, out_tick)) return false;
    auto parsed = deserialize_save_diary_bytes(raw);
    if (!parsed.has_value()) return false;
    out_diary = std::move(*parsed);
    return true;
}

void QuickSaveRewindService::quick_save(u32 slot, const SaveDiary& diary) {
    quick_slots[slot] = serialize_save_diary_bytes(diary);
}

bool QuickSaveRewindService::quick_load(u32 slot, SaveDiary& out_diary) const {
    const auto it = quick_slots.find(slot);
    if (it == quick_slots.end()) return false;
    auto parsed = deserialize_save_diary_bytes(it->second);
    if (!parsed.has_value()) return false;
    out_diary = std::move(*parsed);
    return true;
}

// --- ModManager & All 19 Optional Rung-1 Luau Packs ---

void ModManager::register_all_19_rung1_packs() {
    packs.clear();
    static constexpr std::array<std::pair<StrView, StrView>, 19> kPacks{{
        {"vanilla_caps", "Classic PS1 Vanilla Caps"},
        {"encounter_half", "Half Random Encounters"},
        {"encounter_zero", "Disable Random Encounters"},
        {"exp_2x", "2x Experience Gain"},
        {"zenny_2x", "2x Zenny Gain"},
        {"fast_text", "Instant Dialogue Text"},
        {"auto_dash", "Always Dash on Field"},
        {"skill_preview", "Examine Skill Preview"},
        {"boss_hp_bar", "Boss HP & Phase Bar"},
        {"hard_mode", "Veteran Hard Mode"},
        {"master_no_penalty", "Zero Master Stat Penalties"},
        {"gene_quickstart", "Early Dragon Gene Unlock"},
        {"fishing_assist", "Relaxed Fishing Tension"},
        {"fairy_fast_build", "2x Fairy Village Construction"},
        {"desert_compass", "Desert True North Compass"},
        {"shop_discount", "Merchant Guild 20% Discount"},
        {"crt_overlay", "CRT Scanline Presentation"},
        {"hd_fonts", "Crisp MSDF HD Fonts"},
        {"classic_sfx", "Classic SPU SFX Balance"},
    }};
    packs.reserve(kPacks.size());
    for (const auto& [id, title] : kPacks) {
        const Str toml = "[pack]\nid = \"" + Str(id) + "\"\nname = \"" + Str(title) +
                         "\"\nversion = \"1.0.0\"\nsdk_api_version = \"0.1.0\"\nkind = \"mod\"\n";
        const auto parsed = openbof3::sdk::parse_pack_manifest(toml);
        Rung1PackEntry entry;
        entry.id = Str(id);
        entry.title = Str(title);
        entry.luau_source = "local pack_id = '" + Str(id) + "'\nreturn pack_id\n";
        entry.enabled = false;
        if (parsed.has_value()) {
            entry.manifest = *parsed;
        }
        packs.push_back(std::move(entry));
    }
}

bool ModManager::set_enabled(StrView pack_id, bool enabled) {
    for (Rung1PackEntry& p : packs) {
        if (p.id == pack_id) {
            p.enabled = enabled;
            return true;
        }
    }
    return false;
}

usize ModManager::enabled_count() const noexcept {
    return static_cast<usize>(std::ranges::count_if(packs, [](const Rung1PackEntry& p) { return p.enabled; }));
}

Expected<openbof3::sdk::PackPlan, openbof3::sdk::PackProblem>
ModManager::resolve_active_plan(foundation::io::version sdk_ver) const {
    std::vector<openbof3::sdk::PackManifest> active;
    for (const Rung1PackEntry& p : packs) {
        if (p.enabled) active.push_back(p.manifest);
    }
    return openbof3::sdk::resolve_pack_load_order(active, sdk_ver);
}

Expected<usize, Str> ModManager::apply_active_packs_to_luau(engine::sim::LuauHost& luau,
                                                            foundation::io::version sdk_ver) const {
    const auto plan = resolve_active_plan(sdk_ver);
    if (!plan.has_value()) {
        return std::unexpected(plan.error().detail);
    }
    usize applied = 0;
    for (const auto& manifest : plan->order) {
        const auto it = std::ranges::find_if(packs, [&](const Rung1PackEntry& p) { return p.id == manifest.id; });
        if (it == packs.end()) continue;
        const auto res = luau.eval_mod_chunk(it->id, it->id + ".luau", it->luau_source);
        if (!res.has_value()) {
            return std::unexpected(res.error().message);
        }
        ++applied;
    }
    return applied;
}

} // namespace bof3
