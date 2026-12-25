#include <bof3/render/ui/fmv_stage.hpp>
#include <bof3/render/ui/title_overlay.hpp>
#include <engine/core/fs/directory_mount.hpp>
#include <engine/core/iso/iso_mount.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <array>
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <vector>

using namespace bof3;
using namespace bof3::ui::title;
using namespace core;

namespace {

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

std::vector<byte> MakeSyntheticStrMovie(u32 frames, u16 width, u16 height) {
    std::vector<byte> out;
    out.reserve(usize{frames} * audio::kStrSectorBytes);
    const usize mb_cols = (static_cast<usize>(width) + 15u) / 16u;
    const usize mb_rows = (static_cast<usize>(height) + 15u) / 16u;
    const usize total_blocks = mb_cols * mb_rows * 6u;

    for (u32 f = 1u; f <= frames; ++f) {
        std::array<u8, audio::kStrSectorBytes> sec{};
        sec[0] = 1u;
        sec[1] = 1u;
        sec[2] = 0x02u; // video
        sec[3] = 0x00u;
        std::memcpy(sec.data() + 4u, sec.data(), 4u);

        u8* data = sec.data() + 8u;
        WriteLe32(data + 0u, audio::kStrSectorMagic);
        WriteLe16(data + 4u, 0u);
        WriteLe16(data + 6u, 1u);
        WriteLe32(data + 8u, f);
        WriteLe16(data + 16u, width);
        WriteLe16(data + 18u, height);
        WriteLe16(data + 20u, 1u);
        WriteLe16(data + 22u, audio::kStrFrameMagic);
        WriteLe16(data + 26u, 2u);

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
            push_bits((b % 6u) >= 2u ? 80u : 0u, 10u);
            push_bits(0x02u, 2u);
        }
        if (bit_count > 0u) words.push_back(static_cast<u16>((bit_buf << (16u - bit_count)) & 0xFFFFu));

        const u32 payload_bytes = static_cast<u32>(8u + words.size() * 2u);
        WriteLe32(data + 12u, payload_bytes);
        u8* bs = data + audio::kStrVideoHeaderBytes;
        WriteLe16(bs + 0u, static_cast<u16>(words.size()));
        WriteLe16(bs + 2u, audio::kStrFrameMagic);
        WriteLe16(bs + 4u, 1u);
        WriteLe16(bs + 6u, 2u);
        for (usize w = 0u; w < words.size(); ++w) {
            WriteLe16(bs + 8u + w * 2u, words[w]);
        }

        const auto* raw = reinterpret_cast<const byte*>(sec.data());
        out.insert(out.end(), raw, raw + sec.size());
    }
    return out;
}

} // namespace

TEST_CASE("bof3_title streams STR FMV via io::Vfs without fake CAPCOM text quads") {
    io::Vfs vfs{};
    auto mount = io::MakeMemoryMount({{Str{kCapcomLogoStrPath}, MakeSyntheticStrMovie(2u, 32u, 32u)}});
    REQUIRE(mount.has_value());
    vfs.Add(*mount);

    TitleOverlay overlay{};
    overlay.Reset("Ryu", &vfs);
    REQUIRE(overlay.Stage() == TitleStage::LogoFmv);
    CHECK(overlay.Fmv().DecodedFrames() == 1u);

    sim::RenderFrameOutput frame{};
    ui::ChromeDrawBuffer chrome{};
    ui::BitmapFontMetrics metrics{};
    TitleConfigOptions opts{};
    overlay.Render(frame, chrome, {}, metrics, 4.0f / 3.0f, opts);

    // Must emit a real decoded video image and ZERO fake "CAPCOM" text labels.
    REQUIRE(frame.images.size() == 1u);
    CHECK(frame.images[0].width == 32u);
    CHECK(frame.images[0].height == 32u);
    CHECK(chrome.labels.empty());
    CHECK(frame.labels.empty());

    // Pressing Confirm skips LogoFmv straight into TitleScreen.
    Str hero = "Ryu";
    const auto out = overlay.Tick(0u, sim::HostInputConfirm, hero, opts);
    CHECK(out.stage_changed);
    CHECK(overlay.Stage() == TitleStage::TitleScreen);
}

