#include <bof3/media/media.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <vector>

using namespace bof3::media;
using namespace core;

namespace {

constexpr usize kTestReverbFrames = 512u;
constexpr usize kTestRenderFrames = 1024u;
constexpr u32 kHostSampleRate48k = 48000u;
constexpr u32 kVoice0 = 0u;
constexpr u32 kSampleRamAddr = 0x1000u;
constexpr i16 kFullVol = 0x3FFFu;
constexpr u16 kFastAttackAdsr1 = 0x00FFu;
constexpr u16 kFastReleaseAdsr2 = 0x001Fu;

void WriteLe16(u8* dst, u16 v) noexcept {
    dst[0] = static_cast<u8>(v & 0xFFu);
    dst[1] = static_cast<u8>(v >> 8u);
}

void WriteLe32(u8* dst, u32 v) noexcept {
    dst[0] = static_cast<u8>(v & 0xFFu);
    dst[1] = static_cast<u8>((v >> 8u) & 0xFFu);
    dst[2] = static_cast<u8>((v >> 16u) & 0xFFu);
    dst[3] = static_cast<u8>((v >> 24u) & 0xFFu);
}

// Builds a looping 16-byte ADPCM pulse block with strong signal energy.
std::array<u8, kAdpcmBlockBytes> MakePulseAdpcmBlock(u8 filter_shift, u8 flags) {
    std::array<u8, kAdpcmBlockBytes> blk{};
    blk[0] = filter_shift;
    blk[1] = flags;
    for (usize i = 0u; i < 14u; ++i) {
        blk[2u + i] = ((i & 1u) == 0u) ? 0x77u : 0x99u;
    }
    return blk;
}

std::array<u8, kStrSectorBytes> MakeSyntheticXaAudioSector() {
    std::array<u8, kStrSectorBytes> sec{};
    // Subheader: file=1, channel=1, submode=0x24 (realtime|audio), coding=0x01 (stereo 37.8kHz 4-bit)
    sec[0] = 1u;
    sec[1] = 1u;
    sec[2] = 0x24u;
    sec[3] = 0x01u;
    std::memcpy(sec.data() + 4u, sec.data(), 4u);
    // Fill sound group 0 with non-zero 4-bit ADPCM nibbles.
    sec[8u + 4u] = 0x02u;
    sec[8u + 5u] = 0x02u;
    for (usize s = 0u; s < 28u; ++s) {
        sec[8u + 16u + s * 4u] = 0x75u;
    }
    return sec;
}

std::array<u8, kStrSectorBytes> MakeSyntheticStrVideoSector(u32 frame_num, u16 width, u16 height) {
    std::array<u8, kStrSectorBytes> sec{};
    // Subheader: file=1, channel=1, submode=0x02 (video), coding=0
    sec[0] = 1u;
    sec[1] = 1u;
    sec[2] = 0x02u;
    sec[3] = 0x00u;
    std::memcpy(sec.data() + 4u, sec.data(), 4u);

    u8* data = sec.data() + 8u;
    WriteLe32(data + 0u, kStrSectorMagic);
    WriteLe16(data + 4u, 0u); // chunk index 0
    WriteLe16(data + 6u, 1u); // total chunks = 1
    WriteLe32(data + 8u, frame_num);
    constexpr u32 kPayloadBytes = 64u;
    WriteLe32(data + 12u, kPayloadBytes);
    WriteLe16(data + 16u, width);
    WriteLe16(data + 18u, height);
    WriteLe16(data + 20u, 1u); // qscale
    WriteLe16(data + 22u, kStrFrameMagic);
    WriteLe16(data + 26u, 2u); // version 2

    // MDEC frame bitstream header (8 bytes) + DC-only macroblock words (non-zero Y luma).
    u8* bs = data + kStrVideoHeaderBytes;
    WriteLe16(bs + 0u, 16u);
    WriteLe16(bs + 2u, kStrFrameMagic);
    WriteLe16(bs + 4u, 1u); // qscale
    WriteLe16(bs + 6u, 2u); // version 2
    // Pack 16-bit words with non-zero 10-bit DC + EOB ('10') patterns so pixels are non-black.
    for (usize w = 4u; w < kPayloadBytes / 2u; ++w) {
        WriteLe16(bs + w * 2u, 0x24A8u);
    }
    return sec;
}

} // namespace

