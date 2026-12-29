#include <bof3/extras/studio_hd_reverb.hpp>
#include <bof3/render/audio/media.hpp>
#include <bof3/render/ui/fmv_stage.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <fixtures/test_helpers.hpp>
#include <memory>
#include <numbers>
#include <thread>
#include <vector>

using namespace bof3::audio;
using namespace core;

namespace {

constexpr usize kTestReverbFrames = 512u, kTestRenderFrames = 1024u;
constexpr u32 kHostRate48k = 48000u, kVoice0 = 0u, kSampleRamAddr = 0x1000u;
constexpr i16 kFullVol = 0x3FFFu;
constexpr u16 kFastAttack = 0x00FFu, kFastRelease = 0x001Fu;

std::array<u8, kAdpcmBlockBytes> MakePulseBlock(u8 filter_shift, u8 flags) {
    std::array<u8, kAdpcmBlockBytes> b{};
    b[0] = filter_shift;
    b[1] = flags;
    for (usize i = 0u; i < 14u; ++i) b[2u + i] = ((i & 1u) == 0u) ? 0x77u : 0x99u;
    return b;
}

std::array<u8, kStrSectorBytes> MakeXaAudioSector() {
    std::array<u8, kStrSectorBytes> s{};
    s[0] = s[1] = 1u;
    s[2] = 0x24u;
    s[3] = 0x01u;
    std::memcpy(s.data() + 4u, s.data(), 4u);
    s[12u] = s[13u] = 0x02u;
    for (usize i = 0u; i < 28u; ++i) s[24u + i * 4u] = 0x75u;
    return s;
}

std::array<u8, kStrSectorBytes> MakeXa8BitConstantSector(bool stereo, bool half_rate, u8 payload_byte) {
    namespace xa = bof3::assets::codecs::xa;
    std::array<u8, kStrSectorBytes> s{};
    s[0] = s[1] = 1u;
    s[2] = static_cast<u8>(xa::kSubmodeAudioFlag | xa::kSubmodeForm2Flag);
    s[3] = static_cast<u8>(xa::kCoding8BitFlag | (stereo ? xa::kCodingStereoFlag : 0u) |
                           (half_rate ? xa::kCodingHalfRateFlag : 0u));
    std::memcpy(s.data() + 4u, s.data(), 4u);
    for (usize g = 0u; g < xa::kSoundGroupsPerSector; ++g) {
        const usize base = xa::kSubheaderBytes + g * xa::kSoundGroupBytes;
        for (usize u = 0u; u < xa::kBlocksPerGroup8Bit; ++u) s[base + 4u + u] = 0x01u;
        for (usize i = 0u; i < xa::kSamplesPerBlock; ++i) {
            for (usize u = 0u; u < xa::kBlocksPerGroup8Bit; ++u) s[base + 16u + i * 4u + u] = payload_byte;
        }
    }
    return s;
}

std::array<u8, kStrSectorBytes> MakeStrVideoSector(u32 frame_num, u16 width, u16 height) {
    std::array<u8, kStrSectorBytes> sec{};
    sec[0] = sec[1] = 1u;
    sec[2] = 0x02u;
    std::memcpy(sec.data() + 4u, sec.data(), 4u);
    auto sp = std::as_writable_bytes(std::span<u8>{sec});
    const usize total_blocks = ((usize{width} + 15u) / 16u) * ((usize{height} + 15u) / 16u) * 6u;
    std::vector<u16> words;
    u32 bb = 0u;
    u32 bc = 0u;
    auto push = [&](u32 v, u32 n) {
        bb = (bb << n) | (v & ((1u << n) - 1u));
        bc += n;
        while (bc >= 16u) {
            bc -= 16u;
            words.push_back(static_cast<u16>((bb >> bc) & 0xFFFFu));
        }
    };
    for (usize b = 0u; b < total_blocks; ++b) {
        push((b % 6u) >= 2u ? 64u : 0u, 10u);
        push(2u, 2u);
    }
    if (bc > 0u) words.push_back(static_cast<u16>((bb << (16u - bc)) & 0xFFFFu));

    fixtures::PutLe32(sp, 8u, kStrSectorMagic);
    fixtures::PutLe16(sp, 14u, 1u);
    fixtures::PutLe32(sp, 16u, frame_num);
    fixtures::PutLe32(sp, 20u, static_cast<u32>(8u + words.size() * 2u));
    fixtures::PutLe16(sp, 24u, width);
    fixtures::PutLe16(sp, 26u, height);
    fixtures::PutLe16(sp, 28u, 1u);
    fixtures::PutLe16(sp, 30u, kStrFrameMagic);
    fixtures::PutLe16(sp, 34u, 2u);
    const usize bs = 8u + kStrVideoHeaderBytes;
    fixtures::PutLe16(sp, bs, static_cast<u16>(words.size()));
    fixtures::PutLe16(sp, bs + 2u, kStrFrameMagic);
    fixtures::PutLe16(sp, bs + 4u, 1u);
    fixtures::PutLe16(sp, bs + 6u, 2u);
    for (usize w = 0u; w < words.size(); ++w) fixtures::PutLe16(sp, bs + 8u + w * 2u, words[w]);
    return sec;
}

void CheckVoiceExact(const VoiceDebugState& a, const VoiceDebugState& b) {
    CHECK((a.active == b.active && a.cur_addr == b.cur_addr && a.loop_addr == b.loop_addr && a.hist1 == b.hist1 &&
           a.hist2 == b.hist2 && a.gauss_taps == b.gauss_taps && a.block_flags == b.block_flags &&
           a.sample_idx == b.sample_idx && a.needs_decode == b.needs_decode && a.pitch_pos == b.pitch_pos &&
           a.pitch == b.pitch && a.env_vol == b.env_vol && a.env_counter == b.env_counter &&
           a.env_stage == b.env_stage && a.key_off == b.key_off));
}

} // namespace

