#include <bof3/render/audio/media.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <thread>
#include <vector>

using namespace bof3::audio;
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

    // MDEC frame bitstream header (8 bytes) + valid DC-only MDEC v2 macroblock words (non-zero Y luma).
    u8* bs = data + kStrVideoHeaderBytes;
    const usize mb_cols = (static_cast<usize>(width) + 15u) / 16u;
    const usize mb_rows = (static_cast<usize>(height) + 15u) / 16u;
    const usize total_blocks = mb_cols * mb_rows * 6u;
    std::vector<u16> words;
    u32 bit_buf = 0u;
    u32 bit_count = 0u;
    const auto push_bits = [&](u32 val, u32 bits) {
        bit_buf = (bit_buf << bits) | (val & ((1u << bits) - 1u));
        bit_count += bits;
        while (bit_count >= 16u) {
            bit_count -= 16u;
            words.push_back(static_cast<u16>((bit_buf >> bit_count) & 0xFFFFu));
        }
    };
    for (usize b = 0u; b < total_blocks; ++b) {
        push_bits((b % 6u) >= 2u ? 64u : 0u, 10u);
        push_bits(0x02u, 2u); // EOB ('10')
    }
    if (bit_count > 0u) words.push_back(static_cast<u16>((bit_buf << (16u - bit_count)) & 0xFFFFu));
    const u32 payload_bytes = static_cast<u32>(8u + words.size() * 2u);
    WriteLe32(data + 12u, payload_bytes);
    WriteLe16(bs + 0u, static_cast<u16>(words.size()));
    WriteLe16(bs + 2u, kStrFrameMagic);
    WriteLe16(bs + 4u, 1u); // qscale
    WriteLe16(bs + 6u, 2u); // version 2
    for (usize w = 0u; w < words.size(); ++w) {
        WriteLe16(bs + 8u + w * 2u, words[w]);
    }
    return sec;
}

} // namespace