TEST_CASE("bof3::media DecodeAdpcmBlock enforces bit-exact filter>4->0 and shift>12->9 clamping") {
    // Filter 7 (>4) must behave identically to filter 0; shift 15 (>12) must behave identically to shift 9.
    auto invalid_hdr_block = MakePulseAdpcmBlock(0x7Fu, 0u);
    auto clamped_hdr_block = MakePulseAdpcmBlock(0x09u, 0u);

    i16 p1_a = 1234;
    i16 p2_a = -567;
    i16 p1_b = 1234;
    i16 p2_b = -567;
    std::array<i16, kAdpcmBlockSamples> out_a{};
    std::array<i16, kAdpcmBlockSamples> out_b{};

    DecodeAdpcmBlock(invalid_hdr_block.data(), p1_a, p2_a, out_a.data());
    DecodeAdpcmBlock(clamped_hdr_block.data(), p1_b, p2_b, out_b.data());

    CHECK(p1_a == p1_b);
    CHECK(p2_a == p2_b);
    CHECK(out_a == out_b);

    // Non-zero output check on valid filter 2, shift 2.
    auto valid_blk = MakePulseAdpcmBlock(0x22u, 0u);
    i16 h1 = 0;
    i16 h2 = 0;
    std::array<i16, kAdpcmBlockSamples> decoded{};
    DecodeAdpcmBlock(valid_blk.data(), h1, h2, decoded.data());
    const bool any_nonzero = std::ranges::any_of(decoded, [](i16 s) { return s != 0; });
    CHECK(any_nonzero);
}

TEST_CASE("bof3::media ReverbFirDot20Simd has 0-LSB parity with ReverbFirDot20Scalar") {
    std::array<i16, kReverbFirTapCount> vec{};
    for (usize i = 0u; i < kReverbFirTapCount; ++i) {
        vec[i] = static_cast<i16>((static_cast<i32>(i) * 1973 - 15000) * ((i & 1u) != 0u ? -1 : 1));
    }
    CHECK(ReverbFirDot20Simd(vec.data()) == ReverbFirDot20Scalar(vec.data()));

    // Extremum test (near int16 limits).
    vec.fill(32000);
    CHECK(ReverbFirDot20Simd(vec.data()) == ReverbFirDot20Scalar(vec.data()));
    vec.fill(-32000);
    CHECK(ReverbFirDot20Simd(vec.data()) == ReverbFirDot20Scalar(vec.data()));
}

TEST_CASE("bof3::media SPUSynth hardware reverb achieves 0-LSB parity across all 10 PS1 presets") {
    std::vector<i16> in_l(kTestReverbFrames, 0);
    std::vector<i16> in_r(kTestReverbFrames, 0);
    for (usize i = 0u; i < kTestReverbFrames; ++i) {
        const f64 phase = static_cast<f64>(i) * 0.13;
        in_l[i] = static_cast<i16>(std::sin(phase) * 16000.0);
        in_r[i] = static_cast<i16>(std::cos(phase * 1.3) * 14000.0);
    }

    for (usize p = 0u; p < kReverbPresetCount; ++p) {
        const auto preset = static_cast<ReverbPreset>(p);
        SPUSynth ref_spu;
        SPUSynth prod_spu;
        ref_spu.SetReverbPreset(preset);
        prod_spu.SetReverbPreset(preset);
        ref_spu.SetReverbMasterEnable(true);
        prod_spu.SetReverbMasterEnable(true);

        std::vector<i32> ref_l(kTestReverbFrames, 0);
        std::vector<i32> ref_r(kTestReverbFrames, 0);
        std::vector<i32> prod_l(kTestReverbFrames, 0);
        std::vector<i32> prod_r(kTestReverbFrames, 0);

        ref_spu.ProcessHardwareReverbBlockReference(in_l.data(), in_r.data(), ref_l.data(), ref_r.data(),
                                                    static_cast<u32>(kTestReverbFrames));
        prod_spu.ProcessHardwareReverbBlock(in_l.data(), in_r.data(), prod_l.data(), prod_r.data(),
                                            static_cast<u32>(kTestReverbFrames));

        i32 max_abs_diff = 0;
        for (usize i = 0u; i < kTestReverbFrames; ++i) {
            max_abs_diff = std::max(max_abs_diff, std::abs(ref_l[i] - prod_l[i]));
            max_abs_diff = std::max(max_abs_diff, std::abs(ref_r[i] - prod_r[i]));
        }
        CAPTURE(p);
        CHECK(max_abs_diff == 0);
    }
}

