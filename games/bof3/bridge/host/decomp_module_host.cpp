#include "games/bof3/bridge/host/decomp_module_host.hpp"

#include <bof3/data/disc_content_compiler.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/sha256.hpp>
#include <engine/sim/luau_host.hpp>

#include "compat/bus/address_space.h"
#include "compat/bus/arena.h"
#include "compat/bus/console.h"
#include "compat/cdrom/cd.h"
#include "compat/cdrom/disc.h"
#include "compat/cdrom/movie.h"
#include "compat/kernel/kernel.h"
#include "compat/kernel/psyq_ext.h"
#include "compat/kernel/vsync.h"
#include "compat/pad/pad_bits.h"
#include "compat/spu/audio.h"
#include "compat/spu/snd_snapshot.h"
#include "games/bof3/bridge/ext/emi_bridge.hpp"
#include "games/bof3/bridge/ext/hook_bridge.hpp"
#include "games/bof3/bridge/ext/mod_hook_bridge.hpp"
#include "games/bof3/bridge/ext/sprite_composition.hpp"
#include "games/bof3/bridge/ext/text_i18n_bridge.hpp"
#include "games/bof3/bridge/host/port.h"
#include "games/bof3/bridge/scene/scene_hooks.hpp"
#include "games/bof3/bridge/state/extended_state.hpp"
#include "games/bof3/bridge/state/snapshot_codec.hpp"
#include "games/bof3/bridge/video/video_bridge.hpp"
#include "games/bof3/disc_catalog.h"
#include "gpu/gpu_tag.h"
#include "gpu/video.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <format>
#include <limits>
#include <optional>
#include <span>

extern "C" {
extern const u32 g_EmiSlotLbas[];
void CD_OnReady(unsigned char status, unsigned char* result);
void CD_OnSync(int status, unsigned char* result);
void (*BootDrawSyncCallback())();
i32 (*BootExceptionHandler())();
void (*XaSyncCallback())(unsigned char, unsigned char*);
void SYS_Main(void);
}

namespace bof3::bridge {
namespace {

constexpr StrView kExeImageName = "exe/slus_004_22";
constexpr usize kScratchpadSlack = 64u;
constexpr usize kPodEnvelopeHeaderBytes = 48u; // magic(4) + version(4) + flags(4) + payload_size(4) + sha256(32)
constexpr u32 kPodFlagVanilla = 1u << 0u;
constexpr usize kMaxPodStringBytes = 64u * 1024u;
constexpr usize kMaxPodBlobBytes = 16u * 1024u * 1024u;

void AppendPodBytes(std::vector<byte>& out, const void* src, usize n) {
    if (n == 0u) return;
    const usize at = out.size();
    out.resize(at + n);
    std::memcpy(out.data() + at, src, n);
}

void EncodeHostTextPair(std::vector<byte>& out, StrView locale, StrView banner) {
    for (const StrView sv : {locale, banner}) {
        ::core::AppendLe<u32>(out, static_cast<u32>(sv.size()));
        AppendPodBytes(out, sv.data(), sv.size());
    }
}

[[nodiscard]] bool BuildPodEnvelope(u32 magic, u32 version, u32 flags, ByteSpan payload, std::vector<byte>& out) {
    if (payload.size() > std::numeric_limits<u32>::max()) return false;
    std::array<byte, 16u> prefix{};
    ::core::StoreLe<u32>(prefix.data() + 0u, magic);
    ::core::StoreLe<u32>(prefix.data() + 4u, version);
    ::core::StoreLe<u32>(prefix.data() + 8u, flags);
    ::core::StoreLe<u32>(prefix.data() + 12u, static_cast<u32>(payload.size()));

    ::core::SHA256Hasher hasher{};
    hasher.Update(ByteSpan{prefix.data(), prefix.size()});
    if (!payload.empty()) hasher.Update(payload);
    const ::core::SHA256Digest digest = hasher.Finalize();

    out.clear();
    out.reserve(kPodEnvelopeHeaderBytes + payload.size());
    AppendPodBytes(out, prefix.data(), prefix.size());
    AppendPodBytes(out, digest.data(), digest.size());
    AppendPodBytes(out, payload.data(), payload.size());
    return true;
}

[[nodiscard]] bool VerifyPodEnvelope(ByteSpan bytes, u32 expected_magic, u32 expected_version, u32& out_flags,
                                     ByteSpan& out_payload) noexcept {
    if (bytes.size() < kPodEnvelopeHeaderBytes) return false;
    const u32 magic = ::core::LoadLe<u32>(bytes.data() + 0u);
    const u32 version = ::core::LoadLe<u32>(bytes.data() + 4u);
    const u32 flags = ::core::LoadLe<u32>(bytes.data() + 8u);
    const u32 payload_size = ::core::LoadLe<u32>(bytes.data() + 12u);
    if (magic != expected_magic || version != expected_version) return false;
    if (static_cast<usize>(payload_size) != bytes.size() - kPodEnvelopeHeaderBytes) return false;

    const ByteSpan prefix = bytes.subspan(0u, 16u);
    const ByteSpan stored_digest = bytes.subspan(16u, ::core::kSha256DigestSize);
    const ByteSpan payload = bytes.subspan(kPodEnvelopeHeaderBytes, payload_size);

    ::core::SHA256Hasher hasher{};
    hasher.Update(prefix);
    if (!payload.empty()) hasher.Update(payload);
    const ::core::SHA256Digest computed = hasher.Finalize();
    const ByteSpan computed_span{reinterpret_cast<const byte*>(computed.data()), computed.size()};
    if (!::core::ConstantTimeEqual(stored_digest, computed_span)) return false;

    out_flags = flags;
    out_payload = payload;
    return true;
}

void SerializePodPolicy(std::vector<byte>& out, const EnhancementPolicy& policy) {
    u32 mask = 0u;
    if (policy.widescreen) mask |= 1u << 0u;
    if (policy.hd_lighting) mask |= 1u << 1u;
    if (policy.sprite_composition) mask |= 1u << 2u;
    if (policy.mod_hooks) mask |= 1u << 3u;
    if (policy.i18n) mask |= 1u << 4u;
    if (policy.rmlui_overlay) mask |= 1u << 5u;
    if (policy.extended_limits) mask |= 1u << 6u;
    ::core::AppendLe<u32>(out, mask);
}

[[nodiscard]] bool DeserializePodPolicy(::core::ByteReader& r, EnhancementPolicy& out) noexcept {
    const auto mask = r.Le<u32>();
    if (!mask) return false;
    out.widescreen = (*mask & (1u << 0u)) != 0u;
    out.hd_lighting = (*mask & (1u << 1u)) != 0u;
    out.sprite_composition = (*mask & (1u << 2u)) != 0u;
    out.mod_hooks = (*mask & (1u << 3u)) != 0u;
    out.i18n = (*mask & (1u << 4u)) != 0u;
    out.rmlui_overlay = (*mask & (1u << 5u)) != 0u;
    out.extended_limits = (*mask & (1u << 6u)) != 0u;
    return true;
}

void SerializePodWorldState(std::vector<byte>& out, const WorldState& w) {
    ::core::AppendLe<u32>(out, static_cast<u32>(w.scenario_id));
    ::core::AppendLe<u32>(out, static_cast<u32>(w.scenario_step));
    ::core::AppendLe<u32>(out, w.area_id);
    ::core::AppendLe<u32>(out, w.game_mode);
    ::core::AppendLe<u32>(out, w.zenny);
    ::core::AppendLe<u32>(out, w.battle_count);
    ::core::AppendLe<u32>(out, w.frame_count);
    ::core::AppendLe<u32>(out, static_cast<u32>(w.pos_x));
    ::core::AppendLe<u32>(out, static_cast<u32>(w.pos_y));
    ::core::AppendLe<u32>(out, static_cast<u32>(w.pos_z));
    ::core::AppendLe<u32>(out, w.rng_state);
    ::core::AppendLe<u32>(out, w.play_frames);
    ::core::AppendLe<u32>(out, w.party_count);
    for (const auto& pm : w.party) {
        ::core::AppendLe<u32>(out, pm.id);
        ::core::AppendLe<u32>(out, pm.level);
        ::core::AppendLe<u32>(out, pm.hp);
        ::core::AppendLe<u32>(out, pm.max_hp);
        ::core::AppendLe<u32>(out, pm.ap);
        ::core::AppendLe<u32>(out, pm.max_ap);
        ::core::AppendLe<u32>(out, pm.status);
    }
    ::core::AppendLe<u32>(out, w.encounter);
    ::core::AppendLe<u32>(out, w.round);
    const u8 flags = static_cast<u8>((w.has_battle ? 1u : 0u) | (w.has_position ? 2u : 0u) | (w.is_random ? 4u : 0u));
    ::core::AppendLe<u8>(out, flags);
    ::core::AppendLe<u32>(out, w.enemy_count);
    for (const auto& en : w.enemies) {
        ::core::AppendLe<u32>(out, en.slot);
        ::core::AppendLe<u32>(out, en.type);
        ::core::AppendLe<u32>(out, en.hp);
        ::core::AppendLe<u32>(out, en.max_hp);
        ::core::AppendLe<u32>(out, en.status);
    }
}

[[nodiscard]] bool DeserializePodWorldState(::core::ByteReader& r, WorldState& w) noexcept {
    const auto read_u32 = [&r](u32& dst) noexcept -> bool {
        const auto v = r.Le<u32>();
        if (!v) return false;
        dst = *v;
        return true;
    };
    const auto read_i32 = [&r](i32& dst) noexcept -> bool {
        const auto v = r.Le<u32>();
        if (!v) return false;
        dst = static_cast<i32>(*v);
        return true;
    };
    if (!read_i32(w.scenario_id) || !read_i32(w.scenario_step) || !read_u32(w.area_id) || !read_u32(w.game_mode) ||
        !read_u32(w.zenny) || !read_u32(w.battle_count) || !read_u32(w.frame_count) || !read_i32(w.pos_x) ||
        !read_i32(w.pos_y) || !read_i32(w.pos_z) || !read_u32(w.rng_state) || !read_u32(w.play_frames) ||
        !read_u32(w.party_count)) {
        return false;
    }
    if (w.party_count > kWorldPartyCapacity) return false;
    for (auto& pm : w.party) {
        if (!read_u32(pm.id) || !read_u32(pm.level) || !read_u32(pm.hp) || !read_u32(pm.max_hp) || !read_u32(pm.ap) ||
            !read_u32(pm.max_ap) || !read_u32(pm.status)) {
            return false;
        }
    }
    if (!read_u32(w.encounter) || !read_u32(w.round)) return false;
    const auto flags = r.Le<u8>();
    if (!flags || !read_u32(w.enemy_count) || w.enemy_count > kWorldEnemyCapacity) return false;
    w.has_battle = (*flags & 1u) != 0u;
    w.has_position = (*flags & 2u) != 0u;
    w.is_random = (*flags & 4u) != 0u;
    for (auto& en : w.enemies) {
        if (!read_u32(en.slot) || !read_u32(en.type) || !read_u32(en.hp) || !read_u32(en.max_hp) ||
            !read_u32(en.status)) {
            return false;
        }
    }
    return true;
}

struct StagedPodHostHeader {
    u64 ticks = 0u;
    u64 reloads = 0u;
    u64 play_bits = 0u;
    u32 viewport_w = 0u;
    u32 viewport_h = 0u;
    EnhancementPolicy policy{};
    Str locale{};
    Str banner{};
    WorldState world{};
};

[[nodiscard]] bool DecodePodHostHeader(::core::ByteReader& r, StagedPodHostHeader& out) {
    const auto ticks = r.Le<u64>();
    const auto reloads = r.Le<u64>();
    const auto play_bits = r.Le<u64>();
    const auto vp_w = r.Le<u32>();
    const auto vp_h = r.Le<u32>();
    if (!ticks || !reloads || !play_bits || !vp_w || !vp_h) return false;
    out.ticks = *ticks;
    out.reloads = *reloads;
    out.play_bits = *play_bits;
    out.viewport_w = *vp_w;
    out.viewport_h = *vp_h;
    if (!DeserializePodPolicy(r, out.policy)) return false;

    const auto loc_len = r.Le<u32>();
    if (!loc_len || *loc_len > kMaxPodStringBytes) return false;
    const auto loc_span = r.Take(*loc_len);
    if (!loc_span) return false;
    out.locale.assign(reinterpret_cast<const char*>(loc_span->data()), loc_span->size());

    const auto ban_len = r.Le<u32>();
    if (!ban_len || *ban_len > kMaxPodStringBytes) return false;
    const auto ban_span = r.Take(*ban_len);
    if (!ban_span) return false;
    out.banner.assign(reinterpret_cast<const char*>(ban_span->data()), ban_span->size());

    return DeserializePodWorldState(r, out.world);
}

DecompGameHost* s_active_host = nullptr;

void TrimLine(StrView& s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1u);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1u);
    }
    while (!s.empty() && s.back() == '/') s.remove_suffix(1u);
}

