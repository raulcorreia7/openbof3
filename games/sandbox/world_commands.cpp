#include "world.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>

namespace sandbox {
namespace {

constexpr core::f32 kOrbRadius = 0.018f;
constexpr core::f32 kMinEntityRadius = 0.001f;
constexpr core::f32 kMaxEntityRadius = 0.25f;
constexpr core::f32 kMaxEntitySpeed = 10.0f;
constexpr core::f32 kMinPlayerSpeed = 0.05f;
constexpr core::f32 kMaxPlayerSpeed = 2.50f;
constexpr core::f32 kSpawnMargin = 0.08f;
constexpr core::f64 kMaxFrameDt = 0.05;
constexpr core::u64 kFnvOffset = 14695981039346656037ULL;
constexpr core::u64 kFnvPrime = 1099511628211ULL;
constexpr core::usize kFormatScratchBytes = 32u;
constexpr int kFloatPrecision = 4;

core::u64 HashBytes(const void* data, core::usize size, core::u64 seed = kFnvOffset) noexcept {
    const auto* bytes = static_cast<const core::u8*>(data);
    core::u64 h = seed;
    for (core::usize i = 0u; i < size; ++i) {
        h ^= static_cast<core::u64>(bytes[i]);
        h *= kFnvPrime;
    }
    return h;
}

core::u64 ComputeSnapshotChecksum(const SnapshotRecord& record) noexcept {
    const auto* base = reinterpret_cast<const core::u8*>(&record);
    const core::usize payload_offset = offsetof(SnapshotRecord, tick);
    return HashBytes(base + payload_offset, sizeof(SnapshotRecord) - payload_offset);
}

bool IsFiniteInRange(core::f32 value, core::f32 lo, core::f32 hi) noexcept {
    return std::isfinite(value) && value >= lo && value <= hi;
}

bool ValidateEntity(const SnapshotEntity& entity) noexcept {
    return IsFiniteInRange(entity.transform.x, 0.0f, 1.0f) && IsFiniteInRange(entity.transform.y, 0.0f, 1.0f) &&
           IsFiniteInRange(entity.transform.radius, kMinEntityRadius, kMaxEntityRadius) &&
           IsFiniteInRange(entity.velocity.vx, -kMaxEntitySpeed, kMaxEntitySpeed) &&
           IsFiniteInRange(entity.velocity.vy, -kMaxEntitySpeed, kMaxEntitySpeed);
}

bool ValidateSnapshotRecord(const SnapshotRecord& record) noexcept {
    if (record.magic != kSnapshotMagic || record.schema_version != kStateSchemaVersion ||
        record.checksum != ComputeSnapshotChecksum(record)) {
        return false;
    }
    if (record.drone_count > kMaxDrones || record.orb_count > kMaxOrbs ||
        !IsFiniteInRange(record.player_speed, kMinPlayerSpeed, kMaxPlayerSpeed) || !std::isfinite(record.accumulator) ||
        record.accumulator < 0.0 || record.accumulator > kMaxFrameDt || !ValidateEntity(record.player)) {
        return false;
    }
    for (core::u32 i = 0u; i < record.drone_count; ++i) {
        if (!ValidateEntity(record.drones[i])) return false;
    }
    for (core::u32 i = 0u; i < record.orb_count; ++i) {
        if (!ValidateEntity(record.orbs[i])) return false;
    }
    return true;
}

struct BufferWriter {
    char* data{nullptr};
    core::usize capacity{0u};
    core::usize written{0u};

    void Append(std::string_view text) noexcept {
        if (data != nullptr && written < capacity) {
            const core::usize avail = capacity - written;
            const core::usize copy_len = std::min(avail, text.size());
            if (copy_len > 0u) std::memcpy(data + written, text.data(), copy_len);
        }
        written += text.size();
    }

    void AppendU64(core::u64 value) noexcept {
        std::array<char, kFormatScratchBytes> tmp{};
        const auto [ptr, ec] = std::to_chars(tmp.data(), tmp.data() + tmp.size(), value);
        if (ec == std::errc{}) Append(std::string_view{tmp.data(), static_cast<core::usize>(ptr - tmp.data())});
    }