TEST_CASE("bof3::media SPUSynth EON 24-bit wet/dry routing and lazy StudioHd FDN reverb") {
    const auto block = MakePulseAdpcmBlock(0x11u, 0x06u); // loop start + repeat
    auto measure_tail_energy = [&](u32 eon_mask, ReverbQuality quality) -> i64 {
        SPUSynth spu;
        spu.UploadRam(kSampleRamAddr, std::as_bytes(std::span<const u8>{block}));
        spu.SetMainVolume(kFullVol, kFullVol);
        spu.SetReverbVolume(kFullVol, kFullVol);
        spu.SetReverbPreset(ReverbPreset::Hall);
        spu.SetReverbMasterEnable(true);
        spu.SetReverbQuality(quality);
        spu.SetEonMask(eon_mask);
        if (quality == ReverbQuality::Hardware) CHECK_FALSE(spu.HasStudioHdAllocated());
        if (quality == ReverbQuality::StudioHd) CHECK(spu.HasStudioHdAllocated());

        VoiceParams vp{};
        vp.start_addr = kSampleRamAddr;
        vp.loop_addr = kSampleRamAddr;
        vp.pitch = 0x1000u;
        vp.vol_left = kFullVol;
        vp.vol_right = kFullVol;
        vp.adsr1 = kFastAttackAdsr1;
        vp.adsr2 = kFastReleaseAdsr2;
        spu.KeyOn(kVoice0, vp);

        std::vector<i16> pcm(kTestRenderFrames * 2u, 0);
        spu.RenderStereoI16(pcm.data(), static_cast<u32>(kTestRenderFrames));
        spu.KeyOff(kVoice0);
        // Drain release envelope.
        spu.RenderStereoI16(pcm.data(), static_cast<u32>(kTestRenderFrames));
        // Measure wet reverb tail after dry voice is silent.
        spu.RenderStereoI16(pcm.data(), static_cast<u32>(kTestRenderFrames));
        i64 energy = 0;
        for (i16 s : pcm) energy += std::abs(static_cast<i32>(s));
        return energy;
    };

    const i64 dry_tail = measure_tail_energy(0u, ReverbQuality::Hardware);
    const i64 wet_hw_tail = measure_tail_energy(1u << kVoice0, ReverbQuality::Hardware);
    const i64 wet_hd_tail = measure_tail_energy(1u << kVoice0, ReverbQuality::StudioHd);

    CHECK(dry_tail == 0);
    CHECK(wet_hw_tail > 0);
    CHECK(wet_hd_tail > 0);
}