[[nodiscard]] bool WriteJsonReply(StrView text, char* out_buf, usize capacity, usize* out_size) noexcept {
    if (out_size != nullptr) *out_size = text.size();
    if (out_buf == nullptr || capacity == 0u) return false;
    const usize n = std::min(text.size(), capacity - 1u);
    if (n > 0u) std::memcpy(out_buf, text.data(), n);
    out_buf[n] = '\0';
    return text.size() < capacity;
}

[[nodiscard]] bool IsSafeVfsRelPath(StrView path) noexcept {
    if (path.empty() || path.front() == '/' || path.front() == '\\') return false;
    if (path.size() >= 2u && path[1] == ':') return false;
    if (path.find('\0') != StrView::npos || path.find('\\') != StrView::npos) return false;
    usize pos = 0u;
    while (pos <= path.size()) {
        const usize slash = path.find('/', pos);
        const StrView seg = slash == StrView::npos ? path.substr(pos) : path.substr(pos, slash - pos);
        if (seg == "..") return false;
        if (slash == StrView::npos) break;
        pos = slash + 1u;
    }
    return true;
}

[[nodiscard]] bool ReadVfsFile(const sdk::HostServiceTable* services, StrView path, std::vector<u8>& out) {
    out.clear();
    if (!IsSafeVfsRelPath(path)) return false;
    if (!sdk::SupportsVFS(services) || services->vfs->stat_file == nullptr || services->vfs->read_file == nullptr) {
        return false;
    }
    const Str path_str{path};
    sdk::FileStat info{};
    if (!services->vfs->stat_file(services->host, path_str.c_str(), &info)) return false;
    if (!info.exists || info.is_directory || info.size == 0u || info.size > std::numeric_limits<usize>::max()) {
        return false;
    }
    out.resize(static_cast<usize>(info.size));
    usize read_size = 0u;
    if (!services->vfs->read_file(services->host, path_str.c_str(), out.data(), out.size(), &read_size)) {
        out.clear();
        return false;
    }
    out.resize(read_size);
    return !out.empty();
}

// VFS-backed IDiscFileSystem enabling HTTP --disc-url range streaming and local extracted trees.
class VfsDiscFileSystem final : public psx::IDiscFileSystem {
public:
    VfsDiscFileSystem(const sdk::HostServiceTable* services, Str prefix) noexcept
        : m_services(services), m_prefix(std::move(prefix)) {}

    [[nodiscard]] std::vector<psx::DiscFileEntry> Files() const override {
        std::vector<psx::DiscFileEntry> out;
        out.reserve(kDiscCatalog.size());
        for (const auto& entry : kDiscCatalog) {
            out.push_back(psx::DiscFileEntry{.path = Str{entry.path}, .size = entry.size});
        }
        return out;
    }