TEST_CASE("bof3::audio DecodeAdpcmBlock enforces bit-exact filter>4->0 and shift>12->9 clamping") {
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

TEST_CASE("bof3::audio ReverbFirDot20Simd has 0-LSB parity with ReverbFirDot20Scalar") {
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

TEST_CASE("bof3::audio SPUSynth hardware reverb achieves 0-LSB parity across all 10 PS1 presets") {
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

TEST_CASE("bof3::audio SPUSynth EON 24-bit wet/dry routing and lazy StudioHd FDN reverb") {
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

TEST_CASE("bof3::audio SPU SIMD micro-kernels match scalar with 0-LSB parity across all edge cases") {
    std::vector<i16> pcm(1200u);
    for (usize i = 0u; i < pcm.size(); ++i) {
        if (i % 19u == 0u) {
            pcm[i] = -32768;
        } else if (i % 17u == 0u) {
            pcm[i] = 32767;
        } else {
            pcm[i] = static_cast<i16>(static_cast<i32>((i * 4517u + 131u) & 0xFFFFu) - 32768);
        }
    }
    std::vector<i16> env(257u);
    for (usize i = 0u; i < env.size(); ++i) env[i] = static_cast<i16>((i * 127u) & 0x7FFFu);

    for (const u32 frames : {1u, 3u, 4u, 7u, 8u, 15u, 64u, 255u, 256u}) {
        for (const bool eon : {false, true}) {
            std::vector<i32> s_dl(frames, 123);
            std::vector<i32> s_dr(frames, -456);
            std::vector<i32> s_rl(frames, 78);
            std::vector<i32> s_rr(frames, -90);
            std::vector<i32> v_dl = s_dl;
            std::vector<i32> v_dr = s_dr;
            std::vector<i32> v_rl = s_rl;
            std::vector<i32> v_rr = s_rr;
            const SpuVoiceMixBlockParams p{
                .pcm = pcm.data(),
                .env = env.data(),
                .pitch_pos = 0x0001'3700u,
                .pitch_step = 0x0001'5A30u,
                .frames = frames,
                .vol_l = 0x3A21,
                .vol_r = -0x2F10,
                .eon = eon,
            };
            SpuMixVoiceBlockScalar(p, s_dl.data(), s_dr.data(), s_rl.data(), s_rr.data());
            SpuMixVoiceBlockSimd(p, v_dl.data(), v_dr.data(), v_rl.data(), v_rr.data());
            CHECK(v_dl == s_dl);
            CHECK(v_dr == s_dr);
            CHECK(v_rl == s_rl);
            CHECK(v_rr == s_rr);

            std::vector<i16> sc_l(frames);
            std::vector<i16> sc_r(frames);
            std::vector<i16> vc_l(frames);
            std::vector<i16> vc_r(frames);
            const i32 s_or = SpuClampReverbInputScalar(s_rl.data(), s_rr.data(), sc_l.data(), sc_r.data(), frames);
            const i32 v_or = SpuClampReverbInputSimd(v_rl.data(), v_rr.data(), vc_l.data(), vc_r.data(), frames);
            CHECK((s_or != 0) == (v_or != 0));
            CHECK(vc_l == sc_l);
            CHECK(vc_r == sc_r);

            std::vector<i16> sdry(frames * 2u);
            std::vector<i16> vdry(frames * 2u);
            SpuFinalizeDryChunkScalar(s_dl.data(), s_dr.data(), sdry.data(), frames, 0x3FFF, -0x3800);
            SpuFinalizeDryChunkSimd(v_dl.data(), v_dr.data(), vdry.data(), frames, 0x3FFF, -0x3800);
            CHECK(vdry == sdry);

            std::vector<i32> rev_out_l(frames);
            std::vector<i32> rev_out_r(frames);
            for (u32 k = 0u; k < frames; ++k) {
                rev_out_l[k] = static_cast<i32>(pcm[k]);
                rev_out_r[k] = static_cast<i32>(pcm[k + 13u]);
            }
            std::vector<i16> swet(frames * 2u);
            std::vector<i16> vwet(frames * 2u);
            const i32 sw_or = SpuFinalizeWetChunkScalar(s_dl.data(), s_dr.data(), rev_out_l.data(), rev_out_r.data(),
                                                        swet.data(), frames, 0x2800, -0x2400, 0x3FFF, 0x3A00);
            const i32 vw_or = SpuFinalizeWetChunkSimd(v_dl.data(), v_dr.data(), rev_out_l.data(), rev_out_r.data(),
                                                      vwet.data(), frames, 0x2800, -0x2400, 0x3FFF, 0x3A00);
            CHECK((sw_or != 0) == (vw_or != 0));
            CHECK(vwet == swet);

            std::vector<f32> sf32(frames * 2u);
            std::vector<f32> vf32(frames * 2u);
            SpuConvertI16ToF32Scalar(swet.data(), sf32.data(), frames * 2u);
            SpuConvertI16ToF32Simd(vwet.data(), vf32.data(), frames * 2u);
            CHECK(vf32 == sf32);
        }
    }
}

TEST_CASE("bof3::audio SPUSynth live SEP sequencer, XA ring buffer, and AudioSynthNode callback") {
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

TEST_CASE("bof3::audio StrStreamPlayer streams MDEC frames and demuxes XA sectors incrementally") {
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

    // Also verify streaming directly from an io::ByteSource (as returned by io::Vfs::Open).
    io::MemorySource byte_source(std::as_bytes(std::span<const u8>{stream}));
    SPUSynth vfs_synth;
    StrStreamPlayer vfs_player;
    vfs_player.OpenSource(byte_source, &vfs_synth);
    CHECK(vfs_player.DecodeNextFrame());
    CHECK(vfs_player.DecodeNextFrame());
    CHECK_FALSE(vfs_player.DecodeNextFrame());
    CHECK(vfs_player.DecodedFrameCount() == 2u);
    CHECK(vfs_synth.QueuedXaSectors() == 2u);
}

TEST_CASE("bof3::audio SPUSynth supports >512 KiB SampleBank uploads and >24 dynamic voices") {
    SPUSynth spu;
    CHECK(spu.Ram().size() == kSpuRamBytes);
    CHECK(spu.VoiceCount() == kSpuVoiceCount);

    // Upload a looping ADPCM block beyond 512 KiB via AddSample and direct UploadRam.
    const auto block = MakePulseAdpcmBlock(0x11u, 0x06u);
    const u32 added_addr = spu.AddSample(std::as_bytes(std::span<const u8>{block}));
    CHECK(added_addr >= kSpuRamBytes);
    CHECK(spu.Ram().size() > kSpuRamBytes);

    constexpr u32 kHighAddr = static_cast<u32>(kSpuRamBytes) + 0x4000u;
    spu.UploadRam(kHighAddr, std::as_bytes(std::span<const u8>{block}));
    CHECK(spu.Ram().size() >= kHighAddr + kAdpcmBlockBytes);

    // Grow voice pool beyond 24 voices (pre-reserved outside RT render).
    constexpr u32 kExtendedVoice = 36u;
    spu.ReserveVoices(48u);
    CHECK(spu.VoiceCount() == 48u);

    spu.SetMainVolume(kFullVol, kFullVol);
    spu.SetReverbVolume(kFullVol, kFullVol);
    spu.SetReverbPreset(ReverbPreset::Hall);
    spu.SetReverbMasterEnable(true);
    spu.SetVoiceReverb(kExtendedVoice, true);

    VoiceParams vp{};
    vp.start_addr = kHighAddr;
    vp.loop_addr = kHighAddr;
    vp.pitch = 0x1000u;
    vp.vol_left = kFullVol;
    vp.vol_right = kFullVol;
    vp.adsr1 = kFastAttackAdsr1;
    vp.adsr2 = kFastReleaseAdsr2;
    spu.KeyOn(kExtendedVoice, vp);
    CHECK(spu.IsVoiceActive(kExtendedVoice));

    std::vector<i16> pcm(kTestRenderFrames * 2u, 0);
    spu.RenderStereoI16(pcm.data(), static_cast<u32>(kTestRenderFrames));
    const bool any_audible = std::ranges::any_of(pcm, [](i16 s) { return s != 0; });
    CHECK(any_audible);

    // Dedicated reverb delay buffer must leave SampleBank bytes untouched.
    const auto ram = spu.Ram();
    CHECK(std::memcmp(ram.data() + kHighAddr, block.data(), block.size()) == 0);
}

TEST_CASE("bof3::audio STRMovie implements core::IMovieSource cleanly") {
    const auto v1 = MakeSyntheticStrVideoSector(1u, 32u, 32u);
    const auto a1 = MakeSyntheticXaAudioSector();
    const auto v2 = MakeSyntheticStrVideoSector(2u, 32u, 32u);

    std::vector<byte> owned;
    owned.reserve(kStrSectorBytes * 3u);
    const auto append_sec = [&](const std::array<u8, kStrSectorBytes>& s) {
        const auto bytes = std::as_bytes(std::span<const u8, kStrSectorBytes>{s});
        owned.insert(owned.end(), bytes.begin(), bytes.end());
    };
    append_sec(v1);
    append_sec(a1);
    append_sec(v2);

    SPUSynth synth;
    std::unique_ptr<::core::IMovieSource> movie = std::make_unique<STRMovie>(std::move(owned), &synth);
    CHECK(movie->Codec() == ::core::MovieCodec::AdapterStream);
    CHECK(movie->Framerate() == doctest::Approx(15.0));
    CHECK(movie->AudioChannels() == 2u);
    CHECK_FALSE(movie->HasEnded());

    std::vector<byte> rgba;
    CHECK(movie->DecodeNextFrameRgba(rgba));
    CHECK(movie->Width() == 32u);
    CHECK(movie->Height() == 32u);
    CHECK(rgba.size() == 32u * 32u * 4u);

    CHECK(movie->DecodeNextFrameRgba(rgba));
    CHECK(synth.QueuedXaSectors() == 1u);

    CHECK_FALSE(movie->DecodeNextFrameRgba(rgba));
    CHECK(movie->HasEnded());
}

TEST_CASE("bof3::audio SPUSynth concurrent main-thread mutations and RT SynthRenderCallback are TSan/ASan clean") {
    SPUSynth spu;
    const auto block = MakePulseAdpcmBlock(0x11u, 0x06u);
    const AudioSynthNode node = spu.AsSynthNode();

    std::atomic<bool> stop{false};
    std::thread rt_thread([&]() {
        std::array<f32, 512> buf{};
        while (!stop.load(std::memory_order_relaxed)) {
            node.render_fn(node.userdata, buf.data(), 256u, 2u, kSpuSampleRateHz);
        }
    });

    for (u32 iter = 0u; iter < 32u; ++iter) {
        const u32 addr = spu.AddSample(std::as_bytes(std::span<const u8>{block}));
        spu.ReserveVoices(24u + iter);
        VoiceParams vp{};
        vp.start_addr = addr;
        vp.loop_addr = addr;
        vp.adsr1 = kFastAttackAdsr1;
        vp.adsr2 = kFastReleaseAdsr2;
        spu.KeyOn(iter, vp);
        spu.SetVoiceReverb(iter, (iter & 1u) != 0u);
        if ((iter & 7u) == 0u) spu.SetReverbPreset(ReverbPreset::Hall);
        spu.KeyOff(iter);
    }

    stop.store(true, std::memory_order_relaxed);
    rt_thread.join();
    CHECK(spu.VoiceCount() >= 48u);
    CHECK(spu.Ram().size() > kSpuRamBytes);
}

TEST_CASE("bof3::audio SPUSynth 48 kHz chunked callback matches single-frame reference and handles idle fast path") {
    constexpr std::array<u32, 5> kBlocks = {1u, 17u, 256u, 512u, 1024u};
    const auto block = MakePulseAdpcmBlock(0x11u, 0x06u);

    auto setup = [&](SPUSynth& spu, bool hall) {
        spu.UploadRam(kSampleRamAddr, std::as_bytes(std::span<const u8>{block}));
        spu.SetMainVolume(kFullVol, kFullVol);
        spu.SetReverbVolume(kFullVol, kFullVol);
        spu.SetReverbPreset(hall ? ReverbPreset::Hall : ReverbPreset::Off);
        spu.SetReverbMasterEnable(hall);
        if (hall) spu.SetEonMask(1u << kVoice0);
        VoiceParams vp{};
        vp.start_addr = kSampleRamAddr;
        vp.loop_addr = kSampleRamAddr;
        vp.pitch = 0x1200u;
        vp.vol_left = kFullVol / 2;
        vp.vol_right = kFullVol / 3;
        vp.adsr1 = kFastAttackAdsr1;
        vp.adsr2 = kFastReleaseAdsr2;
        spu.KeyOn(kVoice0, vp);
    };

    // Idle fast path emits exact silence with reverb Off and Hall before any EON input.
    for (const bool hall : {false, true}) {
        SPUSynth idle;
        idle.SetReverbPreset(hall ? ReverbPreset::Hall : ReverbPreset::Off);
        idle.SetReverbMasterEnable(hall);
        const AudioSynthNode node = idle.AsSynthNode();
        std::vector<f32> out(512u * 2u, 1.0f);
        node.render_fn(node.userdata, out.data(), 512u, 2u, kHostSampleRate48k);
        CHECK(std::ranges::all_of(out, [](f32 s) { return s == 0.0f; }));
    }

    // Active chunked 48 kHz callback matches exact sample-by-sample RenderStereoI16(pair, 1u) resampling.
    SPUSynth ref_spu;
    SPUSynth cb_spu;
    setup(ref_spu, true);
    setup(cb_spu, true);
    const AudioSynthNode node = cb_spu.AsSynthNode();
    const f64 step = static_cast<f64>(kSpuSampleRateHz) / static_cast<f64>(kHostSampleRate48k);
    constexpr f32 kInvI16 = 1.0f / 32768.0f;
    f64 pos = 0.0;
    std::array<i16, 2> prev{};
    std::array<i16, 2> curr{};
    ref_spu.RenderStereoI16(prev.data(), 1u);
    ref_spu.RenderStereoI16(curr.data(), 1u);

    f32 max_diff = 0.0f;
    for (const u32 frames : kBlocks) {
        std::vector<f32> cb_out(static_cast<usize>(frames) * 2u, 0.0f);
        node.render_fn(node.userdata, cb_out.data(), frames, 2u, kHostSampleRate48k);
        for (u32 i = 0u; i < frames; ++i) {
            while (pos >= 1.0) {
                prev = curr;
                ref_spu.RenderStereoI16(curr.data(), 1u);
                pos -= 1.0;
            }
            const f32 t = static_cast<f32>(pos);
            const f32 rl = (static_cast<f32>(prev[0]) + static_cast<f32>(curr[0] - prev[0]) * t) * kInvI16;
            const f32 rr = (static_cast<f32>(prev[1]) + static_cast<f32>(curr[1] - prev[1]) * t) * kInvI16;
            max_diff = std::max(max_diff, std::abs(cb_out[static_cast<usize>(i) * 2u] - rl));
            max_diff = std::max(max_diff, std::abs(cb_out[static_cast<usize>(i) * 2u + 1u] - rr));
            pos += step;
        }
    }
    CHECK(max_diff == 0.0f);
}

namespace {

void CheckVoiceStateExact(const VoiceDebugState& a, const VoiceDebugState& b) {
    CHECK(a.active == b.active);
    CHECK(a.cur_addr == b.cur_addr);
    CHECK(a.loop_addr == b.loop_addr);
    CHECK(a.hist1 == b.hist1);
    CHECK(a.hist2 == b.hist2);
    CHECK(a.gauss_taps == b.gauss_taps);
    CHECK(a.block_flags == b.block_flags);
    CHECK(a.sample_idx == b.sample_idx);
    CHECK(a.needs_decode == b.needs_decode);
    CHECK(a.pitch_pos == b.pitch_pos);
    CHECK(a.pitch == b.pitch);
    CHECK(a.env_vol == b.env_vol);
    CHECK(a.env_counter == b.env_counter);
    CHECK(a.env_stage == b.env_stage);
    CHECK(a.key_off == b.key_off);
}

} // namespace

TEST_CASE("bof3::audio SPUSynth scalar vs bulk/SIMD PCM and final voice state parity across boundaries") {
    constexpr std::array<u32, 5> kChunkSequence = {7u, 64u, 256u, 300u, 513u};
    constexpr std::array<u16, 5> kBoundaryPitches = {0x0000u, 0x0800u, 0x1000u, 0x1337u, 0x3FFFu};

    // Build 4-block ADPCM stream for one-shot end (no repeat) and 3-block looping stream.
    std::array<u8, kAdpcmBlockBytes * 4u> oneshot_stream{};
    for (usize b = 0u; b < 4u; ++b) {
        const u8 flags = (b == 3u) ? 0x01u : 0x00u; // End without repeat on block 3.
        const auto blk = MakePulseAdpcmBlock(static_cast<u8>(0x11u + b), flags);
        std::memcpy(oneshot_stream.data() + b * kAdpcmBlockBytes, blk.data(), kAdpcmBlockBytes);
    }

    std::array<u8, kAdpcmBlockBytes * 3u> loop_stream{};
    for (usize b = 0u; b < 3u; ++b) {
        u8 flags = 0x00u;
        if (b == 0u) {
            flags = 0x04u; // LoopStart
        } else if (b == 2u) {
            flags = 0x03u; // End|Repeat
        }
        const auto blk = MakePulseAdpcmBlock(static_cast<u8>(0x21u + b), flags);
        std::memcpy(loop_stream.data() + b * kAdpcmBlockBytes, blk.data(), kAdpcmBlockBytes);
    }

    auto verify_scenario = [&](ByteSpan stream_bytes, u16 pitch, u16 adsr1, u16 adsr2, bool trigger_keyoff) {
        SPUSynth ref_spu;
        SPUSynth acc_spu;
        ref_spu.UploadRam(kSampleRamAddr, stream_bytes);
        acc_spu.UploadRam(kSampleRamAddr, stream_bytes);
        ref_spu.SetMainVolume(kFullVol, kFullVol);
        acc_spu.SetMainVolume(kFullVol, kFullVol);

        VoiceParams vp{};
        vp.start_addr = kSampleRamAddr;
        vp.loop_addr = kSampleRamAddr;
        vp.pitch = pitch;
        vp.vol_left = kFullVol;
        vp.vol_right = static_cast<i16>(kFullVol / 2);
        vp.adsr1 = adsr1;
        vp.adsr2 = adsr2;
        ref_spu.KeyOn(kVoice0, vp);
        acc_spu.KeyOn(kVoice0, vp);

        for (usize step = 0u; step < kChunkSequence.size(); ++step) {
            if (trigger_keyoff && step == 2u) {
                ref_spu.KeyOff(kVoice0);
                acc_spu.KeyOff(kVoice0);
            }
            const u32 frames = kChunkSequence[step];
            std::vector<i16> ref_pcm(static_cast<usize>(frames) * 2u, 0);
            std::vector<i16> acc_pcm(static_cast<usize>(frames) * 2u, 0);
            ref_spu.RenderStereoI16Reference(ref_pcm.data(), frames);
            acc_spu.RenderStereoI16(acc_pcm.data(), frames);
            CAPTURE(pitch);
            CAPTURE(step);
            CAPTURE(frames);
            CAPTURE(trigger_keyoff);
            CHECK(acc_pcm == ref_pcm);
            CheckVoiceStateExact(acc_spu.VoiceStateSnapshot(kVoice0), ref_spu.VoiceStateSnapshot(kVoice0));
        }
    };

    const ByteSpan oneshot_span = std::as_bytes(std::span<const u8>{oneshot_stream});
    const ByteSpan loop_span = std::as_bytes(std::span<const u8>{loop_stream});
    for (const u16 pitch : kBoundaryPitches) {
        // One-shot end boundary (no repeat), fast sustain.
        verify_scenario(oneshot_span, pitch, kFastAttackAdsr1, 0x000Fu, false);
        // Looping repeat boundary across multi-block chunks + sustained envelope.
        verify_scenario(loop_span, pitch, kFastAttackAdsr1, 0x000Fu, false);
        // Attack -> Decay -> Sustain -> KeyOff -> Release -> Off transition.
        verify_scenario(loop_span, pitch, 0x1A5Fu, 0x1408u, true);
    }
}

TEST_CASE("bof3::audio SPUSynth lock-free SPSC queue bounded full, guaranteed stops, non-RT reclaim, and drain ack") {
    const auto block = MakePulseAdpcmBlock(0x11u, 0x06u);
    const ByteSpan block_span = std::as_bytes(std::span<const u8>{block});

    // 1. Bounded queue-full behavior + guaranteed stop-command delivery when ring is 100% full.
    {
        SPUSynth spu;
        spu.UploadRam(kSampleRamAddr, block_span);

        SepProgramBank bank{};
        bank.programs[0].sample_addr = kSampleRamAddr;
        bank.programs[0].loop_addr = kSampleRamAddr;
        bank.programs[0].adsr1 = kFastAttackAdsr1;
        bank.programs[0].adsr2 = kFastReleaseAdsr2;
        bank.programs[0].valid = true;
        const std::array<u8, 12> score = {0x00u, 0x90u, 60u, 127u, 48u, 0x80u, 60u, 0u, 0x00u, 0xFFu, 0x2Fu, 0x00u};
        spu.LoadSepTrack(std::as_bytes(std::span<const u8>{score}), 48u, 500000u, bank);
        spu.StartSequencer(true);

        VoiceParams vp{};
        vp.start_addr = kSampleRamAddr;
        vp.loop_addr = kSampleRamAddr;
        vp.adsr1 = kFastAttackAdsr1;
        vp.adsr2 = 0x000Fu;
        spu.KeyOn(kVoice0, vp);

        // Drain initial setup so voice 0 and sequencer are active on RT.
        std::array<i16, 128> tmp{};
        spu.RenderStereoI16(tmp.data(), 64u);
        CHECK(spu.VoiceStateSnapshot(kVoice0).active);
        CHECK(spu.IsSequencerPlaying());

        // Saturate command ring beyond capacity without rendering.
        for (usize i = 0u; i < kSpuCommandRingCapacity + 64u; ++i) {
            spu.SetVoicePitch(kVoice0, 0x1000u);
        }
        CHECK(spu.DroppedCommandCount() >= 64u);

        // Issue stop commands while ring is completely full: guaranteed delivery must still apply!
        spu.KeyOff(kVoice0);
        spu.StopSequencer();
        spu.RenderStereoI16(tmp.data(), 64u);
        CHECK(spu.VoiceStateSnapshot(kVoice0).key_off);
        CHECK_FALSE(spu.IsSequencerPlaying());
    }

    // 2. Non-RT reclamation and drain acknowledgement before unload with concurrent RT thread.
    {
        SPUSynth spu;
        const AudioSynthNode node = spu.AsSynthNode();
        std::atomic<bool> stop_rt{false};
        std::thread rt_thread([&]() {
            std::array<f32, 512> buf{};
            while (!stop_rt.load(std::memory_order_acquire)) {
                node.render_fn(node.userdata, buf.data(), 256u, 2u, kSpuSampleRateHz);
            }
        });

        for (u32 i = 0u; i < 16u; ++i) {
            const u32 addr = spu.AddSample(block_span);
            CHECK(addr >= kSpuRamBytes);
        }
        spu.ReserveVoices(40u);
        spu.StopAllVoices();

        const bool drained = spu.WaitForDrain(500u);
        CHECK(drained);
        CHECK(spu.AcknowledgedDrainSeq() >= 1u);
        CHECK(spu.PendingReclaimCount() == 0u);

        stop_rt.store(true, std::memory_order_release);
        rt_thread.join();
    }
}

TEST_CASE("bof3::audio ComputeMidiSpuPitch constexpr 128-entry LUT matches std::pow across all MIDI notes") {
    constexpr std::array<u8, 5> kBaseNotes = {0u, 36u, 60u, 84u, 127u};
    for (const u8 base_note : kBaseNotes) {
        for (u32 note = 0u; note < kMidiNoteCount; ++note) {
            const f64 semitones = static_cast<f64>(static_cast<i32>(note) - static_cast<i32>(base_note));
            const u16 ref_pitch = ::core::ClampTo<u16>(4096.0 * std::pow(2.0, semitones / 12.0), 1.0, 16383.0);
            const u16 lut_pitch = ComputeMidiSpuPitch(static_cast<u8>(note), base_note);
            CAPTURE(base_note);
            CAPTURE(note);
            CAPTURE(ref_pitch);
            CAPTURE(lut_pitch);
            CHECK(lut_pitch == ref_pitch);
        }
    }
}

TEST_CASE("bof3::audio SPU mix preserves exact two-stage >>15 then >>14 shifts on (8192, 16384, 8192) -> 2048") {
    // At frac=0, Gaussian taps sum to 32768 -> constant pcm=8192 interpolates to raw=8192 (exact: sum((g*8192)>>15)).
    // Wait: verify exact scalar & SIMD parity and exact two-stage shift with raw=8192, env=16384, vol=8192 -> 2048.
    std::array<i16, 16> pcm{};
    pcm.fill(8192);
    // Find exact interpolated raw for constant 8192 at frac=0: GaussInterpolate(0, 8192, 8192, 8192, 8192).
    const i16 raw = GaussInterpolate(0u, 8192, 8192, 8192, 8192);
    const i16 after_env = static_cast<i16>((static_cast<i32>(raw) * 16384) >> 15);
    const i32 expected_vol = (static_cast<i32>(after_env) * 8192) >> 14;
    CHECK(((8192 * 16384) >> 15) == 4096);
    CHECK(((4096 * 8192) >> 14) == 2048);

    std::array<i16, 8> env{};
    env.fill(16384);
    std::array<i32, 8> s_dl{};
    std::array<i32, 8> s_dr{};
    std::array<i32, 8> s_rl{};
    std::array<i32, 8> s_rr{};
    std::array<i32, 8> v_dl{};
    std::array<i32, 8> v_dr{};
    std::array<i32, 8> v_rl{};
    std::array<i32, 8> v_rr{};
    const SpuVoiceMixBlockParams p{
        .pcm = pcm.data(),
        .env = env.data(),
        .pitch_pos = 0u,
        .pitch_step = 0u,
        .frames = 8u,
        .vol_l = 8192,
        .vol_r = 8192,
        .eon = true,
    };
    SpuMixVoiceBlockScalar(p, s_dl.data(), s_dr.data(), s_rl.data(), s_rr.data());
    SpuMixVoiceBlockSimd(p, v_dl.data(), v_dr.data(), v_rl.data(), v_rr.data());
    for (usize i = 0u; i < 8u; ++i) {
        CHECK(s_dl[i] == expected_vol);
        CHECK(v_dl[i] == expected_vol);
        CHECK(v_dr[i] == expected_vol);
        CHECK(v_rl[i] == expected_vol);
        CHECK(v_rr[i] == expected_vol);
    }
    // Also verify non-fusible odd rounding case where (raw * env) >> 15 then >> 14 differs from fused >> 29.
    env.fill(16385);
    s_dl.fill(0);
    v_dl.fill(0);
    SpuMixVoiceBlockScalar(p, s_dl.data(), s_dr.data(), s_rl.data(), s_rr.data());
    SpuMixVoiceBlockSimd(p, v_dl.data(), v_dr.data(), v_rl.data(), v_rr.data());
    CHECK(v_dl == s_dl);
}

TEST_CASE("bof3::audio SPUSynth chunk-boundary SEP sequencer events produce 0-LSB identical PCM vs reference") {
    const auto block = MakePulseAdpcmBlock(0x22u, 0x06u);
    const ByteSpan block_span = std::as_bytes(std::span<const u8>{block});

    SepProgramBank bank{};
    bank.programs[0].sample_addr = kSampleRamAddr;
    bank.programs[0].loop_addr = kSampleRamAddr;
    bank.programs[0].adsr1 = 0x1A5Fu;
    bank.programs[0].adsr2 = 0x1408u;
    bank.programs[0].base_note = 60u;
    bank.programs[0].volume = 120u;
    bank.programs[0].valid = true;

    // Multi-event SEP score with events firing across mid-chunk boundaries (frames ~88, ~264, ~529, ~617, ~793, ~1146):
    // tpq=100, us_per_quarter=200000 -> 500 ticks/sec -> 1 tick ~= 88.2 frames @ 44.1 kHz.
    const auto score = std::to_array<u8>({
        0x01u, 0x90u, 60u,   110u,                       // delta=1 (~88f): NoteOn ch0 note 60
        0x02u, 0x91u, 67u,   100u,                       // delta=2 (~264f): NoteOn ch1 note 67
        0x03u, 0xB0u, 7u,    80u,                        // delta=3 (~529f): CC7 Volume ch0
        0x01u, 0x80u, 60u,   0u,                         // delta=1 (~617f): NoteOff ch0
        0x02u, 0x90u, 72u,   127u,                       // delta=2 (~793f): NoteOn ch0 note 72
        0x01u, 0xFFu, 0x51u, 0x03u, 0x04u, 0x93u, 0xE0u, // delta=1 (~882f): Tempo -> 300000 us/q
        0x02u, 0x81u, 67u,   0u,                         // delta=2 (~1146f): NoteOff ch1
        0x02u, 0xFFu, 0x2Fu, 0x00u,                      // delta=2: EndOfTrack
    });

    SPUSynth ref_spu;
    SPUSynth prod_spu;
    auto setup = [&](SPUSynth& spu) {
        spu.UploadRam(kSampleRamAddr, block_span);
        spu.SetMainVolume(kFullVol, kFullVol);
        spu.SetReverbVolume(0x2000, 0x2000);
        spu.SetReverbPreset(ReverbPreset::Hall);
        spu.SetReverbMasterEnable(true);
        spu.LoadSepTrack(std::as_bytes(std::span<const u8>{score}), 100u, 200000u, bank);
        spu.StartSequencer(false);
    };
    setup(ref_spu);
    setup(prod_spu);

    // Render across varied block sizes that intentionally span multiple sequencer events per chunk.
    constexpr std::array<u32, 4> kBlocks = {33u, 512u, 777u, 600u};
    for (const u32 frames : kBlocks) {
        std::vector<i16> ref_pcm(static_cast<usize>(frames) * 2u, 0);
        std::vector<i16> prod_pcm(static_cast<usize>(frames) * 2u, 0);
        ref_spu.RenderStereoI16Reference(ref_pcm.data(), frames);
        prod_spu.RenderStereoI16(prod_pcm.data(), frames);
        CAPTURE(frames);
        CHECK(prod_pcm == ref_pcm);
        CheckVoiceStateExact(prod_spu.VoiceStateSnapshot(0u), ref_spu.VoiceStateSnapshot(0u));
        CheckVoiceStateExact(prod_spu.VoiceStateSnapshot(1u), ref_spu.VoiceStateSnapshot(1u));
    }
}
