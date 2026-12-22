#include "retro_state.hpp"

#include <bit>
#include <cstring>
#include <limits>

namespace client {

namespace {

template <typename T> T read_pixel(const byte* ptr) {
    T value;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

void convert_scanline(const byte* src, byte* dst, u32 width, u32 format) {
    for (u32 x = 0; x < width; ++x, dst += 4) {
        if (format == 1 || format == 3) {
            const u32 value = read_pixel<u32>(src + x * 4);
            const u32 bits = format == 1 ? 8u : 10u;
            dst[0] = static_cast<byte>((value >> (bits * 3 - 8)) & 255u);
            dst[1] = static_cast<byte>((value >> (bits * 2 - 8)) & 255u);
            dst[2] = static_cast<byte>((value >> (bits - 8)) & 255u);
        } else {
            const u32 value = read_pixel<u16>(src + x * 2);
            const u32 green = format == 2 ? 63u : 31u;
            dst[0] = static_cast<byte>(((value >> (format == 2 ? 11 : 10)) & 31u) * 255 / 31);
            dst[1] = static_cast<byte>(((value >> 5) & green) * 255 / green);
            dst[2] = static_cast<byte>((value & 31u) * 255 / 31);
        }
        dst[3] = byte{255};
    }
}

} // namespace

void Retro::State::options(const RetroVariable* list) {
    defaults.clear();
    for (; list->key && list->value; ++list) {
        const core::StrView description{list->value};
        const auto delim = description.find("; ");
        if (delim == core::StrView::npos) continue;
        const auto values = description.substr(delim + 2);
        defaults.emplace(list->key, values.substr(0, values.find('|')));
    }
}

Retro::State::EnvResult Retro::State::environment_query(State& self, u32 command, void* data) {
    switch (command) {
    case 3: // Duplicate the last frame on a null video callback.
        *static_cast<bool*>(data) = true;
        return EnvResult::Ok;
    case 9:
        *static_cast<cstr*>(data) = self.system.c_str();
        return EnvResult::Ok;
    case 15: {
        auto& var = *static_cast<RetroVariable*>(data);
        const auto it = self.defaults.find(var.key);
        var.value = it == self.defaults.end() ? nullptr : it->second.c_str();
        return var.value != nullptr ? EnvResult::Ok : EnvResult::Fail;
    }
    case 17:
        *static_cast<bool*>(data) = false;
        return EnvResult::Ok;
    case 19:
        *static_cast<cstr*>(data) = self.core_path.c_str();
        return EnvResult::Ok;
    case 30:
    case 31:
        *static_cast<cstr*>(data) = self.directory.c_str();
        return EnvResult::Ok;
    case 39: // English
    case 52: // Legacy option defaults
        *static_cast<u32*>(data) = 0;
        return EnvResult::Ok;
    case 0x1002f:
        *static_cast<int*>(data) = 3; // Audio and video enabled.
        return EnvResult::Ok;
    default:
        return EnvResult::Unhandled;
    }
}

Retro::State::EnvResult Retro::State::environment_configure(State& self, u32 command, void* data) {
    switch (command) {
    case 10: {
        const auto fmt = read_pixel<u32>(static_cast<const byte*>(data));
        if (fmt > 3) return EnvResult::Fail; // SDR output cannot preserve HDR transfer functions.
        self.format = fmt;
        return EnvResult::Ok;
    }
    case 16:
        self.options(static_cast<const RetroVariable*>(data));
        return EnvResult::Ok;
    case 32: {
        const auto& info = *static_cast<const RetroAVInfo*>(data);
        if (self.audio && info.rate != self.av.rate) return EnvResult::Fail;
        self.av = info;
        return EnvResult::Ok;
    }
    case 37:
        self.av.geometry = *static_cast<const RetroGeometry*>(data);
        return EnvResult::Ok;
    default:
        return EnvResult::Unhandled;
    }
}

bool Retro::State::environment(u32 command, void* data) noexcept try {
    auto& self = *current;
    if (command == 7) {
        self.shutdown = true;
        return true;
    }
    if (command == 0x10033) return true; // Joypad bitmasks, no destination.
    if (!data) return false;
    const EnvResult query = environment_query(self, command, data);
    if (query != EnvResult::Unhandled) return query == EnvResult::Ok;
    return environment_configure(self, command, data) == EnvResult::Ok;
} catch (...) {
    current->failed = true;
    return false;
}

void Retro::State::video(const void* data, u32 width, u32 height, usize pitch) noexcept try {
    if (!data) return;
    auto& self = *current;
    const usize stride = self.format == 1 || self.format == 3 ? 4u : 2u;
    if (!width || !height || u64{width} * height > std::numeric_limits<u32>::max() / 4 || pitch < width * stride ||
        pitch > std::numeric_limits<usize>::max() / height ||
        reinterpret_cast<uptr>(data) == std::numeric_limits<uptr>::max()) {
        self.failed = true;
        return;
    }
    auto& image = self.image;
    image.width = width;
    image.height = height;
    image.rgba.resize(usize{width} * height * 4);
    for (usize y = 0; y < height; ++y) {
        convert_scanline(static_cast<const byte*>(data) + y * pitch, image.rgba.data() + y * width * 4, width,
                         self.format);
    }
} catch (...) {
    current->failed = true;
}

void Retro::State::sample(i16 left, i16 right) {
    auto& self = *current;
    ++self.submitted;
    // An unpaced offscreen run can outstrip the audio device. Bound latency
    // without blocking the emulation thread on the device callback.
    if (!self.samples.push({left, right, self.generation.load(std::memory_order_relaxed)})) ++self.dropped;
}

usize Retro::State::batch(const i16* pcm, usize count) {
    for (usize i = 0; i < count; ++i) sample(pcm[2 * i], pcm[2 * i + 1]);
    return count;
}

void Retro::State::mix(void* userdata, float* out, u32 count, u32 channels, u32) {
    auto& self = *static_cast<State*>(userdata);
    const auto epoch = self.generation.load(std::memory_order_acquire);
    RetroSample value{};
    for (usize i = 0; i < count && channels == 2;) {
        if (!self.samples.pop(value)) break;
        if (value.generation != epoch) continue;
        out[2 * i] = static_cast<f32>(value.left) / 32768.0f;
        out[2 * i + 1] = static_cast<f32>(value.right) / 32768.0f;
        ++i;
    }
}

i16 Retro::State::button(u32 port, u32 device, u32 index, u32 id) {
    if (port || device != kRetroJoypad || index) return 0;
    const u32 mask = current->input;
    if (id < kRetroButtons.size()) return (mask & kRetroButtons[id]) ? 1 : 0;
    if (id != 256) return 0;
    u32 bits = 0;
    for (usize i = 0; i < kRetroButtons.size(); ++i) {
        if (mask & kRetroButtons[i]) bits |= 1u << i;
    }
    return std::bit_cast<i16>(static_cast<u16>(bits));
}

} // namespace client