    usize ReadAt(StrView path, u64 offset, std::span<u8> out) override {
        if (!sdk::SupportsVFS(m_services) || out.empty()) return 0u;
        const Str vfs_path = MakePath(path);
        if (sdk::SupportsVfsReadRange(m_services)) {
            usize got = 0u;
            if (!m_services->vfs->read_range(m_services->host, vfs_path.c_str(), offset, out.data(), out.size(),
                                             &got)) {
                return 0u;
            }
            return got;
        }
        std::vector<u8> file_bytes;
        if (!ReadVfsFile(m_services, vfs_path, file_bytes)) return 0u;
        if (offset >= file_bytes.size()) return 0u;
        const usize avail = file_bytes.size() - static_cast<usize>(offset);
        const usize count = std::min(avail, out.size());
        std::memcpy(out.data(), file_bytes.data() + static_cast<usize>(offset), count);
        return count;
    }

    [[nodiscard]] Str Describe() const override { return "vfs:" + m_prefix; }

private:
    [[nodiscard]] Str MakePath(StrView rel) const {
        if (m_prefix.empty()) return Str{rel};
        Str full = m_prefix;
        if (!full.ends_with('/')) full.push_back('/');
        full.append(rel);
        return full;
    }

    const sdk::HostServiceTable* m_services = nullptr;
    Str m_prefix{};
};

void RegisterBootCallbacks() {
    psx::RegisterAllowedDrawSyncCallback(BootDrawSyncCallback());
    psx::EventKernel::RegisterAllowedEventHandler(BootExceptionHandler());
    psx::CdDrive::RegisterAllowedCallback(&CD_OnReady);
    psx::CdDrive::RegisterAllowedCallback(
        reinterpret_cast<psx::CdDrive::CallbackFn>(reinterpret_cast<void (*)()>(&CD_OnSync)));
    psx::CdDrive::RegisterAllowedCallback(XaSyncCallback());
}

bool OnDecompPlayLogoMovie() {
    return s_active_host != nullptr && s_active_host->PlayLogoMovie();
}

void OnDecompSetResumeSite(u8 site) {
    psx::SetResumeSite(site);
}

} // namespace

u16 MapInputMaskToPsxWireMask(u32 held_mask, ::core::f32 look_x, ::core::f32 look_y) noexcept {
    constexpr ::core::f32 kRightStickRotateThreshold = 0.35f;
    constexpr std::pair<u32, u16> kMaskToWire[] = {
        {sdk::kInputUp, psx::detail::kUp},
        {sdk::kInputDown, psx::detail::kDown},
        {sdk::kInputLeft, psx::detail::kLeft},
        {sdk::kInputRight, psx::detail::kRight},
        {sdk::kInputConfirm, psx::detail::kCross},
        {sdk::kInputCancel, psx::detail::kCircle},
        {sdk::kInputMenu, psx::detail::kStart},
        {sdk::kInputAuxWest | sdk::kInputAction, psx::detail::kSquare},
        {sdk::kInputAuxNorth, psx::detail::kTriangle},
        {sdk::kInputPrevious, psx::detail::kL1},
        {sdk::kInputNext, psx::detail::kR1},
        {sdk::kInputLeftTrigger, psx::detail::kL2},
        {sdk::kInputRightTrigger, psx::detail::kR2},
        {sdk::kInputSelect, psx::detail::kSelect},
        {sdk::kInputLeftStick, psx::detail::kL3},
        {sdk::kInputRightStick, psx::detail::kR3},
    };
    u16 wire = 0u;
    for (const auto& [sdk_bits, psx_bit] : kMaskToWire) {
        if ((held_mask & sdk_bits) != 0u) wire |= psx_bit;
    }
    if ((held_mask & sdk::kInputLeader) != 0u &&
        (held_mask & (sdk::kInputLeftTrigger | sdk::kInputRightTrigger)) == 0u) {
        wire |= psx::detail::kR2;
    }
    const ::core::f32 abs_x = look_x < 0.0f ? -look_x : look_x;
    const ::core::f32 abs_y = look_y < 0.0f ? -look_y : look_y;
    if (abs_x >= kRightStickRotateThreshold && abs_x >= abs_y) {
        wire |= look_x < 0.0f ? psx::detail::kL1 : psx::detail::kR1;
    }
    return wire;
}

namespace {

bool DevReloadModsThunk(void* user_data) {
    auto* host = static_cast<DecompGameHost*>(user_data);
    return host != nullptr && host->ReloadMods(nullptr, nullptr, 0u);
}

void DevSetVanillaThunk(void* user_data, bool vanilla) {
    if (auto* host = static_cast<DecompGameHost*>(user_data); host != nullptr) {
        host->SetVanillaMode(vanilla);
    }
}

bool DevSetLangThunk(void* user_data, StrView bcp47) {
    auto* host = static_cast<DecompGameHost*>(user_data);
    return host != nullptr && host->SetLocaleTag(bcp47);
}

void InstallDecompLifecycleCallbacks() noexcept {
    HookSystem::SetLifecycleCallbacks({
        .play_logo_movie = &OnDecompPlayLogoMovie,
        .set_resume_site = &OnDecompSetResumeSite,
        .viewport_left = &FieldSceneViewportLeft,
        .viewport_right = &FieldSceneViewportRight,
        .ring_inset = &FieldSceneRingInset,
        .world_map_cloud_depth = &FieldSceneWorldMapCloudDepth,
        .begin_field_decal = &FieldSceneBeginDecal,
        .begin_field_model = &FieldSceneBeginModel,
        .begin_field_sprite = &FieldSceneBeginSprite,
        .end_field_draw = &FieldSceneEndDraw,
        .ui_panel_begin = &FieldSceneUIPanelBegin,
        .ui_panel_end = &FieldSceneUIPanelEnd,
        .fixed_enemy_card = &FieldSceneFixedEnemyCard,
        .wrap_party_panel = &FieldSceneWrapPartyPanel,
    });
}

void DevSetVisualDiagThunk(void* user_data, const VisualDiagnosticsConfig& cfg) {
    if (auto* host = static_cast<DecompGameHost*>(user_data); host != nullptr) {
        host->ApplyVisualDiagnostics(cfg);
    }
}

[[nodiscard]] bool ReadVfsTextFromServices(const sdk::HostServiceTable* services, StrView path, Str& out_text) {
    if (!sdk::SupportsVFS(services) || services->vfs->read_file == nullptr) return false;
    const Str path_str{path};
    sdk::FileStat st{};
    if (services->vfs->stat_file != nullptr && (!services->vfs->stat_file(services->host, path_str.c_str(), &st) ||
                                                !st.exists || st.size == 0u || st.size > 4u * 1024u * 1024u)) {
        return false;
    }
    out_text.resize(st.size > 0u ? static_cast<usize>(st.size) : 65536u);
    usize bytes_read = 0u;
    if (!services->vfs->read_file(services->host, path_str.c_str(), reinterpret_cast<u8*>(out_text.data()),
                                  out_text.size(), &bytes_read)) {
        out_text.clear();
        return false;
    }
    out_text.resize(bytes_read);
    return true;
}

void FillCameraFromVideo(const VideoBridge* video, DevCameraSnapshot& out) noexcept {
    if (video == nullptr) return;
    const FieldEnvironment& env = video->LastFieldEnvironment();
    out.cam_x = env.cam_x;
    out.cam_y = env.cam_y;
    out.cam_yaw = env.cam_yaw;
    out.area_id = env.area_id;
    out.stage_anchor = env.stage_anchor;
    out.stage_top = env.stage_top;
    out.combatant_count = env.combatant_count;
}

void FillMetricsFromVideo(const VideoBridge* video, DevMetricsSnapshot& out) noexcept {
    if (video == nullptr) return;
    out.frame_counter = video->FrameCounter();
    out.primitive_count = video->LastPrimitiveCount();
    out.tex_cache_hits = video->TextureCacheHits();
    out.tex_cache_uploads = video->TextureCacheUploads();
    out.tex_cache_size = video->TextureCacheSize();
}

[[nodiscard]] VideoCaptureHooks MakeVideoCaptureHooks(VideoBridge* video) noexcept {
    if (video == nullptr) return {};
    return VideoCaptureHooks{
        .user_data = video,
        .capture_vram_gpu =
            [](void* ud, std::vector<u8>& vram, std::vector<u8>& gpu) {
                return static_cast<VideoBridge*>(ud)->CaptureSnapshot(vram, gpu);
            },
        .capture_scene = [](void* ud, std::vector<u8>& scene) { static_cast<VideoBridge*>(ud)->CaptureScene(scene); },
        .restore_vram_gpu =
            [](void* ud, std::span<const u8> vram, std::span<const u8> gpu) {
                return static_cast<VideoBridge*>(ud)->RestoreSnapshot(vram, gpu);
            },
        .restore_scene = [](void* ud,
                            std::span<const u8> scene) { static_cast<VideoBridge*>(ud)->RestoreScene(scene); },
    };
}

struct InstanceSlot {
    std::optional<DecompGameHost> host{};
};

InstanceSlot* Slot(const sdk::HostServiceTable* services) noexcept {
    if (!sdk::SupportsPlay(services)) return nullptr;
    return static_cast<InstanceSlot*>(
        services->instance_storage(services->host, sizeof(InstanceSlot), alignof(InstanceSlot)));
}

bool ModuleLoad(const sdk::HostServiceTable* services, bool is_reload) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr) return false;
    if (!slot->host.has_value()) slot->host.emplace();
    return slot->host->Load(services, is_reload);
}