TEST_CASE("bof3::audio ADPCM clamping, Reverb FIR/presets 0-LSB parity, EON routing, and MIDI pitch LUT") {
    auto inv = MakePulseBlock(0x7Fu, 0u);
    auto clmp = MakePulseBlock(0x09u, 0u);
    i16 p1a = 1234;
    i16 p2a = -567;
    i16 p1b = 1234;
    i16 p2b = -567;
    std::array<i16, kAdpcmBlockSamples> oa{};
    std::array<i16, kAdpcmBlockSamples> ob{};
    DecodeAdpcmBlock(inv.data(), p1a, p2a, oa.data());
    DecodeAdpcmBlock(clmp.data(), p1b, p2b, ob.data());
    CHECK((p1a == p1b && p2a == p2b && oa == ob));
    auto val = MakePulseBlock(0x22u, 0u);
    i16 h1 = 0;
    i16 h2 = 0;
    DecodeAdpcmBlock(val.data(), h1, h2, oa.data());
    CHECK(std::ranges::any_of(oa, [](i16 s) { return s != 0; }));

    std::array<i16, kReverbFirTapCount> vec{};
    for (usize i = 0u; i < kReverbFirTapCount; ++i)
        vec[i] = static_cast<i16>((static_cast<i32>(i) * 1973 - 15000) * ((i & 1u) ? -1 : 1));
    CHECK(ReverbFirDot20Simd(vec.data()) == ReverbFirDot20Scalar(vec.data()));
    vec.fill(32000);
    CHECK(ReverbFirDot20Simd(vec.data()) == ReverbFirDot20Scalar(vec.data()));
    vec.fill(-32000);
    CHECK(ReverbFirDot20Simd(vec.data()) == ReverbFirDot20Scalar(vec.data()));

    std::vector<i16> in_l(kTestReverbFrames);
    std::vector<i16> in_r(kTestReverbFrames);
    for (usize i = 0u; i < kTestReverbFrames; ++i) {
        in_l[i] = static_cast<i16>(std::sin(static_cast<f64>(i) * 0.13) * 16000.0);
        in_r[i] = static_cast<i16>(std::cos(static_cast<f64>(i) * 0.169) * 14000.0);
    }
    for (usize p = 0u; p < kReverbPresetCount; ++p) {
        SPUSynth ref;
        SPUSynth prod;
        ref.SetReverbPreset(static_cast<ReverbPreset>(p));
        prod.SetReverbPreset(static_cast<ReverbPreset>(p));
        ref.SetReverbMasterEnable(true);
        prod.SetReverbMasterEnable(true);
        std::vector<i32> rl(kTestReverbFrames);
        std::vector<i32> rr(kTestReverbFrames);
        std::vector<i32> pl(kTestReverbFrames);
        std::vector<i32> pr(kTestReverbFrames);
        ref.ProcessHardwareReverbBlockReference(in_l.data(), in_r.data(), rl.data(), rr.data(),
                                                static_cast<u32>(kTestReverbFrames));
        prod.ProcessHardwareReverbBlock(in_l.data(), in_r.data(), pl.data(), pr.data(),
                                        static_cast<u32>(kTestReverbFrames));
        CHECK((rl == pl && rr == pr));
    }

    const auto blk = MakePulseBlock(0x11u, 0x06u);
    auto tail = [&](u32 eon, ReverbQuality q) {
        SPUSynth spu;
        spu.UploadRam(kSampleRamAddr, std::as_bytes(std::span<const u8>{blk}));
        spu.SetMainVolume(kFullVol, kFullVol);
        spu.SetReverbVolume(kFullVol, kFullVol);
        spu.SetReverbPreset(ReverbPreset::Hall);
        spu.SetReverbMasterEnable(true);
        spu.SetReverbQuality(q);
        spu.SetEonMask(eon);
        CHECK(spu.HasStudioHdAllocated() == (q == ReverbQuality::StudioHd));
        spu.KeyOn(kVoice0, {.start_addr = kSampleRamAddr,
                            .loop_addr = kSampleRamAddr,
                            .pitch = 0x1000u,
                            .vol_left = kFullVol,
                            .vol_right = kFullVol,
                            .adsr1 = kFastAttack,
                            .adsr2 = kFastRelease});
        std::vector<i16> pcm(kTestRenderFrames * 2u);
        spu.RenderStereoI16(pcm.data(), static_cast<u32>(kTestRenderFrames));
        spu.KeyOff(kVoice0);
        spu.RenderStereoI16(pcm.data(), static_cast<u32>(kTestRenderFrames));
        spu.RenderStereoI16(pcm.data(), static_cast<u32>(kTestRenderFrames));
        i64 e = 0;
        for (i16 s : pcm) e += std::abs(static_cast<i32>(s));
        return e;
    };
    CHECK((tail(0u, ReverbQuality::Hardware) == 0 && tail(1u, ReverbQuality::Hardware) > 0 &&
           tail(1u, ReverbQuality::StudioHd) > 0));

    for (u8 base : std::array<u8, 5>{0u, 36u, 60u, 84u, 127u})
        for (u32 n = 0u; n < kMidiNoteCount; ++n)
            CHECK(ComputeMidiSpuPitch(static_cast<u8>(n), base) ==
                  ::core::ClampTo<u16>(4096.0 * std::pow(2.0, static_cast<f64>(static_cast<i32>(n) - base) / 12.0), 1.0,
                                       16383.0));
}

