#include <bof3/assets/schema/serde.hpp>
#include <engine/core/hash.hpp>
#include <engine/sim/mod_profile.hpp>

#include "host_internal.hpp"
#include "scene_frame_codec.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace bof3::scene {
namespace {

using bof3::serde::BinaryReader;
using bof3::serde::BinaryWriter;

constexpr u32 kHandoverMagic = 0x4853424Fu; // "OBSH"
constexpr u32 kHandoverLegacyV1 = 1u;
constexpr u32 kHandoverLegacyV2 = 2u;
constexpr u32 kHandoverVersion = 3u;
constexpr usize kMaxHandoverBytes = usize{16} * 1024u * 1024u;
constexpr u32 kMaxSerializedStackDepth = 32u;
constexpr u32 kMaxSceneIdBytes = 256u;
constexpr u32 kMaxFramePayloadBytes = 4u * 1024u * 1024u;
constexpr f64 kClockAlphaGuardEps = 1e-9;

struct ParsedStackFrame {
    Str scene_id{};
    std::vector<byte> payload{};
};

struct HandoverInputLatchState {
    bool present = false;
    u32 prev_buttons = 0u;
    u32 latched_pressed = 0u;
    u32 latched_repeated = 0u;
    u32 repeater_last_held = 0u;
    f64 repeater_hold_timer = 0.0;
    bool repeater_repeating = false;
    u8 clock_mode = 0u;
    f64 clock_alpha = 0.0;
};

struct ParsedHandoverEnvelope {
    save::WorldSnapshot base_snapshot{};
    sim::RngSnapshot battle_rng{};
    bool has_game_rand_snapshot = false;
    bof3::core::GameRandSnapshot game_rand{};
    HandoverInputLatchState input_latch{};
    std::vector<ParsedStackFrame> frames{};
};

void WriteInputLatchState(BinaryWriter& w, u32 prev_buttons, u32 latched_pressed, u32 latched_repeated,
                          const InputRepeater& repeater, const bof3::core::GameClock& clock) {
    w.Scalar(prev_buttons);
    w.Scalar(latched_pressed);
    w.Scalar(latched_repeated);
    w.Scalar(repeater.last_held);
    w.Scalar(repeater.hold_timer);
    w.Scalar(static_cast<u8>(repeater.repeating ? 1u : 0u));
    w.Scalar(static_cast<u8>(clock.Mode()));
    w.Scalar(clock.Alpha());
}

[[nodiscard]] bool ReadInputLatchState(BinaryReader& r, HandoverInputLatchState& out) noexcept {
    u8 rep_flag = 0u;
    if (!r.Scalar(out.prev_buttons) || !r.Scalar(out.latched_pressed) || !r.Scalar(out.latched_repeated) ||
        !r.Scalar(out.repeater_last_held) || !r.Scalar(out.repeater_hold_timer) || !r.Scalar(rep_flag) ||
        !r.Scalar(out.clock_mode) || !r.Scalar(out.clock_alpha)) {
        return false;
    }
    if (!std::isfinite(out.repeater_hold_timer) || out.repeater_hold_timer < 0.0 ||
        out.clock_mode > static_cast<u8>(bof3::core::TickMode::MovieOrFade60Hz) || !std::isfinite(out.clock_alpha) ||
        out.clock_alpha < 0.0 || out.clock_alpha > 1.0) {
        return false;
    }
    out.present = true;
    out.repeater_repeating = (rep_flag != 0u);
    return true;
}

void WriteRngSnapshot(BinaryWriter& w, const sim::RngSnapshot& rng) {
    w.Scalar(static_cast<u8>(rng.mode));
    w.Scalar(rng.lcg_state);
    for (const u64 word : rng.xoshiro_state) w.Scalar(word);
}

[[nodiscard]] bool ReadRngSnapshot(BinaryReader& r, sim::RngSnapshot& out) noexcept {
    u8 mode = 0u;
    if (!r.Scalar(mode) || !r.Scalar(out.lcg_state)) return false;
    out.mode = static_cast<sim::RngMode>(mode);
    for (u64& word : out.xoshiro_state) {
        if (!r.Scalar(word)) return false;
    }
    return true;
}

void WriteGameRandSnapshot(BinaryWriter& w, const bof3::core::GameRandSnapshot& rng) {
    w.Scalar(static_cast<u8>(rng.policy));
    w.Scalar(rng.lcg_seed);
    for (const u64 word : rng.xoshiro_state) w.Scalar(word);
}

[[nodiscard]] bool ReadGameRandSnapshot(BinaryReader& r, bof3::core::GameRandSnapshot& out) noexcept {
    u8 policy = 0u;
    if (!r.Scalar(policy) || policy > static_cast<u8>(bof3::core::RngPolicy::ModernXoshiro) ||
        !r.Scalar(out.lcg_seed)) {
        return false;
    }
    out.policy = static_cast<bof3::core::RngPolicy>(policy);
    for (u64& word : out.xoshiro_state) {
        if (!r.Scalar(word)) return false;
    }
    return true;
}

[[nodiscard]] bool ParseHandoverFrames(BinaryReader& r, const SceneFactory& factory,
                                       std::vector<ParsedStackFrame>& out_frames) {
    u32 frame_count = 0u;
    if (!r.Scalar(frame_count) || frame_count == 0u || frame_count > kMaxSerializedStackDepth) return false;
    out_frames.clear();
    out_frames.reserve(frame_count);
    for (u32 i = 0u; i < frame_count; ++i) {
        Str scene_id{};
        if (!r.String(scene_id, kMaxSceneIdBytes) || scene_id.empty() || !factory.Contains(scene_id)) return false;
        u32 payload_len = 0u;
        if (!r.Scalar(payload_len) || payload_len > kMaxFramePayloadBytes || !r.Require(payload_len)) return false;
        std::vector<byte> payload(payload_len);
        if (!r.Bytes(payload.data(), payload_len)) return false;
        out_frames.push_back(ParsedStackFrame{std::move(scene_id), std::move(payload)});
    }
    return r.ok && r.pos == r.in.size();
}

[[nodiscard]] bool ParseHandoverEnvelope(ByteSpan bytes, const SceneFactory& factory, ParsedHandoverEnvelope& out) {
    if (bytes.size() > kMaxHandoverBytes) return false;
    BinaryReader r{bytes};
    u32 magic = 0u;
    u32 version = 0u;
    u32 body_size = 0u;
    u64 expected_hash = 0u;
    if (!r.Scalar(magic) || magic != kHandoverMagic || !r.Scalar(version) || version < kHandoverLegacyV1 ||
        version > kHandoverVersion || !r.Scalar(body_size) || !r.Scalar(expected_hash) || !r.Require(body_size)) {
        return false;
    }
    const ByteSpan body = r.in.subspan(r.pos, body_size);
    r.pos += body_size;
    if (r.pos != r.in.size() || ::core::Fnv1a64(body) != expected_hash) return false;

    BinaryReader br{body};
    u32 snap_len = 0u;
    if (!br.Scalar(snap_len) || snap_len > kMaxHandoverBytes || !br.Require(snap_len)) return false;
    const ByteSpan snap_bytes = br.in.subspan(br.pos, snap_len);
    br.pos += snap_len;
    const auto parsed_snap = save::DeserializeWorldSnapshot(snap_bytes);
    if (!parsed_snap.has_value()) return false;
    out.base_snapshot = *parsed_snap;

    if (!ReadRngSnapshot(br, out.battle_rng)) return false;
    out.input_latch = {};
    if (version >= kHandoverLegacyV2 && !ReadInputLatchState(br, out.input_latch)) return false;
    out.has_game_rand_snapshot = false;
    out.game_rand = {};
    if (version >= kHandoverVersion) {
        if (!ReadGameRandSnapshot(br, out.game_rand)) return false;
        out.has_game_rand_snapshot = true;
    }
    return ParseHandoverFrames(br, factory, out.frames);
}

[[nodiscard]] bool StageAndValidateHandoverFrames(const SceneFactory& factory, Span<const ParsedStackFrame> frames,
                                                  std::vector<std::unique_ptr<IScene>>& out_created) {
    out_created.clear();
    out_created.reserve(frames.size());
    for (const auto& f : frames) {
        const Opt<bool> builtin_valid = internal::ValidateBuiltinSceneFramePayload(f.scene_id, f.payload);
        if (builtin_valid.has_value() && !*builtin_valid) return false;
        auto scene = factory.Create(f.scene_id);
        if (!scene) return false;
        out_created.push_back(std::move(scene));
    }
    return true;
}

} // namespace