void ModuleQuiesce(const sdk::HostServiceTable* services, bool is_reload) {
    if (InstanceSlot* slot = Slot(services); slot != nullptr && slot->host.has_value()) {
        slot->host->Quiesce(services, is_reload);
    }
}

void ModuleUnload(const sdk::HostServiceTable* services, bool is_reload) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->host.has_value()) return;
    slot->host->Shutdown(services, is_reload);
    slot->host.reset();
}

void ModuleTick(const sdk::HostServiceTable* services, f64 dt) {
    if (InstanceSlot* slot = Slot(services); slot != nullptr && slot->host.has_value()) {
        slot->host->Tick(services, dt);
    }
}

void ModuleRenderExtract(const sdk::HostServiceTable* services, f64 alpha) {
    if (InstanceSlot* slot = Slot(services); slot != nullptr && slot->host.has_value()) {
        slot->host->RenderExtract(services, alpha);
    }
}

bool ModuleSerialize(const sdk::HostServiceTable* services, const sdk::StateWriter* writer) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->host.has_value() || writer == nullptr || writer->write == nullptr) return false;
    std::vector<byte> bytes;
    if (!slot->host->SaveModuleState(bytes)) return false;
    return writer->write(writer->ctx, kDecompStateSchemaVersion, bytes.data(), bytes.size());
}

bool ModuleDeserialize(const sdk::HostServiceTable* services, const sdk::StateView* state) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->host.has_value() || state == nullptr ||
        state->schema_version != kDecompStateSchemaVersion) {
        return false;
    }
    return slot->host->LoadModuleState(ByteSpan{reinterpret_cast<const byte*>(state->data), state->size});
}

bool ModuleReloadMods(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths, usize mod_count) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->host.has_value()) return false;
    return slot->host->ReloadMods(services, mod_paths, mod_count);
}

bool ModuleQueryDomainJson(const sdk::HostServiceTable* services, sdk::StrView domain_name, char* out_json,
                           usize capacity, usize* out_size) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->host.has_value()) return false;
    const StrView domain = domain_name.utf8 != nullptr ? StrView{domain_name.utf8, domain_name.size} : StrView{};
    return slot->host->QueryDomainJson(domain, out_json, capacity, out_size);
}

bool ModuleExecDevCommand(const sdk::HostServiceTable* services, sdk::StrView command_line, char* out_reply,
                          usize capacity, usize* out_size) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->host.has_value()) return false;
    const StrView cmd = command_line.utf8 != nullptr ? StrView{command_line.utf8, command_line.size} : StrView{};
    return slot->host->ExecuteCommand(cmd, out_reply, capacity, out_size);
}

double ModuleNativeTickHz(const sdk::HostServiceTable* /*services*/) {
    if (psx::IsPalVideoMode()) {
        return static_cast<double>(psx::kPalRateNum) / static_cast<double>(psx::kPalRateDen);
    }
    return static_cast<double>(psx::kNtscRateNum) / static_cast<double>(psx::kNtscRateDen);
}

const sdk::GameModuleContract kDecompModuleApi{
    sdk::kContractABIVersion,
    static_cast<u32>(sizeof(sdk::GameModuleContract)),
    kDecompStateSchemaVersion,
    sdk::kModuleFlagHotReloadable | sdk::kModuleFlagStateHandover | sdk::kModuleFlagRenderExtract,
    "bof3",
    "1.4.0",
    &ModuleLoad,
    &ModuleQuiesce,
    &ModuleUnload,
    &ModuleTick,
    &ModuleRenderExtract,
    &ModuleSerialize,
    &ModuleDeserialize,
    &ModuleReloadMods,
    &ModuleQueryDomainJson,
    &ModuleExecDevCommand,
    &ModuleNativeTickHz,
};

} // namespace

// wasm32 byte vectors can be less aligned than the emulated memory bus requires.
struct DecompGameHost::ArenaBacking {
    alignas(psx::kArenaAlign) std::array<u8, psx::kArenaTotalBytes> slab;
    alignas(psx::kArenaAlign) std::array<u8, psx::kArenaScratchpadBytes + kScratchpadSlack> scratchpad;
};

DecompGameHost::DecompGameHost() : m_backing(std::make_unique<ArenaBacking>()) {
    m_pad_buf.fill(static_cast<char>(0xFFu));
    m_pad_buf[0] = 0x00;
    m_pad_buf[1] = 0x41;
}

DecompGameHost::~DecompGameHost() {
    Shutdown(m_services, false);
}

const sdk::GameModuleContract* DecompGameHost::GetModuleApi() noexcept {
    return &kDecompModuleApi;
}

bool DecompGameHost::Init(const sdk::HostServiceTable* services) {
    m_services = services;
    if (!m_rules_registered) {
        bof3::core::RegisterLuauRulePipelines(m_runtime.Rules());
        m_rules_registered = true;
    }

    s_active_host = this;
    InstallDecompLifecycleCallbacks();

    m_ui_bridge.Attach(&m_i18n, !m_policy.rmlui_overlay);
    ActiveTextI18nBridge().Attach(&m_i18n, !m_policy.i18n);
    ActiveTextI18nBridge().BindServices(services);
    if (!m_video) m_video = std::make_unique<VideoBridge>();
    psx::SetActiveVideo(m_video.get());
    m_video->SetSpriteCompositionRegistry(&ActiveSpriteCompositionRegistry());
    m_dev_bridge.SetCallbacks({
        .user_data = this,
        .reload_mods = &DevReloadModsThunk,
        .set_vanilla = &DevSetVanillaThunk,
        .set_lang = &DevSetLangThunk,
        .set_visual_diag = &DevSetVisualDiagThunk,
        .query_camera =
            [](void* ud, DevCameraSnapshot& out) {
                const auto* s = static_cast<const DecompGameHost*>(ud);
                return s != nullptr && s->m_video != nullptr && (FillCameraFromVideo(s->m_video.get(), out), true);
            },
        .query_metrics =
            [](void* ud, DevMetricsSnapshot& out) {
                const auto* s = static_cast<const DecompGameHost*>(ud);
                if (s == nullptr) return false;
                out = {.tick_count = s->m_tick_count,
                       .reload_count = s->m_reload_count,
                       .state_crc = s->ComputeStateCrc()};
                FillMetricsFromVideo(s->m_video.get(), out);
                return true;
            },
        .read_vfs_text =
            [](void* ud, StrView path, Str& out_text) {
                const auto* s = static_cast<const DecompGameHost*>(ud);
                return s != nullptr && ReadVfsTextFromServices(s->m_services, path, out_text);
            },
    });
    m_video->SetVisualDiagnostics(m_dev_bridge.Diagnostics());

    if (!m_luau) m_luau = std::make_unique<sim::LuauHost>(m_runtime);
    RegisterBof3GameLuauApi(*m_luau);
    RegisterDevBridgeLuauApi(*m_luau, m_dev_bridge);
    ActiveSpriteCompositionRegistry().BindLuauHost(m_luau.get());

    m_initialized = true;
    SetEnhancementPolicy(m_policy);
    return true;
}