TEST_CASE("bof3::audio SPU SIMD micro-kernels and two-stage shift parity") {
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

    for (u32 frames : {1u, 3u, 4u, 7u, 8u, 15u, 64u, 255u, 256u}) {
        for (bool eon : {false, true}) {
            std::vector<i32> sdl(frames, 123);
            std::vector<i32> sdr(frames, -456);
            std::vector<i32> srl(frames, 78);
            std::vector<i32> srr(frames, -90);
            auto vdl = sdl;
            auto vdr = sdr;
            auto vrl = srl;
            auto vrr = srr;
            const SpuVoiceMixBlockParams p{pcm.data(), env.data(), 0x13700u, 0x15A30u, frames, 0x3A21, -0x2F10, eon};
            SpuMixVoiceBlockScalar(p, sdl.data(), sdr.data(), srl.data(), srr.data());
            SpuMixVoiceBlockSimd(p, vdl.data(), vdr.data(), vrl.data(), vrr.data());
            CHECK((vdl == sdl && vdr == sdr && vrl == srl && vrr == srr));

            std::vector<i16> scl(frames);
            std::vector<i16> scr(frames);
            std::vector<i16> vcl(frames);
            std::vector<i16> vcr(frames);
            std::vector<i16> sdry(frames * 2u);
            std::vector<i16> vdry(frames * 2u);
            std::vector<i16> swet(frames * 2u);
            std::vector<i16> vwet(frames * 2u);
            const i32 sor = SpuClampReverbInputScalar(srl.data(), srr.data(), scl.data(), scr.data(), frames);
            const i32 vor = SpuClampReverbInputSimd(vrl.data(), vrr.data(), vcl.data(), vcr.data(), frames);
            SpuFinalizeDryChunkScalar(sdl.data(), sdr.data(), sdry.data(), frames, 0x3FFF, -0x3800);
            SpuFinalizeDryChunkSimd(vdl.data(), vdr.data(), vdry.data(), frames, 0x3FFF, -0x3800);
            std::vector<i32> rol(frames);
            std::vector<i32> ror(frames);
            for (u32 k = 0u; k < frames; ++k) {
                rol[k] = pcm[k];
                ror[k] = pcm[k + 13u];
            }
            const i32 sw = SpuFinalizeWetChunkScalar(sdl.data(), sdr.data(), rol.data(), ror.data(), swet.data(),
                                                     frames, 0x2800, -0x2400, 0x3FFF, 0x3A00);
            const i32 vw = SpuFinalizeWetChunkSimd(vdl.data(), vdr.data(), rol.data(), ror.data(), vwet.data(), frames,
                                                   0x2800, -0x2400, 0x3FFF, 0x3A00);
            std::vector<f32> sf(frames * 2u);
            std::vector<f32> vf(frames * 2u);
            SpuConvertI16ToF32Scalar(swet.data(), sf.data(), frames * 2u);
            SpuConvertI16ToF32Simd(vwet.data(), vf.data(), frames * 2u);
            CHECK(((sor != 0) == (vor != 0) && vcl == scl && vcr == scr && vdry == sdry && (sw != 0) == (vw != 0) &&
                   vwet == swet && vf == sf));
        }
    }

    // Two-stage >>15 then >>14 shift precision check.
    std::array<i16, 16> p8{};
    p8.fill(8192);
    std::array<i16, 8> e8{};
    e8.fill(16384);
    const i32 exp_vol = (static_cast<i32>(static_cast<i16>(
                             (static_cast<i32>(GaussInterpolate(0u, 8192, 8192, 8192, 8192)) * 16384) >> 15)) *
                         8192) >>
                        14;
    std::array<i32, 8> sdl{};
    std::array<i32, 8> sdr{};
    std::array<i32, 8> srl{};
    std::array<i32, 8> srr{};
    std::array<i32, 8> vdl{};
    std::array<i32, 8> vdr{};
    std::array<i32, 8> vrl{};
    std::array<i32, 8> vrr{};
    const SpuVoiceMixBlockParams p2{p8.data(), e8.data(), 0u, 0u, 8u, 8192, 8192, true};
    SpuMixVoiceBlockScalar(p2, sdl.data(), sdr.data(), srl.data(), srr.data());
    SpuMixVoiceBlockSimd(p2, vdl.data(), vdr.data(), vrl.data(), vrr.data());
    CHECK((sdl[0] == exp_vol && vdl == sdl && vrl == sdl));
    e8.fill(16385);
    sdl.fill(0);
    vdl.fill(0);
    SpuMixVoiceBlockScalar(p2, sdl.data(), sdr.data(), srl.data(), srr.data());
    SpuMixVoiceBlockSimd(p2, vdl.data(), vdr.data(), vrl.data(), vrr.data());
    CHECK(vdl == sdl);
}

TEST_CASE("bof3::audio SEP sequencer, XA ring, StrStreamPlayer, STRMovie, >512KiB RAM, and >24 voices") {
    const auto blk = MakePulseBlock(0x12u, 0x06u);
    const auto blk_span = std::as_bytes(std::span<const u8>{blk});
    SPUSynth spu;
    spu.UploadRam(kSampleRamAddr, blk_span);
    SepProgramBank bank{};
    bank.programs[0] = {.sample_addr = kSampleRamAddr,
                        .loop_addr = kSampleRamAddr,
                        .adsr1 = kFastAttack,
                        .adsr2 = kFastRelease,
                        .valid = true};
    const std::array<u8, 12> score{0, 0x90, 60, 127, 24, 0x80, 60, 0, 0, 0xFF, 0x2F, 0};
    spu.LoadSepTrack(std::as_bytes(std::span<const u8>{score}), 48u, 500000u, bank);
    spu.StartSequencer(false);
    const auto xa_sec = MakeXaAudioSector();
    CHECK((spu.IsSequencerPlaying() && spu.PushXaSector(std::as_bytes(std::span<const u8>{xa_sec})) &&
           spu.QueuedXaSectors() == 1u));
    const AudioSynthNode node = spu.AsSynthNode();
    std::vector<f32> out48k(kTestRenderFrames * 2u, 0.0f);
    node.render_fn(node.userdata, out48k.data(), static_cast<u32>(kTestRenderFrames), 2u, kHostRate48k);
    CHECK((node.abi_version == ENGINE_AUDIO_SYNTH_ABI_VERSION &&
           std::ranges::any_of(out48k, [](f32 s) { return std::abs(s) > 1e-4f; }) && spu.QueuedXaSectors() == 0u));

    // StrStreamPlayer (memory + ByteSource) and STRMovie (IMovieSource).
    const auto v1 = MakeStrVideoSector(1u, 32u, 32u);
    const auto a1 = MakeXaAudioSector();
    const auto v2 = MakeStrVideoSector(2u, 32u, 32u);
    const auto a2 = MakeXaAudioSector();
    std::vector<u8> stream;
    for (const auto* sec : {&v1, &a1, &v2, &a2}) stream.insert(stream.end(), sec->begin(), sec->end());
    SPUSynth s1;
    SPUSynth s2;
    SPUSynth s3;
    StrStreamPlayer p1;
    StrStreamPlayer p2;
    p1.OpenMemoryView(std::as_bytes(std::span<const u8>{stream}), &s1);
    CHECK((p1.IsOpen() && p1.DecodeNextFrame() && p1.SectorsRead() == 1u && p1.CurrentFrame().rgba.size() == 4096u));
    CHECK((p1.DecodeNextFrame() && p1.DemuxedAudioSectors() == 1u && !p1.DecodeNextFrame() && p1.HasEnded() &&
           s1.QueuedXaSectors() == 2u && p1.PeakBitstreamBytes() < 4096u));
    io::MemorySource bsrc(std::as_bytes(std::span<const u8>{stream}));
    p2.OpenSource(bsrc, &s2);
    CHECK((p2.DecodeNextFrame() && p2.DecodeNextFrame() && !p2.DecodeNextFrame() && s2.QueuedXaSectors() == 2u));

    std::vector<byte> owned(std::as_bytes(std::span<const u8>{stream}).begin(),
                            std::as_bytes(std::span<const u8>{stream}).begin() + kStrSectorBytes * 3u);
    std::unique_ptr<::core::IMovieSource> mv = std::make_unique<STRMovie>(std::move(owned), &s3);
    std::vector<byte> rgba;
    CHECK((mv->Codec() == ::core::MovieCodec::AdapterStream && mv->DecodeNextFrameRgba(rgba) && rgba.size() == 4096u &&
           mv->DecodeNextFrameRgba(rgba) && s3.QueuedXaSectors() == 1u && !mv->DecodeNextFrameRgba(rgba) &&
           mv->HasEnded()));

    // >512KiB SampleBank + >24 voices.
    SPUSynth ext;
    CHECK((ext.AddSample(blk_span) >= kSpuRamBytes && ext.Ram().size() > kSpuRamBytes));
    constexpr u32 kHi = static_cast<u32>(kSpuRamBytes) + 0x4000u;
    ext.UploadRam(kHi, blk_span);
    ext.ReserveVoices(48u);
    ext.SetMainVolume(kFullVol, kFullVol);
    ext.SetReverbPreset(ReverbPreset::Hall);
    ext.SetReverbMasterEnable(true);
    ext.SetVoiceReverb(36u, true);
    ext.KeyOn(36u, {.start_addr = kHi,
                    .loop_addr = kHi,
                    .pitch = 0x1000u,
                    .vol_left = kFullVol,
                    .vol_right = kFullVol,
                    .adsr1 = kFastAttack,
                    .adsr2 = kFastRelease});
    std::vector<i16> pcm(kTestRenderFrames * 2u);
    ext.RenderStereoI16(pcm.data(), static_cast<u32>(kTestRenderFrames));
    CHECK((ext.IsVoiceActive(36u) && std::ranges::any_of(pcm, [](i16 s) { return s != 0; }) &&
           std::memcmp(ext.Ram().data() + kHi, blk.data(), blk.size()) == 0));
}