    void AppendF32(core::f32 value) noexcept {
        std::array<char, kFormatScratchBytes> tmp{};
        const auto [ptr, ec] =
            std::to_chars(tmp.data(), tmp.data() + tmp.size(), value, std::chars_format::fixed, kFloatPrecision);
        if (ec == std::errc{}) Append(std::string_view{tmp.data(), static_cast<core::usize>(ptr - tmp.data())});
    }

    void AppendBool(bool value) noexcept { Append(value ? "true" : "false"); }
};

std::string_view TrimLeft(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1u);
    }
    return sv;
}

std::string_view NextToken(std::string_view& rest) noexcept {
    rest = TrimLeft(rest);
    const core::usize sep = rest.find_first_of(" \t\r\n");
    if (sep == std::string_view::npos) {
        const std::string_view tok = rest;
        rest = {};
        return tok;
    }
    const std::string_view tok = rest.substr(0u, sep);
    rest.remove_prefix(sep);
    return tok;
}

bool ParseU32(std::string_view token, core::u32& out) noexcept {
    if (token.empty()) return false;
    const auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), out);
    return ec == std::errc{} && ptr == token.data() + token.size();
}

bool ParseF32(std::string_view token, core::f32& out) noexcept {
    if (token.empty()) return false;
    const auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), out);
    return ec == std::errc{} && ptr == token.data() + token.size() && std::isfinite(out);
}

std::string_view RoleName(EntityRole role) noexcept {
    switch (role) {
    case EntityRole::Player:
        return "player";
    case EntityRole::Drone:
        return "drone";
    case EntityRole::Orb:
        return "orb";
    }
    return "unknown";
}

} // namespace

bool SandboxWorld::Serialize(const openbof::StateWriter* writer) const {
    if (writer == nullptr || writer->write == nullptr || !m_registry.valid(m_player)) return false;

    SnapshotRecord record{};
    record.magic = kSnapshotMagic;
    record.schema_version = kStateSchemaVersion;
    record.tick = m_tick;
    record.accumulator = m_accumulator;
    record.score = m_score;
    record.orbs_collected = m_orbs_collected;
    record.hits = m_hits;
    record.mod_reloads = m_mod_reloads;
    record.hot_reloads = m_hot_reloads;
    record.player_speed = m_player_speed;
    record.rng_state = m_rng_state;
    record.paused = m_paused ? 1u : 0u;
    record.drone_count = static_cast<core::u8>(m_drone_count);
    record.orb_count = static_cast<core::u8>(m_orb_count);

    record.player = SnapshotEntity{
        m_registry.get<Transform2D>(m_player),
        m_registry.get<Velocity2D>(m_player),
        m_registry.get<EntityState>(m_player),
    };
    for (core::u32 i = 0u; i < m_drone_count; ++i) {
        const entt::entity e = m_drones[i];
        record.drones[i] = SnapshotEntity{
            m_registry.get<Transform2D>(e),
            m_registry.get<Velocity2D>(e),
            m_registry.get<EntityState>(e),
        };
    }
    for (core::u32 i = 0u; i < m_orb_count; ++i) {
        const entt::entity e = m_orbs[i];
        record.orbs[i] = SnapshotEntity{
            m_registry.get<Transform2D>(e),
            m_registry.get<Velocity2D>(e),
            m_registry.get<EntityState>(e),
        };
    }
    record.checksum = ComputeSnapshotChecksum(record);
    return writer->write(writer->ctx, kStateSchemaVersion, &record, sizeof(record));
}

bool SandboxWorld::Deserialize(const openbof::StateView* state) {
    if (state == nullptr || state->data == nullptr || state->schema_version != kStateSchemaVersion ||
        state->size != sizeof(SnapshotRecord)) {
        return false;
    }

    SnapshotRecord record{};
    std::memcpy(&record, state->data, sizeof(record));
    if (!ValidateSnapshotRecord(record)) return false;

    m_registry.clear();
    m_drones.fill(entt::null);
    m_orbs.fill(entt::null);

    m_tick = record.tick;
    m_accumulator = record.accumulator;
    m_score = record.score;
    m_orbs_collected = record.orbs_collected;
    m_hits = record.hits;
    m_mod_reloads = record.mod_reloads;
    m_hot_reloads = record.hot_reloads + 1u;
    m_player_speed = record.player_speed;
    m_rng_state = record.rng_state;
    m_paused = record.paused != 0u;
    m_drone_count = record.drone_count;
    m_orb_count = record.orb_count;

    m_player = SpawnEntity(record.player);
    for (core::u32 i = 0u; i < m_drone_count; ++i) m_drones[i] = SpawnEntity(record.drones[i]);
    for (core::u32 i = 0u; i < m_orb_count; ++i) m_orbs[i] = SpawnEntity(record.orbs[i]);
    return true;
}