usize SceneHost::Serialize(std::vector<byte>& out_bytes) const {
    out_bytes.clear();
    const usize stack_depth = m_scene_stack.Depth();
    if (stack_depth == 0u || stack_depth > kMaxSerializedStackDepth) return 0u;

    save::WorldSnapshot snap = CaptureSnapshot();
    if (!m_runtime.ModSaves().blobs.empty()) {
        const auto encoded = sim::EncodeModState(m_runtime.ModSaves(), {});
        snap.mod_state_bytes.resize(encoded.size());
        if (!encoded.empty()) std::memcpy(snap.mod_state_bytes.data(), encoded.data(), encoded.size());
    }
    const std::vector<byte> snap_bytes = save::SerializeWorldSnapshot(snap);
    std::vector<byte> body{};
    constexpr usize kSnapshotHeaderReserveBytes = 256u;
    body.reserve(snap_bytes.size() + kSnapshotHeaderReserveBytes);

    BinaryWriter bw{body};
    bw.Scalar(static_cast<u32>(snap_bytes.size()));
    bw.Bytes(ByteSpan{snap_bytes.data(), snap_bytes.size()});
    WriteRngSnapshot(bw, m_battle_rng.SaveState());
    WriteInputLatchState(bw, m_prev_buttons, m_latched_pressed, m_latched_repeated, m_repeater, m_game_clock);
    WriteGameRandSnapshot(bw, m_game_rand.SaveState());

    const u32 depth = static_cast<u32>(stack_depth);
    bw.Scalar(depth);
    std::vector<byte> payload{};
    for (u32 i = 0u; i < depth; ++i) {
        const IScene* frame = m_scene_stack.At(i);
        const StrView sid = frame != nullptr ? frame->SceneId() : StrView{};
        payload.clear();
        if (frame == nullptr || sid.empty() || !frame->SerializeFrame(*this, payload)) return 0u;
        bw.String(sid);
        bw.Scalar(static_cast<u32>(payload.size()));
        bw.Bytes(ByteSpan{payload.data(), payload.size()});
    }

    const u64 checksum = ::core::Fnv1a64(ByteSpan{body.data(), body.size()});
    BinaryWriter ow{out_bytes};
    ow.Scalar(kHandoverMagic);
    ow.Scalar(kHandoverVersion);
    ow.Scalar(static_cast<u32>(body.size()));
    ow.Scalar(checksum);
    ow.Bytes(ByteSpan{body.data(), body.size()});
    return out_bytes.size();
}