TEST_CASE("bof3::audio SPUSynth 48kHz parity, voice boundaries, chunk-boundary SEP, concurrency, and SPSC queue") {
    const auto blk = MakePulseBlock(0x11u, 0x06u);
    const auto blk_span = std::as_bytes(std::span<const u8>{blk});

    // Idle fast path + 48kHz chunked vs single-frame reference parity.
    for (bool hall : {false, true}) {
        SPUSynth idle;
        idle.SetReverbPreset(hall ? ReverbPreset::Hall : ReverbPreset::Off);
        idle.SetReverbMasterEnable(hall);
        std::vector<f32> out(1024u, 1.0f);
        idle.AsSynthNode().render_fn(idle.AsSynthNode().userdata, out.data(), 512u, 2u, kHostRate48k);
        CHECK(std::ranges::all_of(out, [](f32 s) { return s == 0.0f; }));
    }
    SPUSynth ref48;
    SPUSynth cb48;
    for (SPUSynth* s : {&ref48, &cb48}) {
        s->UploadRam(kSampleRamAddr, blk_span);
        s->SetMainVolume(kFullVol, kFullVol);
        s->SetReverbVolume(kFullVol, kFullVol);
        s->SetReverbPreset(ReverbPreset::Hall);
        s->SetReverbMasterEnable(true);
        s->SetEonMask(1u);
        s->KeyOn(kVoice0, {.start_addr = kSampleRamAddr,
                           .loop_addr = kSampleRamAddr,
                           .pitch = 0x1200u,
                           .vol_left = kFullVol / 2,
                           .vol_right = kFullVol / 3,
                           .adsr1 = kFastAttack,
                           .adsr2 = kFastRelease});
    }
    const auto n48 = cb48.AsSynthNode();
    const f64 step = static_cast<f64>(kSpuSampleRateHz) / static_cast<f64>(kHostRate48k);
    f64 pos = 0.0;
    std::array<i16, 2> prev{};
    std::array<i16, 2> curr{};
    ref48.RenderStereoI16(prev.data(), 1u);
    ref48.RenderStereoI16(curr.data(), 1u);
    f32 max_d = 0.0f;
    for (u32 frames : {1u, 17u, 256u, 512u, 1024u}) {
        std::vector<f32> out(frames * 2u);
        n48.render_fn(n48.userdata, out.data(), frames, 2u, kHostRate48k);
        for (u32 i = 0u; i < frames; ++i) {
            while (pos >= 1.0) {
                prev = curr;
                ref48.RenderStereoI16(curr.data(), 1u);
                pos -= 1.0;
            }
            const f32 t = static_cast<f32>(pos);
            max_d = std::max({max_d, std::abs(out[i * 2u] - (prev[0] + (curr[0] - prev[0]) * t) / 32768.0f),
                              std::abs(out[i * 2u + 1u] - (prev[1] + (curr[1] - prev[1]) * t) / 32768.0f)});
            pos += step;
        }
    }
    CHECK(max_d == 0.0f);

    // Scalar vs bulk/SIMD voice state parity across boundary pitches & one-shot/loop/keyoff.
    std::array<u8, kAdpcmBlockBytes * 4u> os{};
    std::array<u8, kAdpcmBlockBytes * 3u> lp{};
    for (usize b = 0u; b < 4u; ++b)
        std::memcpy(os.data() + b * 16u, MakePulseBlock(static_cast<u8>(0x11u + b), b == 3u ? 1u : 0u).data(), 16u);
    for (usize b = 0u; b < 3u; ++b) {
        u8 flags = 0u;
        if (b == 0u) {
            flags = 4u;
        } else if (b == 2u) {
            flags = 3u;
        }
        std::memcpy(lp.data() + b * 16u, MakePulseBlock(static_cast<u8>(0x21u + b), flags).data(), 16u);
    }
    auto verify_v = [&](ByteSpan sb, u16 pitch, u16 a1, u16 a2, bool ko) {
        SPUSynth r;
        SPUSynth a;
        r.UploadRam(kSampleRamAddr, sb);
        a.UploadRam(kSampleRamAddr, sb);
        r.SetMainVolume(kFullVol, kFullVol);
        a.SetMainVolume(kFullVol, kFullVol);
        VoiceParams vp{.start_addr = kSampleRamAddr,
                       .loop_addr = kSampleRamAddr,
                       .pitch = pitch,
                       .vol_left = kFullVol,
                       .vol_right = kFullVol / 2,
                       .adsr1 = a1,
                       .adsr2 = a2};
        r.KeyOn(0u, vp);
        a.KeyOn(0u, vp);
        constexpr std::array<u32, 5> kSeq{7u, 64u, 256u, 300u, 513u};
        for (usize i = 0u; i < kSeq.size(); ++i) {
            if (ko && i == 2u) {
                r.KeyOff(0u);
                a.KeyOff(0u);
            }
            std::vector<i16> rp(kSeq[i] * 2u);
            std::vector<i16> ap(kSeq[i] * 2u);
            r.RenderStereoI16Reference(rp.data(), kSeq[i]);
            a.RenderStereoI16(ap.data(), kSeq[i]);
            CHECK(ap == rp);
            CheckVoiceExact(a.VoiceStateSnapshot(0u), r.VoiceStateSnapshot(0u));
        }
    };
    for (u16 pitch : {u16{0}, u16{0x0800}, u16{0x1000}, u16{0x1337}, u16{0x3FFF}}) {
        verify_v(std::as_bytes(std::span<const u8>{os}), pitch, kFastAttack, 0x000Fu, false);
        verify_v(std::as_bytes(std::span<const u8>{lp}), pitch, kFastAttack, 0x000Fu, false);
        verify_v(std::as_bytes(std::span<const u8>{lp}), pitch, 0x1A5Fu, 0x1408u, true);
    }

    // Chunk-boundary SEP sequencer parity.
    SepProgramBank sbank{};
    sbank.programs[0] = {.sample_addr = kSampleRamAddr,
                         .loop_addr = kSampleRamAddr,
                         .adsr1 = 0x1A5Fu,
                         .adsr2 = 0x1408u,
                         .base_note = 60u,
                         .volume = 120u,
                         .valid = true};
    const auto mscore =
        std::to_array<u8>({1,  0x90, 60, 110,  2,    0x91, 67, 100,  3,    0xB0, 7,    80, 1, 0x80, 60,   0,    2, 0x90,
                           72, 127,  1,  0xFF, 0x51, 3,    4,  0x93, 0xE0, 2,    0x81, 67, 0, 2,    0xFF, 0x2F, 0});
    SPUSynth rsep;
    SPUSynth psep;
    for (SPUSynth* s : {&rsep, &psep}) {
        s->UploadRam(kSampleRamAddr, blk_span);
        s->SetMainVolume(kFullVol, kFullVol);
        s->SetReverbVolume(0x2000, 0x2000);
        s->SetReverbPreset(ReverbPreset::Hall);
        s->SetReverbMasterEnable(true);
        s->LoadSepTrack(std::as_bytes(std::span<const u8>{mscore}), 100u, 200000u, sbank);
        s->StartSequencer(false);
    }
    for (u32 fr : {33u, 512u, 777u, 600u}) {
        std::vector<i16> rp(fr * 2u);
        std::vector<i16> pp(fr * 2u);
        rsep.RenderStereoI16Reference(rp.data(), fr);
        psep.RenderStereoI16(pp.data(), fr);
        CHECK(pp == rp);
        CheckVoiceExact(psep.VoiceStateSnapshot(0u), rsep.VoiceStateSnapshot(0u));
        CheckVoiceExact(psep.VoiceStateSnapshot(1u), rsep.VoiceStateSnapshot(1u));
    }

    // SPSC full-ring guaranteed stop delivery + concurrent RT thread drain/reclaim.
    {
        SPUSynth q;
        q.UploadRam(kSampleRamAddr, blk_span);
        q.LoadSepTrack(std::as_bytes(std::span<const u8>{mscore}), 48u, 500000u, sbank);
        q.StartSequencer(true);
        q.KeyOn(0u,
                {.start_addr = kSampleRamAddr, .loop_addr = kSampleRamAddr, .adsr1 = kFastAttack, .adsr2 = 0x000Fu});
        std::array<i16, 128> tmp{};
        q.RenderStereoI16(tmp.data(), 64u);
        for (usize i = 0u; i < kSpuCommandRingCapacity + 64u; ++i) q.SetVoicePitch(0u, 0x1000u);
        CHECK(q.DroppedCommandCount() >= 64u);
        q.KeyOff(0u);
        q.StopSequencer();
        q.RenderStereoI16(tmp.data(), 64u);
        CHECK((q.VoiceStateSnapshot(0u).key_off && !q.IsSequencerPlaying()));
    }
    {
        SPUSynth c;
        const auto cn = c.AsSynthNode();
        std::atomic<bool> stop{false};
        std::thread rt([&] {
            std::array<f32, 512> b{};
            while (!stop.load(std::memory_order_acquire))
                cn.render_fn(cn.userdata, b.data(), 256u, 2u, kSpuSampleRateHz);
        });
        for (u32 i = 0u; i < 32u; ++i) {
            const u32 addr = c.AddSample(blk_span);
            c.ReserveVoices(24u + i);
            c.KeyOn(i, {.start_addr = addr, .loop_addr = addr, .adsr1 = kFastAttack, .adsr2 = kFastRelease});
            c.SetVoiceReverb(i, (i & 1u) != 0u);
            if ((i & 7u) == 0u) c.SetReverbPreset(ReverbPreset::Hall);
            c.KeyOff(i);
        }
        c.StopAllVoices();
        CHECK((c.WaitForDrain(500u) && c.AcknowledgedDrainSeq() >= 1u && c.PendingReclaimCount() == 0u));
        stop.store(true, std::memory_order_release);
        rt.join();
        CHECK((c.VoiceCount() >= 48u && c.Ram().size() > kSpuRamBytes));
    }
}

