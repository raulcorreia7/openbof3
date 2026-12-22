#include <engine/sim/replay.hpp>

#include <doctest/doctest.h>
#include <utility>

namespace {

using engine::sim::byte;
using engine::sim::ByteSpan;
using engine::sim::decode_replay;
using engine::sim::encode_replay;
using engine::sim::HostInputConfirm;
using engine::sim::HostInputLeft;
using engine::sim::HostInputRight;
using engine::sim::InputSnapshot;
using engine::sim::kReplayFormatVersion;
using engine::sim::kReplayMagic;
using engine::sim::ReplayCommandEvent;
using engine::sim::ReplayDesyncReport;
using engine::sim::ReplayError;
using engine::sim::ReplayEventKind;
using engine::sim::ReplayInputEvent;
using engine::sim::ReplayMode;
using engine::sim::ReplayModEntry;
using engine::sim::ReplayRecording;
using engine::sim::ReplaySession;
using engine::sim::ReplaySessionHeader;
using engine::sim::ReplaySettingEntry;
using engine::sim::ReplayStateHashEvent;
using engine::sim::ReplayToggleEvent;
using engine::sim::u8;
using engine::sim::usize;

ReplaySessionHeader make_base_header() {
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
    const auto base = make_base_header();
    const auto base_digest = base.compute_mod_stack_sha256();
    CHECK(base_digest.size() == 64u);

    auto reordered = make_base_header();
    std::swap(reordered.mod_stack[0], reordered.mod_stack[1]);
    CHECK(reordered.compute_mod_stack_sha256() != base_digest);

    auto version_changed = make_base_header();
    version_changed.mod_stack[0].version = "1.2.1";
    CHECK(version_changed.compute_mod_stack_sha256() != base_digest);

    auto enabled_flipped = make_base_header();
    enabled_flipped.mod_stack[1].enabled = false;
    CHECK(enabled_flipped.compute_mod_stack_sha256() != base_digest);

    auto hash_changed = make_base_header();
    hash_changed.mod_stack[0].sha256_hex = "cccc";
    CHECK(hash_changed.compute_mod_stack_sha256() != base_digest);

    ReplaySession rec{};
    REQUIRE(rec.begin_recording(base).has_value());
    auto recording = rec.finish_recording();
    REQUIRE(recording.has_value());

    ReplaySession play{};
    for (const auto& bad_env : {reordered, version_changed, enabled_flipped, hash_changed}) {
        const auto res = play.begin_playback(*recording, bad_env);
        REQUIRE(!res.has_value());
        CHECK(res.error() == ReplayError::ModStackMismatch);
        CHECK(play.mode() == ReplayMode::Idle);
    }
}

TEST_CASE("replay: settings canonical order independence and mismatch") {
    const auto base = make_base_header();
    auto reversed = make_base_header();
    std::swap(reversed.settings[0], reversed.settings[1]);
    CHECK(base.compute_envelope_sha256() == reversed.compute_envelope_sha256());

    ReplaySession rec{};
    REQUIRE(rec.begin_recording(base).has_value());
    auto recording = rec.finish_recording();
    REQUIRE(recording.has_value());

    ReplaySession play{};
    REQUIRE(play.begin_playback(*recording, reversed).has_value());
    CHECK(play.mode() == ReplayMode::Playing);
    play.reset();

    auto changed = make_base_header();
    changed.settings[0].value = "normal";
    const auto res = play.begin_playback(*recording, changed);
    REQUIRE(!res.has_value());
    CHECK(res.error() == ReplayError::SettingsMismatch);
}

TEST_CASE("replay: header envelope mismatch detection") {
    const auto base = make_base_header();
    ReplaySession rec{};
    REQUIRE(rec.begin_recording(base).has_value());
    auto recording = rec.finish_recording();
    REQUIRE(recording.has_value());

    ReplaySession play{};

    auto bad_game = make_base_header();
    bad_game.game_id = "other_game";
    CHECK(play.begin_playback(*recording, bad_game).error() == ReplayError::EnvelopeMismatch);

    auto bad_content = make_base_header();
    bad_content.content_hash = "deadbeef";
    CHECK(play.begin_playback(*recording, bad_content).error() == ReplayError::EnvelopeMismatch);

    auto bad_seed = make_base_header();
    bad_seed.rng_seed += 1u;
    CHECK(play.begin_playback(*recording, bad_seed).error() == ReplayError::EnvelopeMismatch);

    auto bad_tick = make_base_header();
    bad_tick.tick_rate_num = 120u;
    CHECK(play.begin_playback(*recording, bad_tick).error() == ReplayError::EnvelopeMismatch);
}

TEST_CASE("replay: monotonic frames and ordered mid-run events") {
    ReplaySession rec{};
    REQUIRE(rec.begin_recording(make_base_header()).has_value());
    CHECK(rec.mode() == ReplayMode::Recording);

    REQUIRE(rec.record_input(10u, InputSnapshot{HostInputRight, HostInputRight, 1.0f, 0.0f}).has_value());
    REQUIRE(rec.record_toggle(10u, "show_fps", "1").has_value());
    REQUIRE(rec.record_command(10u, "grant_item", "potion:2").has_value());
    REQUIRE(rec.record_state_hash(30u, 0x1122334455667788u).has_value());

    const auto bad = rec.record_input(9u, InputSnapshot{HostInputLeft, 0u, -1.0f, 0.0f});
    REQUIRE(!bad.has_value());
    CHECK(bad.error() == ReplayError::NonMonotonicFrame);

    auto recording = rec.finish_recording();
    REQUIRE(recording.has_value());
    CHECK(rec.mode() == ReplayMode::Idle);

    ReplaySession play{};
    REQUIRE(play.begin_playback(*recording, make_base_header()).has_value());
    const auto f10 = play.events_for_frame(10u);
    REQUIRE(f10.size() == 3u);
    CHECK(f10[0].kind() == ReplayEventKind::Input);
    CHECK(f10[1].kind() == ReplayEventKind::ToggleSetting);
    CHECK(f10[2].kind() == ReplayEventKind::Command);
    CHECK(std::get<ReplayToggleEvent>(f10[1].payload).key == "show_fps");
    CHECK(std::get<ReplayToggleEvent>(f10[1].payload).value == "1");
    CHECK(std::get<ReplayCommandEvent>(f10[2].payload).command == "grant_item");
    CHECK(std::get<ReplayCommandEvent>(f10[2].payload).payload == "potion:2");
    CHECK(play.events_for_frame(11u).empty());

    // Manual non-monotonic recording rejected on playback too.
    ReplayRecording unsorted = *recording;
    unsorted.events.push_back(unsorted.events.front());
    unsorted.events.back().frame = 5u;
    play.reset();
    CHECK(play.begin_playback(unsorted, make_base_header()).error() == ReplayError::NonMonotonicFrame);
}

TEST_CASE("replay: checkpoint cadence and desync detection") {
    ReplaySession rec{};
    REQUIRE(rec.begin_recording(make_base_header()).has_value());
    CHECK(rec.should_checkpoint(0u));
    CHECK(!rec.should_checkpoint(15u));
    CHECK(rec.should_checkpoint(30u));
    CHECK(rec.should_checkpoint(60u));
    REQUIRE(rec.record_state_hash(30u, 0xAAAAu).has_value());
    REQUIRE(rec.record_state_hash(60u, 0xBBBBu).has_value());
    auto recording = rec.finish_recording();
    REQUIRE(recording.has_value());

    ReplaySession play{};
    REQUIRE(play.begin_playback(*recording, make_base_header()).has_value());
    CHECK(play.verify_state_hash(15u, 0x9999u).has_value());
    CHECK(play.verify_state_hash(30u, 0xAAAAu).has_value());
    CHECK(play.mode() == ReplayMode::Playing);
    CHECK(!play.last_desync().has_value());

    const auto mismatch = play.verify_state_hash(60u, 0xCCCCu);
    REQUIRE(!mismatch.has_value());
    const ReplayDesyncReport expected_report{.frame = 60u, .expected_hash = 0xBBBBu, .actual_hash = 0xCCCCu};
    CHECK(mismatch.error() == expected_report);
    CHECK(play.mode() == ReplayMode::Desynced);
    REQUIRE(play.last_desync().has_value());
    CHECK(*play.last_desync() == expected_report);
}

TEST_CASE("replay: binary OBRP round-trip and corruption rejection") {
    ReplaySession rec{};
    REQUIRE(rec.begin_recording(make_base_header()).has_value());
    REQUIRE(rec.record_input(0u, InputSnapshot{HostInputConfirm, HostInputConfirm, 0.25f, -0.5f}).has_value());
    REQUIRE(rec.record_toggle(12u, "hard_mode", "true").has_value());
    REQUIRE(rec.record_command(24u, "spawn", "crate").has_value());
    REQUIRE(rec.record_state_hash(30u, 0xDEADBEEFCAFEBABEu).has_value());
    auto recording = rec.finish_recording();
    REQUIRE(recording.has_value());

    const auto encoded = encode_replay(*recording);
    REQUIRE(encoded.has_value());
    REQUIRE(encoded->size() > 16u);
    for (usize i = 0u; i < kReplayMagic.size(); ++i) {
        CHECK(static_cast<u8>((*encoded)[i]) == kReplayMagic[i]);
    }

    const auto decoded = decode_replay(ByteSpan{encoded->data(), encoded->size()});
    REQUIRE(decoded.has_value());
    CHECK(decoded->header.compute_envelope_sha256() == recording->header.compute_envelope_sha256());
    CHECK(decoded->header.mod_stack == recording->header.mod_stack);
    REQUIRE(decoded->events.size() == 4u);
    const auto& input_ev = std::get<ReplayInputEvent>(decoded->events[0].payload);
    CHECK(input_ev.input.held_mask == HostInputConfirm);
    CHECK(input_ev.input.pressed_mask == HostInputConfirm);
    CHECK(input_ev.input.move_x == doctest::Approx(0.25f));
    CHECK(input_ev.input.move_y == doctest::Approx(-0.5f));
    CHECK(std::get<ReplayStateHashEvent>(decoded->events[3].payload).state_hash == 0xDEADBEEFCAFEBABEu);

    CHECK(decode_replay(ByteSpan{encoded->data(), 4u}).error() == ReplayError::Truncated);

    auto bad_magic = *encoded;
    bad_magic[0] = byte{'X'};
    CHECK(decode_replay(ByteSpan{bad_magic.data(), bad_magic.size()}).error() == ReplayError::BadMagic);

    auto bad_version = *encoded;
    bad_version[4] = byte{99u};
    CHECK(decode_replay(ByteSpan{bad_version.data(), bad_version.size()}).error() == ReplayError::UnsupportedVersion);

    auto flipped = *encoded;
    flipped[flipped.size() / 2u] ^= byte{0x01u};
    CHECK(decode_replay(ByteSpan{flipped.data(), flipped.size()}).error() == ReplayError::ChecksumMismatch);
}

} // namespace