bool SandboxWorld::ReloadMods(const openbof::HostServiceTable* services, const openbof::StrView* mod_paths,
                              core::usize mod_count) {
    if (mod_count > 0u && mod_paths == nullptr) return false;
    for (core::usize i = 0u; i < mod_count; ++i) {
        if (mod_paths[i].utf8 == nullptr || mod_paths[i].size == 0u) return false;
    }
    ++m_mod_reloads;
    if (services != nullptr && services->log_write != nullptr && services->log_should_emit != nullptr &&
        services->log_should_emit(openbof::kLogChannelMods, openbof::kLogLevelInfo)) {
        services->log_write(openbof::kLogChannelMods, openbof::kLogLevelInfo, "games/sandbox/world_commands.cpp", 0u,
                            "sandbox mod reload complete");
    }
    return true;
}

bool SandboxWorld::QueryDomainJson(std::string_view domain_name, char* out_json, core::usize capacity,
                                   core::usize* out_size) const {
    if (out_size == nullptr) return false;
    BufferWriter writer{out_json, capacity, 0u};

    if (domain_name.empty() || domain_name == "world" || domain_name == "sandbox") {
        writer.Append(R"({"game":"sandbox","tick":)");
        writer.AppendU64(m_tick);
        writer.Append(R"(,"score":)");
        writer.AppendU64(m_score);
        writer.Append(R"(,"orbs_collected":)");
        writer.AppendU64(m_orbs_collected);
        writer.Append(R"(,"hits":)");
        writer.AppendU64(m_hits);
        writer.Append(R"(,"paused":)");
        writer.AppendBool(m_paused);
        writer.Append(R"(,"player_speed":)");
        writer.AppendF32(m_player_speed);
        writer.Append(R"(,"entities":)");
        writer.AppendU64(1u + m_drone_count + m_orb_count);
        writer.Append(R"(,"state_hash":)");
        writer.AppendU64(StateHash());
        writer.Append("}");
        *out_size = writer.written;
        return true;
    }

    if (domain_name == "stats") {
        writer.Append(R"({"tick":)");
        writer.AppendU64(m_tick);
        writer.Append(R"(,"score":)");
        writer.AppendU64(m_score);
        writer.Append(R"(,"orbs_collected":)");
        writer.AppendU64(m_orbs_collected);
        writer.Append(R"(,"hits":)");
        writer.AppendU64(m_hits);
        writer.Append(R"(,"mod_reloads":)");
        writer.AppendU64(m_mod_reloads);
        writer.Append(R"(,"hot_reloads":)");
        writer.AppendU64(m_hot_reloads);
        writer.Append("}");
        *out_size = writer.written;
        return true;
    }

    if (domain_name == "entities") {
        writer.Append("[");
        bool first = true;
        const auto emit_entity = [&](entt::entity e) {
            if (!m_registry.valid(e)) return;
            const auto& tf = m_registry.get<Transform2D>(e);
            const auto& st = m_registry.get<EntityState>(e);
            if (!first) writer.Append(",");
            first = false;
            writer.Append(R"({"role":")");
            writer.Append(RoleName(st.role));
            writer.Append(R"(","x":)");
            writer.AppendF32(tf.x);
            writer.Append(R"(,"y":)");
            writer.AppendF32(tf.y);
            writer.Append(R"(,"active":)");
            writer.AppendBool(st.active != 0u);
            writer.Append("}");
        };
        emit_entity(m_player);
        for (core::u32 i = 0u; i < m_drone_count; ++i) emit_entity(m_drones[i]);
        for (core::u32 i = 0u; i < m_orb_count; ++i) emit_entity(m_orbs[i]);
        writer.Append("]");
        *out_size = writer.written;
        return true;
    }

    *out_size = 0u;
    return false;
}