TEST_CASE("bof3::audio rational VBlank clock, XA 7-phase FIR/ramp/decay, full SPU snapshot, and FmvStage timing") {
    // 1. Exact rational PS1 VBlank audio clock (NTSC & PAL over 1,000 VBlanks, 0 drift).
    {
        constexpr u32 kVBlanks = 1000u;
        AudioClockState ntsc{};
        u64 ntsc_sum = 0u;
        for (u32 i = 0u; i < kVBlanks; ++i) {
            const u32 frames = StepVBlankAudioFrames(ntsc);
            if (i == 0u) {
                CHECK((frames >= 672u && frames <= 673u));
            } else {
                CHECK((frames == 737u || frames == 738u));
            }
            ntsc_sum += frames;
        }
        const u64 ntsc_expected = (u64{44100u} * u64{3413u} * (u64{240u} + u64{999u} * u64{263u})) / u64{53693175u};
        CHECK(ntsc_sum == ntsc_expected);

        AudioClockState pal{.remainder = 0u, .pal = true, .first_field = true};
        u64 pal_sum = 0u;
        for (u32 i = 0u; i < kVBlanks; ++i) {
            const u32 frames = StepVBlankAudioFrames(pal);
            CHECK((frames == 886u || frames == 887u));
            pal_sum += frames;
        }
        const u64 pal_expected = (u64{44100u} * u64{314u} * u64{3406u} * u64{1000u}) / u64{53203425u};
        CHECK(pal_sum == pal_expected);

        SPUSynth clk_spu;
        std::vector<i16> vb_pcm;
        const u32 vb0 = clk_spu.RenderVBlankI16(vb_pcm);
        CHECK((vb0 == 672u && vb_pcm.size() == usize{vb0} * 2u && !clk_spu.AudioClock().first_field));
    }

    // 2. XA 7-phase zig-zag FIR resampler + 32-sample gain ramp + 64-sample underrun decay (including 8-bit XA).
    {
        const auto sec8_stereo = MakeXa8BitConstantSector(true, false, 0x40u);
        SPUSynth spu;
        spu.SetMainVolume(kFullVol, kFullVol);
        spu.SetXaVolume(kFullVol, kFullVol);
        REQUIRE(spu.PushXaSector(std::as_bytes(std::span<const u8>{sec8_stereo})));

        constexpr u32 kTotalFrames = 1400u;
        std::vector<i16> pcm(kTotalFrames * 2u, 0);
        spu.RenderStereoI16(pcm.data(), kTotalFrames);

        // Gain ramp: after FIR warms up (around frame 20), amplitude grows into steady state (> frame 40).
        CHECK(std::abs(static_cast<i32>(pcm[20u * 2u])) < std::abs(static_cast<i32>(pcm[100u * 2u])));
        CHECK(std::abs(static_cast<i32>(pcm[100u * 2u])) > 2000);

        // Underrun decay: 1008 stereo frames at 37.8 kHz -> 1176 frames at 44.1 kHz, followed by 64-sample smooth
        // decay.
        u32 decay_nonzero = 0u;
        for (u32 f = 1176u; f < 1245u; ++f) {
            if (pcm[f * 2u] != 0) ++decay_nonzero;
        }
        CHECK(decay_nonzero >= 32u);
        CHECK(std::abs(static_cast<i32>(pcm[1210u * 2u])) < std::abs(static_cast<i32>(pcm[1180u * 2u])));
        CHECK((pcm[1300u * 2u] == 0 && pcm[1399u * 2u] == 0));

        // 8-bit mono at 18.9 kHz (half-rate, each decoded sample doubled into FIR ring).
        const auto sec8_mono18 = MakeXa8BitConstantSector(false, true, 0x38u);
        SPUSynth spu18;
        spu18.SetMainVolume(kFullVol, kFullVol);
        spu18.SetXaVolume(kFullVol, kFullVol);
        REQUIRE(spu18.PushXaSector(std::as_bytes(std::span<const u8>{sec8_mono18})));
        std::vector<i16> pcm18(2048u * 2u, 0);
        spu18.RenderStereoI16(pcm18.data(), 2048u);
        CHECK(std::abs(static_cast<i32>(pcm18[500u * 2u])) > 1000);
    }

    // 3. Full SPU deterministic snapshot & restore (mid-note + reverb tail + XA stream + atomic rollback).
    {
        const auto blk = MakePulseBlock(0x11u, 0x06u);
        const auto xa_sec = MakeXa8BitConstantSector(true, false, 0x30u);
        SPUSynth spu;
        spu.UploadRam(kSampleRamAddr, std::as_bytes(std::span<const u8>{blk}));
        spu.SetMainVolume(kFullVol, kFullVol);
        spu.SetReverbVolume(0x2800, 0x2800);
        spu.SetReverbPreset(ReverbPreset::Hall);
        spu.SetReverbMasterEnable(true);
        spu.SetEonMask(1u);
        spu.SetXaVolume(0x2000, 0x2000);
        spu.KeyOn(kVoice0, {.start_addr = kSampleRamAddr,
                            .loop_addr = kSampleRamAddr,
                            .pitch = 0x1150u,
                            .vol_left = kFullVol / 2,
                            .vol_right = kFullVol / 2,
                            .adsr1 = kFastAttack,
                            .adsr2 = 0x000Fu});
        REQUIRE(spu.PushXaSector(std::as_bytes(std::span<const u8>{xa_sec})));

        std::vector<i16> warmup;
        (void)spu.RenderVBlankI16(warmup);
        (void)spu.RenderVBlankI16(warmup);

        std::vector<byte> snap;
        REQUIRE(spu.SaveFullState(snap));
        REQUIRE(!snap.empty());

        std::vector<i16> expected(kTestRenderFrames * 2u, 0);
        spu.RenderStereoI16(expected.data(), static_cast<u32>(kTestRenderFrames));
        CHECK(std::ranges::any_of(expected, [](i16 s) { return s != 0; }));

        // Diverge live state significantly before restoring.
        spu.KeyOff(kVoice0);
        spu.SetMainVolume(0x0400, 0x0400);
        std::vector<i16> diverge(kTestRenderFrames * 2u, 0);
        spu.RenderStereoI16(diverge.data(), static_cast<u32>(kTestRenderFrames));

        REQUIRE(spu.RestoreFullState(snap));
        std::vector<i16> replayed(kTestRenderFrames * 2u, 0);
        spu.RenderStereoI16(replayed.data(), static_cast<u32>(kTestRenderFrames));
        CHECK(replayed == expected);

        // Truncated/corrupt restores return false without mutating live SPU state.
        SPUSynth twin;
        twin.UploadRam(kSampleRamAddr, std::as_bytes(std::span<const u8>{blk}));
        REQUIRE(spu.RestoreFullState(snap));
        REQUIRE(twin.RestoreFullState(snap));

        CHECK_FALSE(spu.RestoreFullState(ByteSpan{snap}.first(snap.size() / 2u)));
        std::vector<byte> bad_magic = snap;
        bad_magic[0] ^= byte{0xFFu};
        CHECK_FALSE(spu.RestoreFullState(bad_magic));
        std::vector<byte> bad_ver = snap;
        bad_ver[4] ^= byte{0x01u};
        CHECK_FALSE(spu.RestoreFullState(bad_ver));
        std::vector<byte> extra = snap;
        extra.push_back(byte{0xAAu});
        CHECK_FALSE(spu.RestoreFullState(extra));

        std::vector<i16> after_fail(512u * 2u, 0);
        std::vector<i16> twin_out(512u * 2u, 0);
        spu.RenderStereoI16(after_fail.data(), 512u);
        twin.RenderStereoI16(twin_out.data(), 512u);
        CHECK(after_fail == twin_out);
    }

    // 4. FmvStage 2-VSync cadence, separate decoded vs presented counts, skip on Start/Confirm, ignore Cancel/D-pad.
    {
        using namespace bof3::ui::title;
        const auto f1 = MakeStrVideoSector(1u, 32u, 32u);
        const auto f2 = MakeStrVideoSector(2u, 32u, 32u);
        const auto f3 = MakeStrVideoSector(3u, 32u, 32u);
        std::vector<byte> str_bytes;
        str_bytes.reserve(kStrSectorBytes * 3u);
        for (const auto* sec : {&f1, &f2, &f3}) {
            const auto sp = std::as_bytes(std::span<const u8>{*sec});
            str_bytes.insert(str_bytes.end(), sp.begin(), sp.end());
        }

        FmvStage fmv;
        REQUIRE(fmv.OpenSource(std::make_unique<io::MemorySource>(str_bytes)));
        CHECK((fmv.Status() == FmvStatus::Playing && fmv.DecodedFrames() == 1u && fmv.PresentedFrameCount() == 0u));

        sim::RenderFrameOutput rframe{};
        fmv.Render(rframe, 4.0f / 3.0f);
        CHECK((fmv.PresentedFrameCount() == 1u && fmv.DecodedFrames() == 1u && rframe.images.size() == 1u));

        // Cancel & D-pad must be ignored; tick 1 of 2 keeps DecodedFrames at 1.
        constexpr u32 kIgnoredMask =
            sim::HostInputCancel | sim::HostInputUp | sim::HostInputDown | sim::HostInputLeft | sim::HostInputRight;
        CHECK(fmv.Tick(kIgnoredMask) == FmvStatus::Playing);
        CHECK(fmv.DecodedFrames() == 1u);
        fmv.Render(rframe, 4.0f / 3.0f);
        CHECK((fmv.PresentedFrameCount() == 2u && fmv.DecodedFrames() == 1u));

        // Tick 2 of 2 decodes frame 2 while presented count advances independently.
        CHECK(fmv.Tick(0u) == FmvStatus::Playing);
        CHECK(fmv.DecodedFrames() == 2u);
        fmv.Render(rframe, 4.0f / 3.0f);
        CHECK((fmv.PresentedFrameCount() == 3u && fmv.DecodedFrames() == 2u));

        // Skip on Start (HostInputMenu).
        CHECK(fmv.Tick(sim::HostInputMenu) == FmvStatus::Skipped);

        // Re-open and verify skip on Confirm (Cross / HostInputConfirm).
        REQUIRE(fmv.OpenSource(std::make_unique<io::MemorySource>(str_bytes)));
        CHECK(fmv.PresentedFrameCount() == 0u);
        CHECK(fmv.Tick(sim::HostInputConfirm) == FmvStatus::Skipped);
    }
}

