#include <engine/core/format/format.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/mod_profile.hpp>
#include <engine/sim/rewind.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <mutex>

namespace sim {

namespace internal {
[[nodiscard]] core::RNGHub* LookupObservedHostRng(const GameHost* host) noexcept;
void SetLogicalFrameIndex(GameHost& host, core::u64 frame_index) noexcept;
} // namespace internal

namespace {

constexpr core::u32 kRewindEnvelopeMagic = 0x5752424Fu; // "OBRW"
constexpr core::u32 kRewindEnvelopeVersion = 2u;
constexpr core::u32 kHostRngMagic = 0x474E5248u; // "HRNG"
constexpr core::u32 kHostRngVersion = 1u;
constexpr core::u32 kMaxHostRngStreams = 4096u;
constexpr core::usize kMaxPayloadSectionBytes = core::usize{64} * 1024u * 1024u;

thread_local core::u32 t_resimulation_depth = 0u;

void AppendBytesSection(std::vector<core::byte>& out, core::ByteSpan bytes) {
    core::AppendLe(out, static_cast<core::u32>(bytes.size()));
    out.insert(out.end(), bytes.begin(), bytes.end());
}

[[nodiscard]] bool ReadBytesSection(core::ByteReader& reader, std::vector<core::byte>& out) {
    const auto len = reader.Le<core::u32>();
    if (!len || *len > kMaxPayloadSectionBytes) return false;
    const auto slice = reader.Take(*len);
    if (!slice) return false;
    out.assign(slice->begin(), slice->end());
    return true;
}

[[nodiscard]] bool ParseHostRngStreams(core::ByteSpan bytes, core::u64& out_master_seed,
                                       std::vector<core::RNGHub::StreamEntry>& out_streams) {
    core::ByteReader reader(bytes);
    const auto magic = reader.Le<core::u32>();
    const auto version = reader.Le<core::u32>();
    const auto master_seed = reader.Le<core::u64>();
    const auto count = reader.Le<core::u32>();
    if (!magic || *magic != kHostRngMagic || !version || *version != kHostRngVersion || !master_seed || !count ||
        *count > kMaxHostRngStreams) {
        return false;
    }
    constexpr core::usize kEntryBytes = sizeof(core::u64) + core::Xoshiro256PlusPlus::kStateBytes;
    if (static_cast<core::u64>(*count) * kEntryBytes > reader.Remaining()) return false;

    out_streams.clear();
    out_streams.reserve(*count);
    for (core::u32 i = 0u; i < *count; ++i) {
        const auto id_hash = reader.Le<core::u64>();
        const auto state_slice = reader.Take(core::Xoshiro256PlusPlus::kStateBytes);
        if (!id_hash || !state_slice) return false;
        core::Xoshiro256PlusPlus::SerializedState state{};
        std::memcpy(state.data(), state_slice->data(), state.size());
        if (!core::Xoshiro256PlusPlus::FromBytes(core::ByteSpan{state.data(), state.size()})) return false;
        out_streams.emplace_back(core::StrID{*id_hash}, state);
    }
    if (reader.Remaining() != 0u) return false;
    out_master_seed = *master_seed;
    return true;
}

void EncodeSnapshotEnvelopeInto(core::u64 tick, core::u32 schema_version, core::u64 frame_index, core::u64 clock_phase,
                                core::u32 prev_buttons, const RepeatState& repeat_state, core::u32 pending_edges,
                                const SimulationIdentity& identity, core::ByteSpan module_bytes,
                                core::ByteSpan host_rng_state, core::ByteSpan mod_storage_bytes,
                                std::vector<core::byte>& out) {
    out.clear();
    constexpr core::usize kHeaderReserve = 128u;
    out.reserve(kHeaderReserve + module_bytes.size() + host_rng_state.size() + mod_storage_bytes.size());

    core::AppendLe(out, kRewindEnvelopeMagic);
    core::AppendLe(out, kRewindEnvelopeVersion);
    core::AppendLe(out, tick);
    core::AppendLe(out, schema_version);
    core::AppendLe(out, frame_index);
    core::AppendLe(out, clock_phase);
    core::AppendLe(out, prev_buttons);
    core::AppendLe(out, repeat_state.last_held);
    core::AppendLe(out, repeat_state.hold_ticks_q16);
    core::AppendLe(out, repeat_state.phase);
    core::AppendLe(out, pending_edges);
    const auto id_bytes = std::as_bytes(std::span{identity.digest});
    out.insert(out.end(), id_bytes.begin(), id_bytes.end());

    AppendBytesSection(out, module_bytes);
    AppendBytesSection(out, host_rng_state);
    AppendBytesSection(out, mod_storage_bytes);
}

[[nodiscard]] bool DecodeSnapshotEnvelope(core::ByteSpan encoded, RestoredSnapshot& out) {
    core::ByteReader reader(encoded);
    const auto magic = reader.Le<core::u32>();
    const auto version = reader.Le<core::u32>();
    const auto tick = reader.Le<core::u64>();
    const auto schema = reader.Le<core::u32>();
    const auto frame_index = reader.Le<core::u64>();
    const auto clock_phase = reader.Le<core::u64>();
    const auto prev_buttons = reader.Le<core::u32>();
    const auto rep_held = reader.Le<core::u32>();
    const auto rep_ticks = reader.Le<core::u64>();
    const auto rep_phase = reader.Le<core::u8>();
    const auto pending_edges = reader.Le<core::u32>();
    const auto id_slice = reader.Take(core::kSha256DigestSize);
    if (!magic || *magic != kRewindEnvelopeMagic || !version || *version != kRewindEnvelopeVersion || !tick ||
        !schema || !frame_index || !clock_phase || !prev_buttons || !rep_held || !rep_ticks || !rep_phase ||
        !pending_edges || !id_slice) {
        return false;
    }

    RestoredSnapshot parsed{};
    parsed.restored_tick = *tick;
    parsed.schema_version = *schema;
    parsed.frame_index = *frame_index;
    parsed.clock_phase = *clock_phase;
    parsed.prev_buttons = *prev_buttons;
    parsed.repeat_state = RepeatState{.last_held = *rep_held, .hold_ticks_q16 = *rep_ticks, .phase = *rep_phase};
    parsed.pending_edges = *pending_edges;
    std::memcpy(parsed.identity.digest.data(), id_slice->data(), core::kSha256DigestSize);

    if (!ReadBytesSection(reader, parsed.module_bytes) || !ReadBytesSection(reader, parsed.host_rng_state) ||
        !ReadBytesSection(reader, parsed.mod_storage_bytes) || reader.Remaining() != 0u) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

} // namespace

std::vector<core::byte> EncodeHostRngState(const core::RNGHub& rng) {
    const auto streams = rng.SerializeStreams();
    std::vector<core::byte> out{};
    constexpr core::usize kEntryBytes = sizeof(core::u64) + core::Xoshiro256PlusPlus::kStateBytes;
    constexpr core::usize kHeaderU32Count = 3u;
    out.reserve((sizeof(core::u32) * kHeaderU32Count) + sizeof(core::u64) + (streams.size() * kEntryBytes));

    core::AppendLe(out, kHostRngMagic);
    core::AppendLe(out, kHostRngVersion);
    core::AppendLe(out, rng.MasterSeed());
    core::AppendLe(out, static_cast<core::u32>(streams.size()));
    for (const auto& [id, state] : streams) {
        core::AppendLe(out, id.hash);
        out.insert(out.end(), state.begin(), state.end());
    }
    return out;
}

bool DecodeHostRngState(core::ByteSpan bytes, core::RNGHub& rng) {
    core::u64 master_seed = 0u;
    std::vector<core::RNGHub::StreamEntry> streams{};
    if (!ParseHostRngStreams(bytes, master_seed, streams)) return false;
    return rng.DeserializeStreams(master_seed, streams);
}

bool IsResimulating() noexcept {
    return t_resimulation_depth > 0u;
}

ScopedResimulation::ScopedResimulation(RewindBuffer* buffer) noexcept : m_buffer(buffer) {
    ++t_resimulation_depth;
    if (m_buffer != nullptr) {
        m_prev_buffer_flag = m_buffer->IsResimulating();
        m_buffer->SetResimulating(true);
    }
}

ScopedResimulation::~ScopedResimulation() noexcept {
    if (t_resimulation_depth > 0u) --t_resimulation_depth;
    if (m_buffer != nullptr) {
        m_buffer->SetResimulating(m_prev_buffer_flag);
    }
}

struct RewindBuffer::AsyncState {
    static constexpr core::usize kStagingSlots = 2u;

