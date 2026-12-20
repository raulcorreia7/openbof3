#include <bof3/session.hpp>
#include <bof3/session_controls.hpp>

#include "cards.hpp"
#include "console/cdrom/disc.h"
#include "console/kernel/psyq_ext.h"
#include "console/kernel/vsync.h"
#include "console/pad_bits.h"
#include "console/spu/audio.h"
#include "game/descriptor.h"
#include "runtime/machine.h"
#include "session_actor_turn.h"
#include "session_disc.hpp"
#include "software.inc"

// Match Enhanced's console aspect for the USA disc.
float frontend::SoftwareVideo::aspect() const {
    const auto horizontal = m_gpu.disp_horiz > 0 ? static_cast<float>(m_gpu.disp_horiz) : 256.f;
    const auto vertical = m_vertical > 0 ? static_cast<float>(m_vertical) : 240.f;
    return (4.f / 3.f) * (horizontal / 280.f) * (240.f / vertical);
}

namespace frontend {
namespace {
void write_rgba(std::uint8_t* out, Word color) noexcept {
    out[0] = static_cast<std::uint8_t>(color >> 16);
    out[1] = static_cast<std::uint8_t>(color >> 8);
    out[2] = static_cast<std::uint8_t>(color);
    out[3] = 255;
}

void write_block(std::uint8_t* out, std::size_t stride, const DetailBlock& block, bool enabled, Pixel native) noexcept {
    const auto flat = enabled ? ExpandRgb5551(native) : 0u;
    if (!enabled || !block.active) {
        for (int row = 0; row < 4; ++row)
            for (int col = 0; col < 4; ++col) write_rgba(out + row * stride + col * 4, flat);
        return;
    }
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col)
            write_rgba(out + row * stride + col * 4, ExpandRgb5551(block.pixels[row * 4 + col]));
}
} // namespace

// Fifteen-bit colors store red in the low bits. Packed movie rows use byte-addressed RGB.
void SoftwareVideo::rgba(std::span<std::uint8_t> pixels) const {
    if (display_scale() == 4) {
        const auto stride = static_cast<std::size_t>(m_gpu.disp_w) * 16;
        for (int y = 0; y < m_gpu.disp_h; ++y) {
            for (int x = 0; x < m_gpu.disp_w; ++x) {
                const auto index = Address(m_gpu.disp_x + x, m_gpu.disp_y + y);
                write_block(pixels.data() + x * 16, stride, textures.detail[index], m_gpu.disp_on, m_vram[index]);
            }
            pixels = pixels.subspan(stride * 4);
        }
        return;
    }
    for (int y = 0; y < m_gpu.disp_h; ++y) {
        for (int x = 0; x < m_gpu.disp_w; ++x) {
            const auto color = !m_gpu.disp_on ? 0u
                               : m_gpu.display_rgb24
                                   ? DisplayPixel24(x, y)
                                   : ExpandRgb5551(m_vram[Address(m_gpu.disp_x + x, m_gpu.disp_y + y)]);
            write_rgba(pixels.data(), color);
            pixels = pixels.subspan(4);
        }
    }
}

} // namespace frontend