TEST_CASE("bof3::media SPUSynth live SEP sequencer, XA ring buffer, and AudioSynthNode callback") {
    SPUSynth spu;
    const auto block = MakePulseAdpcmBlock(0x12u, 0x06u);
    spu.UploadRam(kSampleRamAddr, std::as_bytes(std::span<const u8>{block}));

    SepProgramBank bank{};
    bank.programs[0].sample_addr = kSampleRamAddr;
    bank.programs[0].loop_addr = kSampleRamAddr;
    bank.programs[0].adsr1 = kFastAttackAdsr1;
    bank.programs[0].adsr2 = kFastReleaseAdsr2;
    bank.programs[0].valid = true;

    // Delta=0 NoteOn ch0 note 60 vel 127, Delta=24 NoteOff ch0, Delta=0 EndOfTrack
    const std::array<u8, 12> score = {0x00u, 0x90u, 60u, 127u, 24u, 0x80u, 60u, 0u, 0x00u, 0xFFu, 0x2Fu, 0x00u};
    spu.LoadSepTrack(std::as_bytes(std::span<const u8>{score}), 48u, 500000u, bank);
    spu.StartSequencer(false);
    CHECK(spu.IsSequencerPlaying());

    // Also push a streaming XA audio sector.
    const auto xa_sector = MakeSyntheticXaAudioSector();
    CHECK(spu.PushXaSector(std::as_bytes(std::span<const u8>{xa_sector})));
    CHECK(spu.QueuedXaSectors() == 1u);

    // Invoke C11 AudioSynthNode callback at 48 kHz (tests resampling + 0-alloc live mix).
    const AudioSynthNode node = spu.AsSynthNode();
    CHECK(node.abi_version == ENGINE_AUDIO_SYNTH_ABI_VERSION);
    CHECK(node.render_fn != nullptr);

    std::vector<f32> out48k(kTestRenderFrames * 2u, 0.0f);
    node.render_fn(node.userdata, out48k.data(), static_cast<u32>(kTestRenderFrames), 2u, kHostSampleRate48k);
    const bool any_audible = std::ranges::any_of(out48k, [](f32 s) { return std::abs(s) > 1e-4f; });
    CHECK(any_audible);
    CHECK(spu.QueuedXaSectors() == 0u);
}

TEST_CASE("bof3::media StrStreamPlayer streams MDEC frames and demuxes XA sectors incrementally") {
    const auto v1 = MakeSyntheticStrVideoSector(1u, 32u, 32u);
    const auto a1 = MakeSyntheticXaAudioSector();
    const auto v2 = MakeSyntheticStrVideoSector(2u, 32u, 32u);
    const auto a2 = MakeSyntheticXaAudioSector();

    std::vector<u8> stream;
    stream.reserve(kStrSectorBytes * 4u);
    stream.insert(stream.end(), v1.begin(), v1.end());
    stream.insert(stream.end(), a1.begin(), a1.end());
    stream.insert(stream.end(), v2.begin(), v2.end());
    stream.insert(stream.end(), a2.begin(), a2.end());

    SPUSynth synth;
    StrStreamPlayer player;
    player.OpenMemoryView(std::as_bytes(std::span<const u8>{stream}), &synth);
    CHECK(player.IsOpen());

    CHECK(player.DecodeNextFrame());
    CHECK(player.DecodedFrameCount() == 1u);
    CHECK(player.CurrentFrame().frame_number == 1u);
    CHECK(player.CurrentFrame().width == 32u);
    CHECK(player.CurrentFrame().height == 32u);
    CHECK(player.CurrentFrame().rgba.size() == 32u * 32u * 4u);
    CHECK(player.SectorsRead() == 1u); // Incremental: only read 1 sector so far!

    CHECK(player.DecodeNextFrame());
    CHECK(player.DecodedFrameCount() == 2u);
    CHECK(player.CurrentFrame().frame_number == 2u);
    CHECK(player.DemuxedAudioSectors() == 1u);
    CHECK(synth.QueuedXaSectors() == 1u);

    // Remaining audio sector drained before EOF.
    CHECK_FALSE(player.DecodeNextFrame());
    CHECK(player.HasEnded());
    CHECK(player.DemuxedAudioSectors() == 2u);
    CHECK(synth.QueuedXaSectors() == 2u);
    // Bounded memory: never allocated whole movie.
    CHECK(player.PeakBitstreamBytes() < 4096u);
}