bool DecompGameHost::MountDiscFromVfs(const sdk::HostServiceTable* services) {
    if (!sdk::SupportsVFS(services) || services->vfs->stat_file == nullptr) return false;

    sdk::FileStat exe_stat{};
    if (services->vfs->stat_file(services->host, "disc/SLUS_004.22", &exe_stat) && exe_stat.exists) {
        m_disc = psx::OpenFileDisc(std::make_unique<VfsDiscFileSystem>(services, "disc"), "SLUS_004.22",
                                   psx::DiscCatalog{"SLUS-00422", kDiscCatalog});
        return m_disc != nullptr;
    }
    if (services->vfs->stat_file(services->host, "SLUS_004.22", &exe_stat) && exe_stat.exists) {
        m_disc = psx::OpenFileDisc(std::make_unique<VfsDiscFileSystem>(services, ""), "SLUS_004.22",
                                   psx::DiscCatalog{"SLUS-00422", kDiscCatalog});
        return m_disc != nullptr;
    }
    return false;
}

bool DecompGameHost::BootDecompRuntime() {
    if (!m_disc) return false;
    if (!psx::TryBindDefaultArenas(m_backing->slab, m_backing->scratchpad) || !psx::ActiveArenas()->TryReset()) {
        return false;
    }

    HookSystem::ClearToggles(HookToggleDomain::Fix);
    HookSystem::ClearToggles(HookToggleDomain::Feature);
    HookSystem::ClearFuncs();
    HookSystem::ResetAll();
    HookSystem::SetToggle(HookToggleDomain::Fix, HookToggleLayer::User, kHookFixItemRollback, !m_policy.IsVanilla());
    psx::SetWorldMapDepthCulling(!m_policy.IsVanilla());
    ApplyModToggles();

    if (psx::Console* console = psx::ActiveConsole()) {
        console->events.Reset();
        console->xa.Reset();
    }
    if (m_video) m_video->HardReset();
    psx::ResetGPUGlobals();
    psx::ClearGPUTagHostFallback();
    psx::ResetStubs();
    psx::SetPalVideoMode(false);

    std::ranges::fill(m_backing->scratchpad, 0u);
    psx::ResetGuestRam();
    psx::SeedKernelRam();
    psx::ClearResidentRegions();
    RegisterBootCallbacks();
    const auto state_regions = NativeStateRegions();
    psx::SetStaticImageAnchor(state_regions.empty() ? nullptr : state_regions.front().ResolvedPtr());
    for (const StateRegion& region : state_regions) {
        psx::RegisterResidentRegion(static_cast<u8*>(region.ResolvedPtr()), region.ResolvedSize());
    }
    NativeResetAll();
    psx::InitSPU();
    psx::SetSndSnapshotHooks(&Psx_SndSnapshotSize, &Psx_SndCaptureSnapshot, &Psx_SndValidateSnapshot,
                             &Psx_SndRestoreSnapshot);
    psx::ResetAudioClock();

    m_overlays.Init(NativeProgramImages(), NativeSlotHooks());
    InstallFieldSceneHooks();
    const EmiLoaderBindings bindings{
        .exe_image_name = kExeImageName.data(),
        .slot_lbas = g_EmiSlotLbas,
        .slot_count = kDiscCatalog.size(),
        .step = NativeEmiStepPtr(),
        .on_transfer = nullptr,
    };
    if (!InstallEmiLoader(m_overlays, *m_disc, bindings)) return false;

    psx::AttachDisc(*m_disc);
    if (const auto exe = m_disc->TimingExtent("SLUS_004.22")) {
        const u32 secs = (exe->size + psx::kSectorSize - 1u) / psx::kSectorSize;
        if (psx::Console* console = psx::ActiveConsole()) console->cd.SetHeadLba(exe->lba + secs);
    }
    m_booted = psx::StartGame(&SYS_Main);
    psx::ResetVSyncState();
    if (m_booted) ActiveLifecycleRegistry().Dispatch(LifecycleEvent::GameLoaded);
    return m_booted;
}

void DecompGameHost::LoadLocaleTomlsFromVfs(const sdk::HostServiceTable* services) {
    if (!m_policy.i18n || !sdk::SupportsVFS(services)) return;
    std::vector<u8> buf;
    // Register canonical base pack locale tables into the language chain first so partial mod
    // i18n/<locale>.toml overrides (applied as local strings below) never shadow base UI labels.
    constexpr std::array<StrView, 2> kBaseLocales{{"en", "ja"}};
    for (const StrView tag : kBaseLocales) {
        const auto parsed = ::core::i18n::LocaleId::Parse(tag);
        if (!parsed.has_value()) continue;
        const Str base_prefixed = std::format("mods/bof3.base/i18n/{}.toml", tag);
        const Str base_root = std::format("i18n/{}.toml", tag);
        if (ReadVfsFile(services, base_prefixed, buf) || ReadVfsFile(services, base_root, buf)) {
            const StrView text{reinterpret_cast<const char*>(buf.data()), buf.size()};
            (void)m_i18n.RegisterLocaleToml(*parsed, text);
        }
    }
    const Str locale_path = std::format("i18n/{}.toml", m_active_locale);
    if (ReadVfsFile(services, locale_path, buf)) {
        const StrView text{reinterpret_cast<const char*>(buf.data()), buf.size()};
        (void)m_i18n.ApplyLocalToml(text);
    }
}

void DecompGameHost::CompileDiscCatalogIntoLuau() {
    if (m_policy.IsVanilla() || !m_policy.mod_hooks || !m_disc || !m_luau) return;
    auto compiled = data::DiscContentCompiler::CompileFromDisc(*m_disc, data::CompileOptions{.freeze = false});
    if (!compiled) {
        ENGINE_LOG_CH_WARN(::core::LogChannel::Mods,
                           std::format("disc prototype compile skipped: {}", compiled.error()));
        return;
    }
    m_catalog = std::move(*compiled);
    m_catalog.ExportToPrototypeDb(m_luau->Prototypes(), "disc_compiler");
    const auto counts = m_catalog.Counts();
    ENGINE_LOG_CH_INFO(
        ::core::LogChannel::Mods,
        std::format("compiled retail disc catalog ({} prototypes: {} items, {} weapons, {} armors, {} accessories, {} "
                    "abilities, {} enemies, {} bosses, {} shops, {} masters, {} genes; sha256={})",
                    counts.Total(), counts.items, counts.weapons, counts.armors, counts.accessories, counts.abilities,
                    counts.enemies, counts.bosses, counts.shops, counts.masters, counts.dragon_genes,
                    m_catalog.DigestHex()));
}