bool SceneHost::Deserialize(ByteSpan bytes) {
    const auto maybe_magic = ::core::ReadLe<u32>(bytes, 0u);
    if (!maybe_magic.has_value()) return false;

    if (*maybe_magic == save::kWorldSnapshotMagic) {
        const auto parsed = save::DeserializeWorldSnapshot(bytes);
        if (!parsed.has_value()) return false;
        if (!RestoreSnapshot(*parsed)) return false;
        if (!parsed->mod_state_bytes.empty()) {
            sim::ModSaveStore decoded_saves{};
            std::vector<sim::ModSetting> decoded_settings{};
            const ByteSpan raw{reinterpret_cast<const byte*>(parsed->mod_state_bytes.data()),
                               parsed->mod_state_bytes.size()};
            if (sim::DecodeModState(raw, decoded_saves, decoded_settings)) {
                m_runtime.ModSaves() = std::move(decoded_saves);
                if (m_story_audio->luau_host) m_story_audio->luau_host->RestoreModSaves();
            }
        }
        return true;
    }

    ParsedHandoverEnvelope env{};
    if (!ParseHandoverEnvelope(bytes, m_scene_factory, env)) return false;

    std::vector<std::unique_ptr<IScene>> created{};
    if (!StageAndValidateHandoverFrames(m_scene_factory, env.frames, created)) return false;

    std::vector<byte> rollback_blob{};
    const bool have_rollback = Serialize(rollback_blob) > 0u;

    auto apply_envelope = [&](const ParsedHandoverEnvelope& target,
                              std::vector<std::unique_ptr<IScene>>& scenes) -> bool {
        RestoreBaseWorldState(target.base_snapshot);
        if (!target.base_snapshot.mod_state_bytes.empty()) {
            sim::ModSaveStore decoded_saves{};
            std::vector<sim::ModSetting> decoded_settings{};
            const ByteSpan raw{reinterpret_cast<const byte*>(target.base_snapshot.mod_state_bytes.data()),
                               target.base_snapshot.mod_state_bytes.size()};
            if (sim::DecodeModState(raw, decoded_saves, decoded_settings)) {
                m_runtime.ModSaves() = std::move(decoded_saves);
                if (m_story_audio->luau_host) m_story_audio->luau_host->RestoreModSaves();
            }
        }
        m_scene_stack.Clear(*this);
        for (usize i = 0u; i < scenes.size(); ++i) {
            if (!m_scene_stack.Push(*this, std::move(scenes[i]))) return false;
            if (!m_scene_stack.Top()->DeserializeFrame(*this, target.frames[i].payload)) return false;
        }
        m_battle_rng.RestoreState(target.battle_rng);
        if (target.has_game_rand_snapshot) {
            m_game_rand.RestoreState(target.game_rand);
        } else {
            m_game_rand.SetPolicy(static_cast<bof3::core::RngPolicy>(target.base_snapshot.rng.rng_mode));
            m_game_rand.Reseed(target.base_snapshot.rng.retail_seed);
        }
        if (target.input_latch.present) {
            m_prev_buttons = target.input_latch.prev_buttons;
            m_latched_pressed = target.input_latch.latched_pressed;
            m_latched_repeated = target.input_latch.latched_repeated;
            m_repeater.last_held = target.input_latch.repeater_last_held;
            m_repeater.hold_timer = target.input_latch.repeater_hold_timer;
            m_repeater.repeating = target.input_latch.repeater_repeating;
            m_game_clock.Reset();
            m_game_clock.SetMode(static_cast<bof3::core::TickMode>(target.input_latch.clock_mode));
            if (target.input_latch.clock_alpha > 0.0 && target.input_latch.clock_alpha < 1.0 - kClockAlphaGuardEps) {
                (void)m_game_clock.Accumulate(target.input_latch.clock_alpha * m_game_clock.FixedDt());
            }
        }
        SyncScenarioFlagsFromBank();
        return true;
    };

    if (!apply_envelope(env, created)) {
        if (have_rollback) {
            ParsedHandoverEnvelope rb_env{};
            std::vector<std::unique_ptr<IScene>> rb_scenes{};
            if (ParseHandoverEnvelope(rollback_blob, m_scene_factory, rb_env) &&
                StageAndValidateHandoverFrames(m_scene_factory, rb_env.frames, rb_scenes)) {
                (void)apply_envelope(rb_env, rb_scenes);
            }
        }
        return false;
    }
    return true;
}

} // namespace bof3::scene