namespace {
std::uint16_t buttons(const bof3::SessionPad& pad) {
    using namespace psx::PadBit;
    return (pad.up ? kUp : 0) | (pad.down ? kDown : 0) | (pad.left ? kLeft : 0) | (pad.right ? kRight : 0) |
           (pad.confirm ? kCross : 0) | (pad.cancel ? kCircle : 0) | (pad.menu ? kStart : 0) |
           (pad.select ? kSelect : 0) | (pad.west ? kSquare : 0) | (pad.north ? kTriangle : 0) |
           (pad.previous ? kL1 : 0) | (pad.next ? kR1 : 0) | (pad.action ? kL2 : 0) | (pad.leader ? kR2 : 0) |
           (pad.l3 ? kL3 : 0) | (pad.r3 ? kR3 : 0);
}

struct Playback {
    std::unique_ptr<bof3::transition::SessionDiscSource> disc;
    bof3::SessionDisc access{};
    frontend::SoftwareVideo video;
    std::unique_ptr<machine::Machine> machine;
    bool pending_display{};
};

bool tick(void* instance, const bof3::SessionPad* input, bof3::SessionFrame* frame) noexcept {
    try {
        if (!instance || !input || !frame || !input->controls || !input->controls->valid()) return false;
        auto& self = *static_cast<Playback*>(instance);
        // A resolver must not recursively advance the same machine while it is drawing.
        if (self.video.textures.bindings.resolve) return false;
        // A game fiber can suspend between ticks. Never retain a caller's context across a yield.
        auto& console = *psx::ActiveConsole();
        struct Unbind {
            psx::Console& console;
            frontend::SoftwareVideo& video;
            ~Unbind() {
                console.controls = nullptr;
                video.textures.bindings = {};
            }
        } unbind{console, self.video};
        self.video.textures.bind(input->textures);
        console.controls = input->controls;
        self.disc->seal();
        const auto step = self.machine->RunVBlank({.port1 = buttons(*input)});
        if (!step.running) return false;
        const auto samples = self.machine->Audio();
        const auto installed = self.machine->Images().Installed();
        *frame = {.ticks = step.vsync,
                  .last_image = installed.empty() ? nullptr : installed.back()->name,
                  .samples = samples.data(),
                  .sample_count = static_cast<std::uint32_t>(samples.size()),
                  .stub_count = static_cast<std::uint32_t>(psx::StubHits().size())};
        self.pending_display |= step.presented;
        return true;
    } catch (...) {
        return false;
    }
}

bool present(void* instance, void* context, bof3::Session::AcquireDisplay acquire) noexcept {
    try {
        if (!instance || !acquire) return false;
        auto& self = *static_cast<Playback*>(instance);
        if (!self.pending_display) return true;
        const auto view = self.video.GetFrameInfo();
        if (view.display_w <= 0 || view.display_h <= 0) return false;
        const auto scale = self.video.display_scale();
        const auto width = static_cast<std::uint32_t>(view.display_w) * scale;
        const auto height = static_cast<std::uint32_t>(view.display_h) * scale;
        auto* target = acquire(context, width, height, self.video.aspect());
        if (!target) return false;
        self.video.rgba({target, static_cast<std::size_t>(width) * height * 4});
        self.pending_display = false;
        return true;
    } catch (...) {
        return false;
    }
}
} // namespace

extern "C" bool bof3_open_session(const char* path, bof3::Session* session) noexcept {
    if (!session || session->abi_version != bof3::Session::version || session->struct_size < sizeof(*session))
        return false;
    using Error = bof3::Session::OpenError;
    session->open_error = Error::Startup;
    try {
        const auto& game = game::GameDescriptor();
        auto self = std::make_unique<Playback>();
        session->open_error = Error::Media;
        if (!path || !*path) return false;
        auto source = psx::LocateDisc(path, {}, game.boot_exe, game.catalog);
        if (!source) return false;
        self->disc = std::make_unique<bof3::transition::SessionDiscSource>(std::move(source));
        session->open_error = Error::Verification;
        if (!psx::VerifyDisc(*self->disc, game.serial, game.boot_exe).ok) return false;
        session->open_error = Error::Startup;
        game.set_vanilla_mode(true);
        self->machine = machine::Machine::Create(*self->disc, game, self->video);
        if (!self->machine) return false;
        self->access = self->disc->access();
        session->disc = &self->access;
        session->sample_rate = psx::kAudioSampleRate;
        session->turn_slots = session_actor_turn_slots();
        session->tick_rate = static_cast<double>(psx::kNtscRateNum) / psx::kNtscRateDen;
        session->bind_profile = [](void* opaque, const char* profile) noexcept {
            const auto& playback = *static_cast<Playback*>(opaque);
            return playback.machine->VSync() == 0 && bof3::transition::bind_cards(profile);
        };
        session->tick = tick;
        session->present = present;
        session->destroy = [](void* opaque) noexcept { delete static_cast<Playback*>(opaque); };
        session->instance = self.release();
        session->open_error = Error::None;
        return true;
    } catch (...) {
        return false;
    }
}