void DecompGameHost::BootstrapModsFromVfs(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths,
                                          usize mod_count) {
    if (!m_policy.mod_hooks || services == nullptr || !sdk::SupportsVFS(services) || !m_luau) return;

    std::vector<Str> entries;
    if (mod_paths != nullptr && mod_count > 0u) {
        entries.reserve(mod_count);
        for (usize i = 0u; i < mod_count; ++i) {
            if (mod_paths[i].utf8 == nullptr || mod_paths[i].size == 0u) continue;
            StrView view{mod_paths[i].utf8, mod_paths[i].size};
            TrimLine(view);
            if (!view.empty()) entries.emplace_back(view);
        }
    } else {
        std::vector<u8> order_buf;
        if (ReadVfsFile(services, "mods/.pack_order", order_buf)) {
            StrView text{reinterpret_cast<const char*>(order_buf.data()), order_buf.size()};
            while (!text.empty()) {
                const usize nl = text.find('\n');
                StrView line = nl == StrView::npos ? text : text.substr(0u, nl);
                text = nl == StrView::npos ? StrView{} : text.substr(nl + 1u);
                TrimLine(line);
                if (!line.empty()) entries.emplace_back(line);
            }
        }
    }

    auto eval_script = [&](StrView chunk_id, StrView script_path) {
        std::vector<u8> buf;
        if (!ReadVfsFile(services, script_path, buf)) return;
        const StrView source{reinterpret_cast<const char*>(buf.data()), buf.size()};
        const auto res = m_luau->EvalModChunk(chunk_id, script_path, source);
        if (!res) {
            ENGINE_LOG_CH_WARN(::core::LogChannel::Mods,
                               std::format("mod '{}' failed: {}", script_path, res.error().message));
        }
    };

    for (const Str& entry : entries) {
        if (entry.ends_with(".luau") || entry.ends_with(".lua")) {
            eval_script(entry, entry);
        } else {
            eval_script(entry + ":data", entry + "/scripts/data.luau");
            eval_script(entry + ":data_updates", entry + "/scripts/data-updates.luau");
            eval_script(entry + ":data_final_fixes", entry + "/scripts/data-final-fixes.luau");
            eval_script(entry + ":control", entry + "/scripts/control.luau");
        }
    }
    if (!m_catalog.Empty()) {
        m_catalog.SyncFromPrototypeDb(m_luau->Prototypes());
    }
    ApplyModToggles();
}

bool DecompGameHost::Load(const sdk::HostServiceTable* services, bool is_reload) {
    if (!Init(services)) return false;
    if (is_reload) ++m_reload_count;
    if (m_policy.i18n) {
        if (const char* loc = sdk::ActiveLocale(services); loc != nullptr && *loc != '\0') {
            if (m_i18n.SetActiveLocaleTag(loc)) m_active_locale.assign(loc);
        }
    }
    LoadLocaleTomlsFromVfs(services);
    if (!is_reload && MountDiscFromVfs(services)) {
        if (!m_policy.IsVanilla()) CompileDiscCatalogIntoLuau();
        if (!BootDecompRuntime()) {
            ENGINE_LOG_CH_WARN(::core::LogChannel::Game, "bof3-decomp boot returned false; running idle");
        }
    }
    if (m_policy.mod_hooks) BootstrapModsFromVfs(services, nullptr, 0u);
    if (sdk::SupportsUI(services)) {
        const WorldState world = m_booted ? ReadWorldState() : WorldState{};
        m_ui_bridge.PushFrameBindings(services, world, m_play_seconds, m_status_banner);
        if (m_luau) m_ui_bridge.PushModWidgets(services, m_luau->GuiTree());
    }
    return true;
}

void DecompGameHost::Quiesce(const sdk::HostServiceTable* /*services*/, bool /*is_reload*/) noexcept {
    psx::DrainSPUWorker();
}

void DecompGameHost::ApplyPadInput(const sdk::GameInput& input) {
    static constexpr std::array<char, 34u> kDisconnectedPad = [] {
        std::array<char, 34u> buf{};
        buf.fill(static_cast<char>(0xFFu));
        return buf;
    }();
    const u16 wire = MapInputMaskToPsxWireMask(input.held_mask, input.look_x, input.look_y);
    const u16 active_low = static_cast<u16>(~wire);
    m_pad_buf[0] = 0x00;
    m_pad_buf[1] = 0x41;
    m_pad_buf[2] = static_cast<char>(active_low & 0xFFu);
    m_pad_buf[3] = static_cast<char>((active_low >> 8u) & 0xFFu);
    psx::SetPadBuffer(0, m_pad_buf);
    psx::SetPadBuffer(1, kDisconnectedPad);
    psx::RefreshPadBuffers();
}

void DecompGameHost::DrainAndSubmitAudio(const sdk::HostServiceTable* services) {
    if (!sdk::SupportsAudio(services) || services->audio->submit_pcm == nullptr) return;
    const usize frames = psx::PumpAndDrainStereoPcm(m_pcm_scratch.data(), kDecompPcmCapacityFrames);
    if (frames > 0u) {
        (void)services->audio->submit_pcm(services->host, m_pcm_scratch.data(), frames, psx::kAudioSampleRate);
    }
}

void DecompGameHost::Tick(const sdk::HostServiceTable* services, f64 dt) {
    m_services = services;
    if (!m_initialized) return;

    (void)m_ui_actions.DrainActions(services);
    const u32 synthetic_mask = m_ui_actions.ConsumeSyntheticInputMask();

    sdk::GameInput input{};
    if (sdk::SupportsPlay(services) && services->read_input(services->host, &input)) {
        if (input.width > 0u && input.height > 0u) {
            m_viewport_w = input.width;
            m_viewport_h = input.height;
            m_ui_bridge.SetViewportSize(m_viewport_w, m_viewport_h);
        }
        input.held_mask |= synthetic_mask;
        ApplyPadInput(input);
    } else if (synthetic_mask != 0u) {
        input.held_mask = synthetic_mask;
        ApplyPadInput(input);
    }

    (void)m_ui_bridge.SyncReplacedScreensMask(services);
    m_dev_bridge.TickPending();

    if (m_booted && m_video) {
        m_video->ConfigureWidescreen(m_viewport_w, m_viewport_h, !m_policy.widescreen);
        if (psx::PendingVBlanks() == 0) {
            m_video->BeginFrame();
            m_booted = psx::ResumeGame();
            const auto movie = psx::LatestMovieFrame();
            m_video->SubmitMovieFrame(movie.rgba8, movie.width, movie.height, movie.active);
            m_video->EndFrame();
        }
        psx::DeliverCdSectors();
        psx::RunKernelVBlank();
        DrainAndSubmitAudio(services);
        psx::ConsumeOneVBlank();
    }

    ++m_tick_count;
    m_play_seconds += std::clamp(dt, 0.0, 0.1);
    if (m_luau) m_luau->SetCurrentTick(m_tick_count);

    const WorldState world = m_booted ? ReadWorldState() : WorldState{};
    m_ui_bridge.PushFrameBindings(services, world, m_play_seconds, m_status_banner, &m_ui_actions.State());
    if (m_luau) m_ui_bridge.PushModWidgets(services, m_luau->GuiTree());
}

void DecompGameHost::RenderExtract(const sdk::HostServiceTable* services, f64 /*alpha*/) const {
    if (!m_video || services == nullptr) return;
    m_video->FlushToEngine(*services, m_viewport_w, m_viewport_h, m_policy);
    if (!sdk::SupportsFrameHUD(services)) return;

    const WorldState world = m_booted ? ReadWorldState() : WorldState{};
    const Str mode = ActiveModeName(world);
    const Str location = std::format("area{:03d}", world.area_id);
    const std::array<sdk::HudCounter, 4> counters{{
        {"ticks", static_cast<usize>(m_tick_count)},
        {"area_id", static_cast<usize>(world.area_id)},
        {"encounter", static_cast<usize>(world.encounter)},
        {"zenny", static_cast<usize>(world.zenny)},
    }};
    const sdk::FrameHUD hud{
        .triangles = nullptr,
        .triangle_count = 0u,
        .labels = nullptr,
        .label_count = 0u,
        .active_mode = mode.c_str(),
        .status_banner = m_status_banner.c_str(),
        .location = location.c_str(),
        .pos_x = static_cast<::core::f32>(world.pos_x) / 65536.0f,
        .pos_y = static_cast<::core::f32>(world.pos_y) / 65536.0f,
        .pos_z = static_cast<::core::f32>(world.pos_z) / 65536.0f,
        .counters = counters.data(),
        .counter_count = counters.size(),
    };
    (void)services->submit_hud(services->host, &hud);
}