TEST_CASE("SPUSynth: StudioFloat32 mastering, 240 Hz StudioHd wet HPF, ducking, and Hardware16 0-LSB parity") {
    using bof3::extras::StudioHdReverb;
    using core::dsp::StereoLookaheadLimiter;

    // 1. StudioHdReverb 240.00 Hz wet-only high-pass attenuates 60 Hz strongly while passing 1 kHz cleanly.
    {
        auto measure_wet_rms = [](f32 freq_hz) -> f32 {
            StudioHdReverb rev{};
            rev.Reset();
            constexpr u32 kFrames = 4096u;
            std::vector<i16> in_l(kFrames, 0);
            std::vector<i16> in_r(kFrames, 0);
            std::vector<i32> out_l(kFrames, 0);
            std::vector<i32> out_r(kFrames, 0);
            const f32 step = 2.0f * std::numbers::pi_v<f32> * freq_hz / StudioHdReverb::kSampleRateHz;
            for (u32 i = 0u; i < kFrames; ++i) {
                const i16 s = static_cast<i16>(std::round(std::sin(static_cast<f32>(i) * step) * 16000.0f));
                in_l[i] = s;
                in_r[i] = s;
            }
            rev.ProcessBlock(in_l.data(), in_r.data(), out_l.data(), out_r.data(), kFrames, 0x3FFFu, 0x3FFFu);
            f64 energy = 0.0;
            constexpr u32 kStart = 2048u;
            for (u32 i = kStart; i < kFrames; ++i) {
                const f64 v = static_cast<f64>(out_l[i]) / 32768.0;
                energy += v * v;
            }
            return static_cast<f32>(std::sqrt(energy / static_cast<f64>(kFrames - kStart)));
        };

        const f32 rms_60 = measure_wet_rms(60.0f);
        const f32 rms_1k = measure_wet_rms(1000.0f);
        CHECK(rms_1k > 0.01f);
        CHECK(rms_60 < rms_1k * 0.45f);
    }

    // 2. Hardware16 0-LSB exact parity with classic SPU output (even with ducking flag enabled or after quality
    // toggle).
    {
        const auto blk = MakePulseBlock(0x10u, 0x02u);
        SPUSynth classic;
        SPUSynth hw16;
        classic.UploadRam(kSampleRamAddr, std::as_bytes(std::span<const u8>{blk}));
        hw16.UploadRam(kSampleRamAddr, std::as_bytes(std::span<const u8>{blk}));

        // Exercise switching to StudioFloat32 and back to Hardware16 before rendering.
        hw16.SetMixQuality(AudioMixQuality::StudioFloat32);
        CHECK(hw16.MixQuality() == AudioMixQuality::StudioFloat32);
        hw16.SetMixQuality(AudioMixQuality::Hardware16);
        CHECK(hw16.MixQuality() == AudioMixQuality::Hardware16);
        hw16.SetSfxDuckingEnabled(true);
        CHECK(hw16.SfxDuckingEnabled());

        const VoiceParams vp{kSampleRamAddr, kSampleRamAddr, 0x1000u, kFullVol, kFullVol, kFastAttack, kFastRelease};
        classic.SetReverbPreset(ReverbPreset::Hall);
        classic.SetReverbMasterEnable(true);
        classic.SetVoiceReverb(kVoice0, true);
        classic.KeyOn(kVoice0, vp);

        hw16.SetReverbPreset(ReverbPreset::Hall);
        hw16.SetReverbMasterEnable(true);
        hw16.SetVoiceReverb(kVoice0, true);
        hw16.KeyOn(kVoice0, vp);

        std::vector<i16> classic_out(kTestRenderFrames * 2u, 0);
        std::vector<i16> hw16_out(kTestRenderFrames * 2u, 0);
        classic.RenderStereoI16(classic_out.data(), static_cast<u32>(kTestRenderFrames));
        hw16.RenderStereoI16(hw16_out.data(), static_cast<u32>(kTestRenderFrames));
        CHECK(hw16_out == classic_out);
    }

    // 3. StudioFloat32 -1.313 dBTP true-peak ceiling on hot multi-voice impulses.
    {
        const auto blk = MakePulseBlock(0x00u, 0x02u);
        SPUSynth studio;
        studio.UploadRam(kSampleRamAddr, std::as_bytes(std::span<const u8>{blk}));
        studio.SetMixQuality(AudioMixQuality::StudioFloat32);
        studio.SetMainVolume(0x7FFF, 0x7FFF);
        const VoiceParams hot_vp{kSampleRamAddr, kSampleRamAddr, 0x1000u, 0x7FFF, 0x7FFF, kFastAttack, kFastRelease};
        for (u32 v = 0u; v < 4u; ++v) studio.KeyOn(v, hot_vp);

        std::vector<i16> pcm(kTestRenderFrames * 2u, 0);
        studio.RenderStereoI16(pcm.data(), static_cast<u32>(kTestRenderFrames));
        f32 max_tp = 0.0f;
        for (usize i = 3u; i < kTestRenderFrames; ++i) {
            const auto to_f = [](i16 s) noexcept { return static_cast<f32>(s) / 32768.0f; };
            max_tp = std::max(
                max_tp, StereoLookaheadLimiter::EstimateTruePeak4(to_f(pcm[(i - 3u) * 2u]), to_f(pcm[(i - 2u) * 2u]),
                                                                  to_f(pcm[(i - 1u) * 2u]), to_f(pcm[i * 2u])));
        }
        CHECK(max_tp > 0.1f);
        CHECK(max_tp <= 0.865f);
    }

    // 4. StudioFloat32 SFX impact ducking attenuates XA BGM during the 100 ms hold window.
    {
        const auto sfx_blk = MakePulseBlock(0x00u, 0x01u); // One-shot SFX impulse block.
        // Build an AC 8-bit stereo XA sector (~1 kHz square wave) so it passes the 12 Hz master DC blocker cleanly.
        auto xa_sec = MakeXa8BitConstantSector(true, false, 0x40u);
        {
            namespace xa = bof3::assets::codecs::xa;
            for (usize g = 0u; g < xa::kSoundGroupsPerSector; ++g) {
                const usize base = xa::kSubheaderBytes + g * xa::kSoundGroupBytes;
                for (usize i = 0u; i < xa::kSamplesPerBlock; ++i) {
                    const u8 val = ((i / 7u) % 2u == 0u) ? 0x40u : 0xC0u;
                    for (usize u = 0u; u < xa::kBlocksPerGroup8Bit; ++u) xa_sec[base + 16u + i * 4u + u] = val;
                }
            }
        }
        const auto xa_span = std::as_bytes(std::span<const u8>{xa_sec});

        auto render_with_ducking = [&](bool enable_ducking) -> f32 {
            SPUSynth spu;
            spu.UploadRam(kSampleRamAddr, std::as_bytes(std::span<const u8>{sfx_blk}));
            spu.SetMixQuality(AudioMixQuality::StudioFloat32);
            spu.SetSfxDuckingEnabled(enable_ducking);
            spu.SetXaVolume(kFullVol, kFullVol);
            for (u32 s = 0u; s < 6u; ++s) (void)spu.PushXaSector(xa_span);

            const VoiceParams sfx_vp{kSampleRamAddr, kSampleRamAddr, 0x1000u,     0x7FFF,
                                     0x7FFF,         kFastAttack,    kFastRelease};
            spu.KeyOn(kVoice0, sfx_vp);

            constexpr u32 kFrames = 4096u;
            std::vector<i16> pcm(kFrames * 2u, 0);
            spu.RenderStereoI16(pcm.data(), kFrames);
            // Measure RMS in the hold window after the short one-shot SFX block finishes (frames 2000..3500).
            f64 energy = 0.0;
            constexpr u32 kWinStart = 2000u;
            constexpr u32 kWinEnd = 3500u;
            for (u32 i = kWinStart; i < kWinEnd; ++i) {
                const f64 v = static_cast<f64>(pcm[static_cast<usize>(i) * 2u]) / 32768.0;
                energy += v * v;
            }
            return static_cast<f32>(std::sqrt(energy / static_cast<f64>(kWinEnd - kWinStart)));
        };

        const f32 rms_unducked = render_with_ducking(false);
        const f32 rms_ducked = render_with_ducking(true);
        CHECK(rms_unducked > 0.01f);
        CHECK(rms_ducked < rms_unducked * 0.70f);
    }
}
