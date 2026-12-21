#include <bof3/session.hpp>
#include <bof3/session_controls.hpp>
#include <bof3/types.hpp>

#include "cards.hpp"
#include "console/cdrom/disc.h"
#include "console/kernel/psyq_ext.h"
#include "console/kernel/vsync.h"
#include "console/pad_bits.h"
#include "console/spu/audio.h"
#include "disc_access.hpp"
#include "game/descriptor.h"
#include "runtime/machine.h"
#include "scene_step.hpp"
#include "session_actor_turn.h"
#include "session_disc.hpp"
#include "video_adapter.hpp"

using bof3::u16;
using bof3::u32;
using bof3::usize;

namespace {
u16 buttons(const bof3::SessionPad& pad) {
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
    bof3::transition::VideoAdapter video;
    std::unique_ptr<machine::Machine> machine;
    bool pending_display{};
};

bool tick(void* instance, const bof3::SessionPad* input, bof3::SessionFrame* frame) noexcept {
    try {
        if (!instance || !input || !frame || !input->controls || !input->controls->valid()) return false;
        auto& self = *static_cast<Playback*>(instance);
        // A resolver must not recursively advance the same machine while it is drawing.
        if (self.video.surface.bound()) return false;
        // A game fiber can suspend between ticks. Never retain a caller's context across a yield.
        auto& console = *psx::ActiveConsole();
        struct Unbind {
            psx::Console& console;
            bof3::transition::VideoAdapter& video;
            ~Unbind() {
                console.controls = nullptr;
                video.surface.unbind();
            }
        } unbind{console, self.video};
        self.video.surface.bind(input->textures);
        console.controls = input->controls;
        self.disc->seal();
        const auto step = bof3::transition::run_frame(*self.machine, {.port1 = buttons(*input)});
        if (!step.running) return false;
        const auto samples = self.machine->Audio();
        const auto installed = self.machine->Images().Installed();
        *frame = {.ticks = step.vsync,
                  .last_image = installed.empty() ? nullptr : installed.back()->name,
                  .samples = samples.data(),
                  .sample_count = static_cast<u32>(samples.size()),
                  .stub_count = static_cast<u32>(psx::StubHits().size())};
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
        const auto width = static_cast<u32>(view.display_w) * scale;
        const auto height = static_cast<u32>(view.display_h) * scale;
        auto* target = acquire(context, width, height, self.video.aspect());
        if (!target) return false;
        if (!self.video.rgba({target, static_cast<usize>(width) * height * 4})) return false;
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
        auto source = bof3::transition::open_disc(path, game.boot_exe, game.catalog);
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
        session->script_slots = bof3::transition::script_slots;
        session->tick_rate = static_cast<bof3::f64>(psx::kNtscRateNum) / psx::kNtscRateDen;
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