bool DecompGameHost::ExecuteCommand(StrView command_line, char* out_reply, usize capacity, usize* out_size) {
    return m_dev_bridge.Execute(command_line, out_reply, capacity, out_size);
}

Str DecompGameHost::ActiveModeName(const WorldState& world) const {
    if (!m_booted) return "Idle";
    switch (ReadScenePhase()) {
    case ScenePhase::BootOrFrontend:
    case ScenePhase::AttractDemo:
        return "Title";
    case ScenePhase::Credits:
        return "EndingCredits";
    case ScenePhase::DevRoom:
        return "DevRoom";
    default:
        break;
    }
    if (world.has_battle) return "Battle";
    if (world.has_position) return "Field";
    return "Menu";
}

u64 DecompGameHost::ComputeStateCrc() const {
    const auto ram = psx::LowGuestRam();
    return ::core::Fnv1a64(std::as_bytes(ram));
}

bool DecompGameHost::QueryDomainJson(StrView domain_name, char* out_json, usize capacity, usize* out_size) const {
    const WorldState world = m_booted ? ReadWorldState() : WorldState{};
    const Str mode = ActiveModeName(world);
    const Str location = m_ui_bridge.ResolveAreaDisplayName(world.area_id);
    const f64 pos_x = static_cast<f64>(world.pos_x) / 65536.0;
    const f64 pos_y = static_cast<f64>(world.pos_y) / 65536.0;
    const f64 pos_z = static_cast<f64>(world.pos_z) / 65536.0;

    Str json;
    if (domain_name == "world" || domain_name == "stats") {
        json = std::format(
            R"({{"active_mode":"{}","mode":"{}","area":{},"location":"{}","pos_x":{:.4f},"pos_y":{:.4f},"pos_z":{:.4f},"rng":{},"ticks":{},"reloads":{},"zenny":{},"vanilla":{}}})",
            mode, mode, world.area_id, location, pos_x, pos_y, pos_z, world.rng_state, m_tick_count, m_reload_count,
            world.zenny, m_policy.IsVanilla() ? "true" : "false");
    } else if (domain_name == "field") {
        json = std::format(
            R"({{"active":{},"area_id":{},"area":"area{:03d}","location":"{}","x":{:.4f},"y":{:.4f},"z":{:.4f},"ticks":{}}})",
            world.has_position ? "true" : "false", world.area_id, world.area_id, location, pos_x, pos_y, pos_z,
            m_tick_count);
    } else if (domain_name == "battle") {
        json = std::format(R"({{"active":{},"encounter_id":{},"enemies":{},"round":{}}})",
                           world.has_battle ? "true" : "false", world.encounter, world.enemy_count, world.round);
    } else if (domain_name == "party") {
        json = std::format(R"({{"active_count":{},"zenny":{}}})", world.party_count, world.zenny);
    } else if (domain_name == "oracle") {
        json = std::format(
            R"({{"active_mode":"{}","area":"area{:03d}","scene":{},"step":{},"x":{:.4f},"y":{:.4f},"z":{:.4f},"rng":{},"game_tick":{},"state_crc":{},"zenny":{}}})",
            mode, world.area_id, world.scenario_id, world.scenario_step, pos_x, pos_y, pos_z, world.rng_state,
            m_tick_count, ComputeStateCrc(), world.zenny);
    } else if (domain_name == "catalog") {
        const auto c = m_catalog.Counts();
        json = std::format(
            R"({{"total":{},"items":{},"weapons":{},"armors":{},"accessories":{},"abilities":{},"enemies":{},"formations":{},"bosses":{},"shops":{},"masters":{},"dragon_genes":{},"dragon_splices":{},"characters":{},"areas":{},"dialogues":{},"sprite_compositions":{},"sha256":"{}"}})",
            c.Total(), c.items, c.weapons, c.armors, c.accessories, c.abilities, c.enemies, c.formations, c.bosses,
            c.shops, c.masters, c.dragon_genes, c.dragon_splices, c.characters, c.areas, c.dialogues,
            c.sprite_compositions, m_catalog.DigestHex());
    } else {
        return false;
    }
    return WriteJsonReply(json, out_json, capacity, out_size);
}

void DecompGameHost::SetPodSnapshotFallback(bool enabled, bool prefer_pod_on_save) noexcept {
    m_pod_snapshot_fallback = enabled;
    m_prefer_pod_snapshot = enabled && prefer_pod_on_save;
}

bool DecompGameHost::SavePodFallbackSnapshot(std::vector<byte>& out_bytes) const {
    std::vector<byte> payload;
    payload.reserve(512u + m_modern_pod_blob.size());

    ::core::AppendLe<u64>(payload, m_tick_count);
    ::core::AppendLe<u64>(payload, m_reload_count);
    ::core::AppendLe<u64>(payload, std::bit_cast<u64>(m_play_seconds));
    ::core::AppendLe<u32>(payload, m_viewport_w);
    ::core::AppendLe<u32>(payload, m_viewport_h);
    SerializePodPolicy(payload, m_policy);
    EncodeHostTextPair(payload, m_active_locale, m_status_banner);

    const WorldState world = m_booted ? ReadWorldState() : m_restored_pod_world;
    SerializePodWorldState(payload, world);

    std::vector<u8> ext_bytes;
    ActiveExtendedState().Serialize(ext_bytes);
    ::core::AppendLe<u32>(payload, static_cast<u32>(ext_bytes.size()));
    AppendPodBytes(payload, ext_bytes.data(), ext_bytes.size());

    ::core::AppendLe<u32>(payload, static_cast<u32>(m_modern_pod_blob.size()));
    AppendPodBytes(payload, m_modern_pod_blob.data(), m_modern_pod_blob.size());

    const u32 flags = m_policy.IsVanilla() ? kPodFlagVanilla : 0u;
    return BuildPodEnvelope(kPodSnapshotMagic, kPodSnapshotVersion, flags, payload, out_bytes);
}

bool DecompGameHost::LoadPodFallbackSnapshot(ByteSpan bytes) {
    if (bytes.size() < kPodEnvelopeHeaderBytes) return false;
    const u32 magic = ::core::LoadLe<u32>(bytes.data());

    // Direct zero-pointer ModernGameSession ('OBM3') POD handover envelope.
    if (magic == kModernSessionSnapshotMagic) {
        u32 flags = 0u;
        ByteSpan payload{};
        if (!VerifyPodEnvelope(bytes, kModernSessionSnapshotMagic, kModernSessionSnapshotVersion, flags, payload)) {
            return false;
        }
        ::core::ByteReader r(payload);
        const auto ticks = r.Le<u64>();
        if (!ticks) return false;
        m_modern_pod_blob.assign(bytes.begin(), bytes.end());
        m_tick_count = *ticks;
        SetVanillaMode((flags & kPodFlagVanilla) != 0u);
        return true;
    }

    // Host POD fallback ('OBP3') envelope: validate into local staging state before mutating live state.
    u32 flags = 0u;
    ByteSpan payload{};
    if (!VerifyPodEnvelope(bytes, kPodSnapshotMagic, kPodSnapshotVersion, flags, payload)) return false;

    ::core::ByteReader r(payload);
    StagedPodHostHeader hdr{};
    if (!DecodePodHostHeader(r, hdr)) return false;

    const auto ext_size = r.Le<u32>();
    if (!ext_size || *ext_size > kMaxPodBlobBytes) return false;
    const auto ext_span = r.Take(*ext_size);
    if (!ext_span) return false;
    ExtendedState staged_ext{};
    if (!staged_ext.Deserialize(std::span<const u8>{reinterpret_cast<const u8*>(ext_span->data()), ext_span->size()})) {
        return false;
    }

    const auto modern_size = r.Le<u32>();
    if (!modern_size || *modern_size > kMaxPodBlobBytes) return false;
    const auto modern_span = r.Take(*modern_size);
    if (!modern_span || r.Remaining() != 0u) return false;
    if (!modern_span->empty()) {
        u32 nested_flags = 0u;
        ByteSpan nested_payload{};
        if (!VerifyPodEnvelope(*modern_span, kModernSessionSnapshotMagic, kModernSessionSnapshotVersion, nested_flags,
                               nested_payload)) {
            return false;
        }
    }

    ActiveExtendedState() = std::move(staged_ext);
    m_tick_count = hdr.ticks;
    m_reload_count = hdr.reloads;
    m_play_seconds = std::bit_cast<f64>(hdr.play_bits);
    m_viewport_w = hdr.viewport_w > 0u ? hdr.viewport_w : kDefaultDecompViewportW;
    m_viewport_h = hdr.viewport_h > 0u ? hdr.viewport_h : kDefaultDecompViewportH;
    m_active_locale = hdr.locale.empty() ? Str{"en"} : std::move(hdr.locale);
    m_status_banner = std::move(hdr.banner);
    m_restored_pod_world = hdr.world;
    m_has_restored_pod_world = true;
    m_modern_pod_blob.assign(modern_span->begin(), modern_span->end());
    SetEnhancementPolicy(hdr.policy);
    return true;
}