namespace {

bool ParseOrbCoords(std::string_view& rest, core::f32& cx, core::f32& cy) noexcept {
    core::f32 x = 0.0f;
    core::f32 y = 0.0f;
    if (!ParseF32(NextToken(rest), x) || !ParseF32(NextToken(rest), y)) return false;
    cx = std::clamp(x, kSpawnMargin, 1.0f - kSpawnMargin);
    cy = std::clamp(y, kSpawnMargin, 1.0f - kSpawnMargin);
    return true;
}

bool TryWriteReadonlyCommand(std::string_view verb, core::u64 tick, core::u64 score, core::u64 entities, bool paused,
                             BufferWriter& writer) noexcept {
    if (verb == "help") {
        writer.Append("commands: help, status, reset, pause, resume, add_score <n>, set_speed <v>, spawn_orb <x> <y>");
        return true;
    }
    if (verb == "status") {
        writer.Append("tick=");
        writer.AppendU64(tick);
        writer.Append(" score=");
        writer.AppendU64(score);
        writer.Append(" entities=");
        writer.AppendU64(entities);
        writer.Append(" paused=");
        writer.AppendU64(paused ? 1u : 0u);
        return true;
    }
    return false;
}

bool TryHandleScalarCommand(std::string_view verb, std::string_view& rest, core::u32& score, core::f32& speed,
                            BufferWriter& writer, bool& handled) noexcept {
    if (verb == "add_score") {
        handled = true;
        core::u32 delta = 0u;
        if (!ParseU32(NextToken(rest), delta)) return false;
        score += delta;
        writer.Append("ok: score=");
        writer.AppendU64(score);
        return true;
    }
    if (verb == "set_speed") {
        handled = true;
        core::f32 next_speed = 0.0f;
        if (!ParseF32(NextToken(rest), next_speed)) return false;
        speed = std::clamp(next_speed, kMinPlayerSpeed, kMaxPlayerSpeed);
        writer.Append("ok: speed=");
        writer.AppendF32(speed);
        return true;
    }
    return false;
}

} // namespace

bool SandboxWorld::ExecDevCommand(std::string_view command_line, char* out_reply, core::usize capacity,
                                  core::usize* out_size) {
    if (out_size == nullptr) return false;
    BufferWriter writer{out_reply, capacity, 0u};

    std::string_view rest = command_line;
    const std::string_view verb = NextToken(rest);
    if (verb.empty()) {
        *out_size = 0u;
        return false;
    }

    auto finish = [&](bool ok) noexcept {
        *out_size = ok ? writer.written : 0u;
        return ok;
    };

    if (TryWriteReadonlyCommand(verb, m_tick, m_score, 1u + m_drone_count + m_orb_count, m_paused, writer)) {
        return finish(true);
    }
    if (verb == "reset") {
        Reset();
        writer.Append("ok: reset");
        return finish(true);
    }
    if (verb == "pause" || verb == "resume") {
        m_paused = (verb == "pause");
        writer.Append(m_paused ? "ok: paused" : "ok: resumed");
        return finish(true);
    }
    bool handled = false;
    const bool scalar_ok = TryHandleScalarCommand(verb, rest, m_score, m_player_speed, writer, handled);
    if (handled) return finish(scalar_ok);
    if (verb == "spawn_orb") {
        core::f32 cx = 0.0f;
        core::f32 cy = 0.0f;
        if (!ParseOrbCoords(rest, cx, cy)) return finish(false);
        if (m_orb_count < kMaxOrbs) {
            m_orbs[m_orb_count++] = SpawnEntity({Transform2D{cx, cy, kOrbRadius}, Velocity2D{0.0f, 0.0f},
                                                 EntityState{EntityRole::Orb, 1u, 0u, kOrbBasePoints}});
        } else {
            auto& tf = m_registry.get<Transform2D>(m_orbs[0]);
            auto& st = m_registry.get<EntityState>(m_orbs[0]);
            tf.x = cx;
            tf.y = cy;
            st.active = 1u;
            st.respawn_ticks = 0u;
        }
        writer.Append("ok: orb_count=");
        writer.AppendU64(m_orb_count);
        return finish(true);
    }
    return finish(false);
}

} // namespace sandbox
