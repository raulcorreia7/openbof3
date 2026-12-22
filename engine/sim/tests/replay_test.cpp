#include <engine/sim/replay.hpp>

#include <doctest/doctest.h>
#include <utility>

namespace {

using sim::byte;
using sim::ByteSpan;
using sim::DecodeReplay;
using sim::EncodeReplay;
using sim::HostInputConfirm;
using sim::HostInputLeft;
using sim::HostInputRight;
using sim::InputSnapshot;
using sim::kReplayFormatVersion;
using sim::kReplayMagic;
using sim::ReplayCommandEvent;
using sim::ReplayDesyncReport;
using sim::ReplayError;
using sim::ReplayEventKind;
using sim::ReplayInputEvent;
using sim::ReplayMode;
using sim::ReplayModEntry;
using sim::ReplayRecording;
using sim::ReplaySession;
using sim::ReplaySessionHeader;
using sim::ReplaySettingEntry;
using sim::ReplayStateHashEvent;
using sim::ReplayToggleEvent;
using sim::u8;
using sim::usize;

ReplaySessionHeader MakeBaseHeader() {
    ReplaySessionHeader header{};
    header.format_version = kReplayFormatVersion;
    header.game_id = "sample_game";
    header.content_hash = "0123456789abcdef";
    header.rng_seed = 0xC0FFEE123456789Au;
    header.tick_rate_num = 60u;
    header.tick_rate_den = 1u;
    header.checkpoint_interval_frames = 30u;
    header.settings = {
        ReplaySettingEntry{.key = "difficulty", .value = "hard"},
        ReplaySettingEntry{.key = "audio_mode", .value = "stereo"},
    };
    header.mod_stack = {
        ReplayModEntry{.id = "core_balance", .version = "1.2.0", .sha256_hex = "aaaa", .enabled = true},
        ReplayModEntry{.id = "ui_compact", .version = "0.9.1", .sha256_hex = "bbbb", .enabled = true},
    };
    return header;
}

TEST_CASE("replay: ordered mod stack sha256 sensitivity") {
    const auto base = MakeBaseHeader();
    const auto base_digest = base.ComputeModStackSha256();
    CHECK(base_digest.size() == 64u);

    auto reordered = MakeBaseHeader();
    std::swap(reordered.mod_stack[0], reordered.mod_stack[1]);
    CHECK(reordered.ComputeModStackSha256() != base_digest);

    auto version_changed = MakeBaseHeader();
    version_changed.mod_stack[0].version = "1.2.1";
    CHECK(version_changed.ComputeModStackSha256() != base_digest);

    auto enabled_flipped = MakeBaseHeader();
    enabled_flipped.mod_stack[1].enabled = false;
    CHECK(enabled_flipped.ComputeModStackSha256() != base_digest);

    auto hash_changed = MakeBaseHeader();
    hash_changed.mod_stack[0].sha256_hex = "cccc";
    CHECK(hash_changed.ComputeModStackSha256() != base_digest);

    ReplaySession rec{};
    REQUIRE(rec.BeginRecording(base).has_value());
    auto recording = rec.FinishRecording();
    REQUIRE(recording.has_value());

    ReplaySession play{};
    for (const auto& bad_env : {reordered, version_changed, enabled_flipped, hash_changed}) {
        const auto res = play.BeginPlayback(*recording, bad_env);
        REQUIRE(!res.has_value());
        CHECK(res.error() == ReplayError::ModStackMismatch);
        CHECK(play.Mode() == ReplayMode::Idle);
    }
}

TEST_CASE("replay: settings canonical order independence and mismatch") {
    const auto base = MakeBaseHeader();
    auto reversed = MakeBaseHeader();
    std::swap(reversed.settings[0], reversed.settings[1]);
    CHECK(base.ComputeEnvelopeSha256() == reversed.ComputeEnvelopeSha256());

    ReplaySession rec{};
    REQUIRE(rec.BeginRecording(base).has_value());
    auto recording = rec.FinishRecording();
    REQUIRE(recording.has_value());

    ReplaySession play{};
    REQUIRE(play.BeginPlayback(*recording, reversed).has_value());
    CHECK(play.Mode() == ReplayMode::Playing);
    play.Reset();

    auto changed = MakeBaseHeader();
    changed.settings[0].value = "normal";
    const auto res = play.BeginPlayback(*recording, changed);
    REQUIRE(!res.has_value());
    CHECK(res.error() == ReplayError::SettingsMismatch);
}

TEST_CASE("replay: header envelope mismatch detection") {
    const auto base = MakeBaseHeader();
    ReplaySession rec{};
    REQUIRE(rec.BeginRecording(base).has_value());
    auto recording = rec.FinishRecording();
    REQUIRE(recording.has_value());

    ReplaySession play{};

    auto bad_game = MakeBaseHeader();
    bad_game.game_id = "other_game";
    CHECK(play.BeginPlayback(*recording, bad_game).error() == ReplayError::EnvelopeMismatch);

    auto bad_content = MakeBaseHeader();
    bad_content.content_hash = "deadbeef";
    CHECK(play.BeginPlayback(*recording, bad_content).error() == ReplayError::EnvelopeMismatch);

    auto bad_seed = MakeBaseHeader();
    bad_seed.rng_seed += 1u;
    CHECK(play.BeginPlayback(*recording, bad_seed).error() == ReplayError::EnvelopeMismatch);

    auto bad_tick = MakeBaseHeader();
    bad_tick.tick_rate_num = 120u;
    CHECK(play.BeginPlayback(*recording, bad_tick).error() == ReplayError::EnvelopeMismatch);
}

TEST_CASE("replay: monotonic frames and ordered mid-run events") {
    ReplaySession rec{};
    REQUIRE(rec.BeginRecording(MakeBaseHeader()).has_value());
    CHECK(rec.Mode() == ReplayMode::Recording);

    REQUIRE(rec.RecordInput(10u, InputSnapshot{HostInputRight, HostInputRight, 1.0f, 0.0f}).has_value());
    REQUIRE(rec.RecordToggle(10u, "show_fps", "1").has_value());
    REQUIRE(rec.RecordCommand(10u, "grant_item", "potion:2").has_value());
    REQUIRE(rec.RecordStateHash(30u, 0x1122334455667788u).has_value());

    const auto bad = rec.RecordInput(9u, InputSnapshot{HostInputLeft, 0u, -1.0f, 0.0f});
    REQUIRE(!bad.has_value());
    CHECK(bad.error() == ReplayError::NonMonotonicFrame);

    auto recording = rec.FinishRecording();
    REQUIRE(recording.has_value());
    CHECK(rec.Mode() == ReplayMode::Idle);

    ReplaySession play{};
    REQUIRE(play.BeginPlayback(*recording, MakeBaseHeader()).has_value());
    const auto f10 = play.EventsForFrame(10u);
    REQUIRE(f10.size() == 3u);
    CHECK(f10[0].Kind() == ReplayEventKind::Input);
    CHECK(f10[1].Kind() == ReplayEventKind::ToggleSetting);
    CHECK(f10[2].Kind() == ReplayEventKind::Command);
    CHECK(std::get<ReplayToggleEvent>(f10[1].payload).key == "show_fps");
    CHECK(std::get<ReplayToggleEvent>(f10[1].payload).value == "1");
    CHECK(std::get<ReplayCommandEvent>(f10[2].payload).command == "grant_item");
    CHECK(std::get<ReplayCommandEvent>(f10[2].payload).payload == "potion:2");
    CHECK(play.EventsForFrame(11u).empty());

    // Manual non-monotonic recording rejected on playback too.
    ReplayRecording unsorted = *recording;
    unsorted.events.push_back(unsorted.events.front());
    unsorted.events.back().frame = 5u;
    play.Reset();
    CHECK(play.BeginPlayback(unsorted, MakeBaseHeader()).error() == ReplayError::NonMonotonicFrame);
}

TEST_CASE("replay: checkpoint cadence and desync detection") {
    ReplaySession rec{};
    REQUIRE(rec.BeginRecording(MakeBaseHeader()).has_value());
    CHECK(rec.ShouldCheckpoint(0u));
    CHECK(!rec.ShouldCheckpoint(15u));
    CHECK(rec.ShouldCheckpoint(30u));
    CHECK(rec.ShouldCheckpoint(60u));
    REQUIRE(rec.RecordStateHash(30u, 0xAAAAu).has_value());
    REQUIRE(rec.RecordStateHash(60u, 0xBBBBu).has_value());
    auto recording = rec.FinishRecording();
    REQUIRE(recording.has_value());

    ReplaySession play{};
    REQUIRE(play.BeginPlayback(*recording, MakeBaseHeader()).has_value());
    CHECK(play.VerifyStateHash(15u, 0x9999u).has_value());
    CHECK(play.VerifyStateHash(30u, 0xAAAAu).has_value());
    CHECK(play.Mode() == ReplayMode::Playing);
    CHECK(!play.LastDesync().has_value());

    const auto mismatch = play.VerifyStateHash(60u, 0xCCCCu);
    REQUIRE(!mismatch.has_value());
    const ReplayDesyncReport expected_report{.frame = 60u, .expected_hash = 0xBBBBu, .actual_hash = 0xCCCCu};
    CHECK(mismatch.error() == expected_report);
    CHECK(play.Mode() == ReplayMode::Desynced);
    REQUIRE(play.LastDesync().has_value());
    CHECK(*play.LastDesync() == expected_report);
}

TEST_CASE("replay: binary OBRP round-trip and corruption rejection") {
    ReplaySession rec{};
    REQUIRE(rec.BeginRecording(MakeBaseHeader()).has_value());
    REQUIRE(rec.RecordInput(0u, InputSnapshot{HostInputConfirm, HostInputConfirm, 0.25f, -0.5f}).has_value());
    REQUIRE(rec.RecordToggle(12u, "hard_mode", "true").has_value());
    REQUIRE(rec.RecordCommand(24u, "spawn", "crate").has_value());
    REQUIRE(rec.RecordStateHash(30u, 0xDEADBEEFCAFEBABEu).has_value());
    auto recording = rec.FinishRecording();
    REQUIRE(recording.has_value());

    const auto encoded = EncodeReplay(*recording);
    REQUIRE(encoded.has_value());
    REQUIRE(encoded->size() > 16u);
    for (usize i = 0u; i < kReplayMagic.size(); ++i) {
        CHECK(static_cast<u8>((*encoded)[i]) == kReplayMagic[i]);
    }

    const auto decoded = DecodeReplay(ByteSpan{encoded->data(), encoded->size()});
    REQUIRE(decoded.has_value());
    CHECK(decoded->header.ComputeEnvelopeSha256() == recording->header.ComputeEnvelopeSha256());
    CHECK(decoded->header.mod_stack == recording->header.mod_stack);
    REQUIRE(decoded->events.size() == 4u);
    const auto& input_ev = std::get<ReplayInputEvent>(decoded->events[0].payload);
    CHECK(input_ev.input.held_mask == HostInputConfirm);
    CHECK(input_ev.input.pressed_mask == HostInputConfirm);
    CHECK(input_ev.input.move_x == doctest::Approx(0.25f));
    CHECK(input_ev.input.move_y == doctest::Approx(-0.5f));
    CHECK(std::get<ReplayStateHashEvent>(decoded->events[3].payload).state_hash == 0xDEADBEEFCAFEBABEu);

    CHECK(DecodeReplay(ByteSpan{encoded->data(), 4u}).error() == ReplayError::Truncated);

    auto bad_magic = *encoded;
    bad_magic[0] = byte{'X'};
    CHECK(DecodeReplay(ByteSpan{bad_magic.data(), bad_magic.size()}).error() == ReplayError::BadMagic);

    auto bad_version = *encoded;
    bad_version[4] = byte{99u};
    CHECK(DecodeReplay(ByteSpan{bad_version.data(), bad_version.size()}).error() == ReplayError::UnsupportedVersion);

    auto flipped = *encoded;
    flipped[flipped.size() / 2u] ^= byte{0x01u};
    CHECK(DecodeReplay(ByteSpan{flipped.data(), flipped.size()}).error() == ReplayError::ChecksumMismatch);
}

} // namespace