bool DecompGameHost::SaveModuleState(std::vector<byte>& out_bytes) const {
    if (m_pod_snapshot_fallback && m_prefer_pod_snapshot) {
        return SavePodFallbackSnapshot(out_bytes);
    }
    if (SaveDecompSnapshot(
            ModuleSaveState{
                .booted = m_booted,
                .vanilla = m_policy.IsVanilla(),
                .tick_count = m_tick_count,
                .scratchpad = m_backing->scratchpad,
                .overlays = &m_overlays,
                .video = MakeVideoCaptureHooks(m_video.get()),
            },
            out_bytes)) {
        return true;
    }
    return m_pod_snapshot_fallback && SavePodFallbackSnapshot(out_bytes);
}

bool DecompGameHost::LoadModuleState(ByteSpan bytes) {
    if (bytes.size() >= sizeof(u32)) {
        const u32 magic = ::core::LoadLe<u32>(bytes.data());
        if (magic == kPodSnapshotMagic || magic == kModernSessionSnapshotMagic) {
            return m_pod_snapshot_fallback && LoadPodFallbackSnapshot(bytes);
        }
    }
    u64 restored_ticks = m_tick_count;
    bool restored_vanilla = m_policy.IsVanilla();
    const bool ok = LoadDecompSnapshot(bytes, ModuleLoadTarget{
                                                  .booted = &m_booted,
                                                  .skip_logo_movie = &m_skip_logo_movie,
                                                  .scratchpad = m_backing->scratchpad,
                                                  .overlays = &m_overlays,
                                                  .video = MakeVideoCaptureHooks(m_video.get()),
                                                  .out_tick_count = &restored_ticks,
                                                  .out_vanilla = &restored_vanilla,
                                              });
    if (!ok) return false;
    m_tick_count = restored_ticks;
    SetVanillaMode(restored_vanilla);
    return true;
}

bool DecompGameHost::ReloadMods(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths, usize mod_count) {
    const sdk::HostServiceTable* svc = services != nullptr ? services : m_services;
    BootstrapModsFromVfs(svc, mod_paths, mod_count);
    LoadLocaleTomlsFromVfs(svc);
    ++m_reload_count;
    m_status_banner = "Mods reloaded";
    return true;
}

bool DecompGameHost::PlayLogoMovie() {
    if (m_skip_logo_movie) return true;
    if (!m_disc) return false;
    constexpr u32 kDefaultLogoSectors = 1155u;
    constexpr StrView kLogoExe = "LOGO/LOGO.EXE";
    constexpr StrView kLogoStr = "LOGO/CAPCOM30.STR";
    const auto file = m_disc->Find(kLogoStr);
    const u32 sectors = (file.has_value() && file->size > 0u) ? (file->size / psx::kSectorSize) : kDefaultLogoSectors;
    const psx::LogoMovieSpec spec{
        .exe_path = kLogoExe,
        .path = kLogoStr,
        .sectors = sectors > 0u ? sectors : kDefaultLogoSectors,
        .is_pal = false,
    };
    const bool played = psx::PlayLogoMovie(*m_disc, spec);
    psx::ClearLatestMovieFrame();
    return played;
}

void DecompGameHost::SetEnhancementPolicy(const EnhancementPolicy& policy) noexcept {
    m_policy = policy;
    const bool vanilla = m_policy.IsVanilla();
    m_dev_bridge.SetEnhancementPolicy(m_policy);
    if (m_video) {
        m_video->SetEnhancementPolicy(m_policy);
        m_video->ConfigureWidescreen(m_viewport_w, m_viewport_h, !m_policy.widescreen);
        VisualDiagnosticsConfig diag = m_dev_bridge.Diagnostics();
        diag.vanilla = vanilla;
        m_video->SetVisualDiagnostics(diag);
    }
    HookSystem::SetEnhancementPolicy(m_policy);
    HookSystem::SetToggle(HookToggleDomain::Fix, HookToggleLayer::User, kHookFixItemRollback, !vanilla);
    psx::SetWorldMapDepthCulling(!vanilla);
    m_ui_actions.SetVanillaMode(vanilla);
    m_ui_bridge.SetEnhancementPolicy(m_policy);
    ActiveSpriteCompositionRegistry().SetEnabled(m_policy.sprite_composition &&
                                                 m_dev_bridge.Diagnostics().sprite_extensions_enabled);
    ActiveTextI18nBridge().SetEnhancementPolicy(m_policy);
    if (m_initialized) {
        BindModHost({
            .luau = m_luau.get(),
            .rules = &m_runtime.Rules(),
            .frame_arena = nullptr,
            .vanilla = vanilla,
            .policy = m_policy,
        });
    }
}

void DecompGameHost::SetVanillaMode(bool vanilla) noexcept {
    SetEnhancementPolicy(EnhancementPolicyForMode(vanilla));
}

void DecompGameHost::ApplyVisualDiagnostics(const VisualDiagnosticsConfig& cfg) noexcept {
    ActiveSpriteCompositionRegistry().SetEnabled(m_policy.sprite_composition && !cfg.vanilla &&
                                                 cfg.sprite_extensions_enabled);
    if (m_video) m_video->SetVisualDiagnostics(cfg);
}

bool DecompGameHost::SetLocaleTag(StrView bcp47) {
    if (!m_policy.i18n) return false;
    if (!m_i18n.SetActiveLocaleTag(bcp47)) return false;
    m_active_locale.assign(bcp47);
    LoadLocaleTomlsFromVfs(m_services);
    return true;
}

void DecompGameHost::Shutdown(const sdk::HostServiceTable* /*services*/, bool /*is_reload*/) noexcept {
    if (ActiveModHost().rules == &m_runtime.Rules()) ClearModHost();
    if (!m_initialized) return;
    if (m_booted) {
        psx::ShutdownKernel();
        psx::DetachDisc();
        m_booted = false;
    }
    ResetFieldSceneCaches();
    psx::SetOrderingTableBuckets(nullptr);
    psx::SetOrderingTableWorldEnd(nullptr);
    psx::SetOrderingTableClip(nullptr);
    psx::SetPrimitiveOwner(nullptr);
    ClearModHost();
    ActiveSpriteCompositionRegistry().BindLuauHost(nullptr);
    m_luau.reset();
    ActiveTextI18nBridge().Clear();
    ActiveTextI18nBridge().BindServices(nullptr);
    ActiveTextI18nBridge().Attach(nullptr, false);
    if (m_video) {
        psx::SetActiveVideo(nullptr);
        m_video.reset();
    }
    m_disc.reset();
    if (s_active_host == this) s_active_host = nullptr;
    m_initialized = false;
}

} // namespace bof3::bridge