TEST_CASE("bof3_title authentic boot flow: Title -> StartMenu -> NameEntry -> Config -> NewGame and LoadBrowser") {
    TitleOverlay overlay{};
    overlay.Reset("Ryu", nullptr);
    REQUIRE(overlay.Stage() == TitleStage::TitleScreen);

    Str hero = "Ryu";
    TitleConfigOptions opts{};

    // Skip intro pan -> WaitStart, then press Start -> FadeOut -> StartMenu.
    (void)overlay.Tick(0u, sim::HostInputConfirm, hero, opts);
    CHECK(overlay.AnimPhase() == TitleAnimPhase::WaitStart);
    (void)overlay.Tick(0u, sim::HostInputConfirm, hero, opts);
    for (u32 i = 0u; i < 20u && overlay.Stage() == TitleStage::TitleScreen; ++i) {
        (void)overlay.Tick(0u, 0u, hero, opts);
    }
    REQUIRE(overlay.Stage() == TitleStage::StartMenu);

    // Select Load Game (down + confirm) -> LoadBrowser across Port 1 & Port 2.
    (void)overlay.Tick(sim::HostInputDown, 0u, hero, opts);
    (void)overlay.Tick(0u, sim::HostInputConfirm, hero, opts);
    REQUIRE(overlay.Stage() == TitleStage::LoadBrowser);

    // Populate Port 2 slot 15 and select it via Port toggle + cursor wrap.
    save::RetailSaveData sd{};
    sd.area_id = 24u;
    sd.characters[0].level = 5u;
    std::memcpy(sd.characters[0].name, "Ryu\0\0", 5u);
    save::FinalizeRetailSaveData(sd);
    overlay.MemoryCards().SelectPort(save::MemoryCardPort::Port2);
    overlay.MemoryCards().SelectSlot(15u);
    REQUIRE(overlay.MemoryCards().SaveToSelected(sd).has_value());

    overlay.MemoryCards().SelectPort(save::MemoryCardPort::Port1);
    overlay.MemoryCards().SelectSlot(1u);
    (void)overlay.Tick(sim::HostInputRight, 0u, hero, opts); // Port 2
    (void)overlay.Tick(sim::HostInputUp, 0u, hero, opts);    // wrap to slot 15
    const auto load_out = overlay.Tick(0u, sim::HostInputConfirm, hero, opts);
    CHECK(load_out.result == TitleFlowResult::LoadSaveSlot);
    CHECK(load_out.load_port == save::MemoryCardPort::Port2);
    CHECK(load_out.load_slot == 15u);

    // Cancel back to StartMenu -> New Game -> NameEntry -> Config -> EnterNewGame.
    (void)overlay.Tick(0u, sim::HostInputCancel, hero, opts);
    REQUIRE(overlay.Stage() == TitleStage::StartMenu);
    (void)overlay.Tick(sim::HostInputUp, 0u, hero, opts);
    (void)overlay.Tick(0u, sim::HostInputConfirm, hero, opts);
    REQUIRE(overlay.Stage() == TitleStage::NameEntry);

    (void)overlay.Tick(0u, sim::HostInputMenu, hero, opts);
    REQUIRE(overlay.Stage() == TitleStage::Config);
    (void)overlay.Tick(sim::HostInputRight, 0u, hero, opts); // change Msg Speed
    CHECK(opts.message_speed == 2u);
    const auto start_out = overlay.Tick(0u, sim::HostInputMenu, hero, opts);
    CHECK(start_out.result == TitleFlowResult::EnterNewGame);
}

TEST_CASE("bof3_title streams real LOGO/CAPCOM30.STR from BOF3_DISC (.cue) and BOF3_DISC_DIR") {
    const auto verify_mount = [](const std::shared_ptr<const io::Mount>& mount) {
        io::Vfs vfs{};
        vfs.Add(mount);
        audio::SPUSynth spu{};
        FmvStage fmv{};
        fmv.SetTicksPerVideoFrame(1u);
        REQUIRE(fmv.OpenFromVfs(vfs, kCapcomLogoStrPath, &spu));
        CHECK(fmv.IsPlaying());
        CHECK(fmv.CurrentFrame().width == 320u);
        CHECK(fmv.CurrentFrame().height == 240u);

        for (u32 i = 0u; i < 5u && fmv.IsPlaying(); ++i) {
            (void)fmv.Tick(0u);
        }
        CHECK(fmv.DecodedFrames() >= 2u);

        sim::RenderFrameOutput frame{};
        fmv.Render(frame, 4.0f / 3.0f);
        REQUIRE(frame.images.size() == 1u);
        CHECK(frame.images[0].width == 320u);
        CHECK(frame.images[0].height == 240u);
        CHECK(frame.images[0].view.size() == 320u * 240u * 4u);
        const auto* const first_ptr = frame.images[0].view.data();
        CHECK(frame.labels.empty());

        // Re-rendering the same decoded frame reuses the same scratch address.
        sim::RenderFrameOutput frame_same{};
        fmv.Render(frame_same, 4.0f / 3.0f);
        REQUIRE(frame_same.images.size() == 1u);
        CHECK(frame_same.images[0].view.data() == first_ptr);

        // Advancing to a new decoded frame rotates the scratch slot so upload caches detect the update.
        const u32 prev_decoded = fmv.DecodedFrames();
        for (u32 i = 0u; i < 4u && fmv.IsPlaying() && fmv.DecodedFrames() == prev_decoded; ++i) {
            (void)fmv.Tick(0u);
        }
        if (fmv.DecodedFrames() != prev_decoded) {
            sim::RenderFrameOutput frame_next{};
            fmv.Render(frame_next, 4.0f / 3.0f);
            REQUIRE(frame_next.images.size() == 1u);
            CHECK(frame_next.images[0].view.data() != first_ptr);
        }
    };

    if (const char* disc_dir = std::getenv("BOF3_DISC_DIR"); disc_dir != nullptr && disc_dir[0] != '\0') {
        if (std::filesystem::exists(disc_dir)) {
            auto m = platform::MakeDirectoryMount(disc_dir);
            REQUIRE(m.has_value());
            verify_mount(*m);
        }
    }
    if (const char* disc_cue = std::getenv("BOF3_DISC"); disc_cue != nullptr && disc_cue[0] != '\0') {
        if (std::filesystem::exists(disc_cue)) {
            auto m = std::filesystem::is_directory(disc_cue) ? platform::MakeDirectoryMount(disc_cue)
                                                             : platform::MakeIsoMount(disc_cue);
            REQUIRE(m.has_value());
            verify_mount(*m);
        }
    }
}