    struct StagingSlot {
        std::vector<core::byte> envelope{};
        core::u64 tick = 0u;
        core::u32 schema_version = 0u;
        SimulationIdentity identity{};
        core::u64 epoch = 0u;
        core::u64 seq = 0u;
        bool in_flight = false;
    };

    struct CompletedEntry {
        core::u64 tick = 0u;
        core::u32 schema_version = 0u;
        SimulationIdentity identity{};
        core::u64 epoch = 0u;
        core::u64 seq = 0u;
        std::vector<core::byte> compressed{};
        bool failed = false;
    };

    std::mutex mutex{};
    std::condition_variable cv{};
    std::array<StagingSlot, kStagingSlots> staging{};
    std::vector<CompletedEntry> completed{};
    core::usize next_slot = 0u;
    core::u32 in_flight_count = 0u;
    std::atomic<bool> has_completed{false};
};

RewindBuffer::RewindBuffer(RewindConfig config) noexcept : m_config(config) {}

RewindBuffer::RewindBuffer(RewindConfig config, core::JobSystem* job_system) noexcept : m_config(config) {
    m_config.job_system = job_system;
}

RewindBuffer::~RewindBuffer() {
    FlushPending();
}

RewindBuffer::RewindBuffer(RewindBuffer&&) noexcept = default;

RewindBuffer& RewindBuffer::operator=(RewindBuffer&& other) noexcept {
    if (this != &other) {
        FlushPending();
        m_config = other.m_config;
        m_identity = other.m_identity;
        m_entries = std::move(other.m_entries);
        m_envelope_scratch = std::move(other.m_envelope_scratch);
        m_async = std::move(other.m_async);
        m_total_bytes = other.m_total_bytes;
        m_history_generation = other.m_history_generation;
        m_async_epoch = other.m_async_epoch;
        m_next_submit_seq = other.m_next_submit_seq;
        m_next_commit_seq = other.m_next_commit_seq;
        m_resimulating = other.m_resimulating;
        other.m_total_bytes = 0u;
    }
    return *this;
}

void RewindBuffer::InvalidateHistory() noexcept {
    Clear();
    ++m_history_generation;
}

void RewindBuffer::CommitEntry(core::u64 tick, core::u32 schema_version, const SimulationIdentity& identity,
                               std::vector<core::byte> compressed) {
    if (m_config.capacity == 0u) return;
    if (m_config.max_total_bytes > 0u && compressed.size() > m_config.max_total_bytes) return;

    while (!m_entries.empty() && m_entries.back().tick >= tick) {
        m_total_bytes -= m_entries.back().compressed.size();
        m_entries.pop_back();
    }
    while (m_entries.size() >= m_config.capacity) {
        m_total_bytes -= m_entries.front().compressed.size();
        m_entries.pop_front();
    }
    if (m_config.max_total_bytes > 0u) {
        while (!m_entries.empty() && m_total_bytes + compressed.size() > m_config.max_total_bytes) {
            m_total_bytes -= m_entries.front().compressed.size();
            m_entries.pop_front();
        }
    }

    m_total_bytes += compressed.size();
    m_entries.push_back(RewindEntry{
        .tick = tick,
        .schema_version = schema_version,
        .identity = identity,
        .compressed = std::move(compressed),
    });
}

void RewindBuffer::DrainCompleted() {
    if (!m_async || !m_async->has_completed.load(std::memory_order_acquire)) return;

    std::vector<AsyncState::CompletedEntry> ready{};
    {
        std::scoped_lock lock{m_async->mutex};
        if (m_async->completed.empty()) {
            m_async->has_completed.store(false, std::memory_order_release);
            return;
        }
        std::ranges::sort(m_async->completed, {}, &AsyncState::CompletedEntry::seq);
        auto it = m_async->completed.begin();
        while (it != m_async->completed.end() && it->seq == m_next_commit_seq) {
            ready.push_back(std::move(*it));
            ++m_next_commit_seq;
            ++it;
        }
        if (it != m_async->completed.begin()) {
            m_async->completed.erase(m_async->completed.begin(), it);
        }
        m_async->has_completed.store(!m_async->completed.empty(), std::memory_order_release);
    }

    for (auto& entry : ready) {
        if (entry.failed || entry.epoch != m_async_epoch) continue;
        CommitEntry(entry.tick, entry.schema_version, entry.identity, std::move(entry.compressed));
    }
}

void RewindBuffer::PollCompleted() {
    DrainCompleted();
}

void RewindBuffer::FlushPending() {
    if (!m_async) return;
    {
        std::unique_lock lock{m_async->mutex};
        m_async->cv.wait(lock, [&] { return m_async->in_flight_count == 0u; });
    }
    DrainCompleted();
}

core::usize RewindBuffer::PendingCount() const noexcept {
    if (!m_async) return 0u;
    std::scoped_lock lock{m_async->mutex};
    return static_cast<core::usize>(m_async->in_flight_count) + m_async->completed.size();
}

bool RewindBuffer::HasFreeStagingSlot() const noexcept {
    if (!m_async) return true;
    std::scoped_lock lock{m_async->mutex};
    return m_async->in_flight_count < AsyncState::kStagingSlots;
}

bool RewindBuffer::PushBytesAsync(core::u64 tick, core::u32 schema_version, core::ByteSpan raw,
                                  const HostRewindMetadata& meta, bool wait_for_slot) {
    if (!m_async) {
        m_async = std::make_shared<AsyncState>();
    }
    DrainCompleted();

    core::usize slot_idx = AsyncState::kStagingSlots;
    {
        std::unique_lock lock{m_async->mutex};
        if (wait_for_slot) {
            m_async->cv.wait(lock, [&] { return m_async->in_flight_count < AsyncState::kStagingSlots; });
        } else if (m_async->in_flight_count >= AsyncState::kStagingSlots) {
            return false;
        }
        for (core::usize probe = 0u; probe < AsyncState::kStagingSlots; ++probe) {
            const core::usize idx = (m_async->next_slot + probe) % AsyncState::kStagingSlots;
            if (!m_async->staging[idx].in_flight) {
                slot_idx = idx;
                m_async->next_slot = (idx + 1u) % AsyncState::kStagingSlots;
                break;
            }
        }
        if (slot_idx >= AsyncState::kStagingSlots) return false;
    }

    const SimulationIdentity effective_identity = meta.identity.IsZero() ? m_identity : meta.identity;
    auto& slot = m_async->staging[slot_idx];
    EncodeSnapshotEnvelopeInto(tick, schema_version, meta.frame_index, meta.clock_phase, meta.prev_buttons,
                               meta.repeat_state, meta.pending_edges, effective_identity, raw, meta.host_rng_state,
                               meta.mod_storage_bytes, slot.envelope);
    slot.tick = tick;
    slot.schema_version = schema_version;
    slot.identity = effective_identity;
    slot.epoch = m_async_epoch;
    slot.seq = m_next_submit_seq++;

    {
        std::scoped_lock lock{m_async->mutex};
        slot.in_flight = true;
        ++m_async->in_flight_count;
    }

    const int level = m_config.compression_level;
    const core::usize max_bytes = m_config.max_total_bytes;
    std::shared_ptr<AsyncState> state = m_async;
    m_config.job_system->SubmitAsync([state, slot_idx, level, max_bytes](core::u32) {
        auto& s = state->staging[slot_idx];
        auto compressed = core::format::zstd::Compress(s.envelope, level);
        const bool ok = compressed.has_value() && (max_bytes == 0u || compressed->size() <= max_bytes);

        AsyncState::CompletedEntry entry{
            .tick = s.tick,
            .schema_version = s.schema_version,
            .identity = s.identity,
            .epoch = s.epoch,
            .seq = s.seq,
            .compressed = ok ? std::move(*compressed) : std::vector<core::byte>{},
            .failed = !ok,
        };
        {
            std::scoped_lock lock{state->mutex};
            state->completed.push_back(std::move(entry));
            state->has_completed.store(true, std::memory_order_release);
            s.in_flight = false;
            --state->in_flight_count;
        }
        state->cv.notify_all();
    });
    return true;
}

bool RewindBuffer::TryPushBytes(core::u64 tick, core::u32 schema_version, core::ByteSpan raw) {
    return TryPushBytes(tick, schema_version, raw, HostRewindMetadata{});
}

bool RewindBuffer::TryPushBytes(core::u64 tick, core::u32 schema_version, core::ByteSpan raw,
                                const HostRewindMetadata& meta) {
    if (m_config.capacity == 0u) return false;
    if (m_config.job_system != nullptr && m_config.job_system->WorkerCount() > 0u) {
        return PushBytesAsync(tick, schema_version, raw, meta, false);
    }
    return PushBytes(tick, schema_version, raw, meta);
}

bool RewindBuffer::PushBytes(core::u64 tick, core::u32 schema_version, core::ByteSpan raw) {
    return PushBytes(tick, schema_version, raw, HostRewindMetadata{});
}

bool RewindBuffer::PushBytes(core::u64 tick, core::u32 schema_version, core::ByteSpan raw,
                             const HostRewindMetadata& meta) {
    if (m_config.capacity == 0u) return false;
    if (m_config.job_system != nullptr && m_config.job_system->WorkerCount() > 0u) {
        return PushBytesAsync(tick, schema_version, raw, meta, true);
    }

    const SimulationIdentity effective_identity = meta.identity.IsZero() ? m_identity : meta.identity;
    EncodeSnapshotEnvelopeInto(tick, schema_version, meta.frame_index, meta.clock_phase, meta.prev_buttons,
                               meta.repeat_state, meta.pending_edges, effective_identity, raw, meta.host_rng_state,
                               meta.mod_storage_bytes, m_envelope_scratch);
    auto compressed = core::format::zstd::Compress(m_envelope_scratch, m_config.compression_level);
    if (!compressed) return false;
    if (m_config.max_total_bytes > 0u && compressed->size() > m_config.max_total_bytes) {
        return false;
    }

    CommitEntry(tick, schema_version, effective_identity, std::move(*compressed));
    return true;
}

bool RewindBuffer::PeekSnapshot(core::u64 target_tick, const SimulationIdentity& expected_identity,
                                core::usize& out_index, RestoredSnapshot& out_snapshot) const {
    if (m_entries.empty()) return false;

    const auto it = std::ranges::upper_bound(m_entries, target_tick, {}, &RewindEntry::tick);
    if (it == m_entries.begin()) return false;
    const auto target_it = std::prev(it);

    if (target_it->identity != expected_identity) return false;

    auto raw = core::format::zstd::Decompress(target_it->compressed);
    if (!raw) return false;

    RestoredSnapshot decoded{};
    if (!DecodeSnapshotEnvelope(*raw, decoded)) return false;
    if (decoded.identity != expected_identity || decoded.restored_tick != target_it->tick) return false;

    out_index = static_cast<core::usize>(std::distance(m_entries.begin(), target_it));
    out_snapshot = std::move(decoded);
    return true;
}

void RewindBuffer::TrimAfter(core::usize keep_index) noexcept {
    while (m_entries.size() > keep_index + 1u) {
        m_total_bytes -= m_entries.back().compressed.size();
        m_entries.pop_back();
    }
}

std::optional<RestoredSnapshot> RewindBuffer::RestoreTo(core::u64 target_tick) {
    return RestoreTo(target_tick, m_identity);
}

std::optional<RestoredSnapshot> RewindBuffer::RestoreTo(core::u64 target_tick,
                                                        const SimulationIdentity& expected_identity) {
    FlushPending();
    core::usize target_index = 0u;
    RestoredSnapshot snap{};
    if (!PeekSnapshot(target_tick, expected_identity, target_index, snap)) return std::nullopt;
    TrimAfter(target_index);
    return snap;
}

std::optional<RestoredSnapshot> RewindBuffer::RestoreExactOrEarlier(core::u64 target_tick) {
    return RestoreTo(target_tick, m_identity);
}

std::optional<RestoredSnapshot> RewindBuffer::RestoreExactOrEarlier(core::u64 target_tick,
                                                                    const SimulationIdentity& expected_identity) {
    return RestoreTo(target_tick, expected_identity);
}

bool RewindBuffer::RestoreBytes(core::u64 tick, core::u32& out_schema_version, std::vector<core::byte>& out_raw) {
    auto restored = RestoreTo(tick, m_identity);
    if (!restored) return false;
    out_schema_version = restored->schema_version;
    out_raw = std::move(restored->module_bytes);
    return true;
}

bool RewindBuffer::StepBackBytes(core::u32& out_schema_version, std::vector<core::byte>& out_raw) {
    FlushPending();
    if (m_entries.size() < 2u) return false;
    const core::u64 prev_tick = m_entries[m_entries.size() - 2u].tick;
    return RestoreBytes(prev_tick, out_schema_version, out_raw);
}

bool RewindBuffer::TryPush(core::u64 tick, const GameHost& host) {
    return TryPush(tick, host, HostRewindMetadata{});
}

bool RewindBuffer::TryPush(core::u64 tick, const GameHost& host, const HostRewindMetadata& meta) {
    return PushHostImpl(tick, host, meta, true);
}

bool RewindBuffer::Push(core::u64 tick, const GameHost& host) {
    return Push(tick, host, HostRewindMetadata{});
}

bool RewindBuffer::Push(core::u64 tick, const GameHost& host, const HostRewindMetadata& meta) {
    return PushHostImpl(tick, host, meta, false);
}

bool RewindBuffer::PushHostImpl(core::u64 tick, const GameHost& host, const HostRewindMetadata& meta,
                                bool non_blocking) {
    if (m_config.capacity == 0u) return false;
    const bool use_async = m_config.job_system != nullptr && m_config.job_system->WorkerCount() > 0u;
    if (use_async && non_blocking) {
        DrainCompleted();
        if (!HasFreeStagingSlot()) return false;
    }

    core::u32 schema_version = 0u;
    std::vector<core::byte> raw{};
    if (!host.SaveModuleState(schema_version, raw)) return false;

    // Querying Services().frame_index both retrieves the logical frame index and observes host's RNGHub pointer.
    const auto& svc = host.Services();
    const core::u64 host_frame_index = svc.frame_index != nullptr ? svc.frame_index(svc.host) : 0u;

    HostRewindMetadata enriched = meta;
    if (enriched.frame_index == 0u) {
        enriched.frame_index = host_frame_index;
    }
    if (enriched.host_rng_state.empty()) {
        if (const core::RNGHub* rng = internal::LookupObservedHostRng(&host); rng != nullptr) {
            enriched.host_rng_state = EncodeHostRngState(*rng);
        }
    }
    if (enriched.mod_storage_bytes.empty() && !host.Runtime().ModSaves().blobs.empty()) {
        enriched.mod_storage_bytes = EncodeModState(host.Runtime().ModSaves(), {});
    }
    if (enriched.identity.IsZero()) {
        enriched.identity = m_identity;
    }
    return non_blocking ? TryPushBytes(tick, schema_version, raw, enriched)
                        : PushBytes(tick, schema_version, raw, enriched);
}

std::optional<RestoredSnapshot> RewindBuffer::RestoreTo(core::u64 target_tick, GameHost& host) {
    return RestoreTo(target_tick, host, m_identity);
}

std::optional<RestoredSnapshot> RewindBuffer::RestoreTo(core::u64 target_tick, GameHost& host,
                                                        const SimulationIdentity& expected_identity) {
    FlushPending();
    core::usize target_index = 0u;
    RestoredSnapshot snap{};
    if (!PeekSnapshot(target_tick, expected_identity, target_index, snap)) return std::nullopt;

    // Validate auxiliary host state payloads BEFORE mutating live host state.
    core::u64 rng_master_seed = 0u;
    std::vector<core::RNGHub::StreamEntry> rng_streams{};
    const bool has_rng_payload = !snap.host_rng_state.empty();
    if (has_rng_payload && !ParseHostRngStreams(snap.host_rng_state, rng_master_seed, rng_streams)) {
        return std::nullopt;
    }

    ModSaveStore staged_mod_saves{};
    std::vector<ModSetting> staged_mod_settings{};
    const bool has_mod_payload = !snap.mod_storage_bytes.empty();
    if (has_mod_payload && !DecodeModState(snap.mod_storage_bytes, staged_mod_saves, staged_mod_settings)) {
        return std::nullopt;
    }

    // Ensure host RNG observation is up to date before restoring.
    const auto& svc = host.Services();
    if (svc.frame_index != nullptr) {
        (void)svc.frame_index(svc.host);
    }

    if (!host.RestoreModuleState(snap.schema_version, snap.module_bytes)) {
        return std::nullopt;
    }

    if (has_rng_payload) {
        if (core::RNGHub* rng = internal::LookupObservedHostRng(&host); rng != nullptr) {
            (void)rng->DeserializeStreams(rng_master_seed, rng_streams);
        }
    }
    if (has_mod_payload) {
        host.Runtime().ModSaves() = std::move(staged_mod_saves);
    } else {
        host.Runtime().ModSaves().clear();
    }
    internal::SetLogicalFrameIndex(host, snap.frame_index);
    TrimAfter(target_index);
    return snap;
}

std::optional<RestoredSnapshot> RewindBuffer::RestoreExactOrEarlier(core::u64 target_tick, GameHost& host) {
    return RestoreTo(target_tick, host, m_identity);
}

std::optional<RestoredSnapshot> RewindBuffer::RestoreExactOrEarlier(core::u64 target_tick, GameHost& host,
                                                                    const SimulationIdentity& expected_identity) {
    return RestoreTo(target_tick, host, expected_identity);
}

bool RewindBuffer::RewindTo(core::u64 tick, GameHost& host) {
    return RestoreTo(tick, host, m_identity).has_value();
}

bool RewindBuffer::StepBack(GameHost& host) {
    FlushPending();
    if (m_entries.size() < 2u) return false;
    const core::u64 prev_tick = m_entries[m_entries.size() - 2u].tick;
    return RewindTo(prev_tick, host);
}

void RewindBuffer::Clear() noexcept {
    ++m_async_epoch;
    m_entries.clear();
    m_total_bytes = 0u;
    if (m_async) {
        std::scoped_lock lock{m_async->mutex};
        for (auto& entry : m_async->completed) {
            entry.failed = true;
            entry.compressed.clear();
        }
    }
}

std::optional<core::u64> RewindBuffer::OldestTick() const noexcept {
    if (m_entries.empty()) return std::nullopt;
    return m_entries.front().tick;
}

std::optional<core::u64> RewindBuffer::LatestTick() const noexcept {
    if (m_entries.empty()) return std::nullopt;
    return m_entries.back().tick;
}

} // namespace sim
