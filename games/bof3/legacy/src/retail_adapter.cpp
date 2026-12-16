#include <bof3/legacy/retail_adapter.hpp>
#include <content/localization/text.hpp>
#include <content/retail/abilities.hpp>
#include <content/retail/actors.hpp>
#include <content/retail/area.hpp>
#include <content/retail/cells.hpp>
#include <content/retail/emi.hpp>
#include <content/retail/encounters.hpp>
#include <content/retail/messages.hpp>
#include <content/retail/packed_sprite.hpp>
#include <content/retail/records.hpp>
#include <content/retail/script.hpp>
#include <content/retail/sep.hpp>
#include <content/retail/sprite.hpp>
#include <content/retail/texture.hpp>
#include <content/retail/vab.hpp>
#include <content/retail/xa.hpp>
#include <engine/core/log.hpp>

#include "disc_layout.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <future>
#include <limits>
#include <mutex>
#include <sstream>
#include <system_error>
#include <utility>

namespace bof3::legacy {

namespace {

constexpr u64 kIsoSectorDataSize = 2048u;
constexpr u64 kMaxCueBytes = 64u * 1024u;
constexpr std::array<byte, 12> kCdSync = {byte{0x00}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
                                          byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x00}};

struct SectorLayout {
    u64 stride = 0u;
    u64 data_offset = 0u;
    bool raw_xa = false;
};

constexpr std::array<SectorLayout, 4> kSectorLayouts = {{
    {2352u, 24u, true},  // MODE2/2352 raw PS1 (.cue/.bin/.img)
    {2336u, 8u, true},   // MODE2/2336 headerless Mode 2
    {2048u, 0u, false},  // ISO-9660 cooked 2048 (.iso)
    {2352u, 16u, false}, // MODE1/2352 raw Mode 1
}};

[[nodiscard]] u32 read_le32(const byte* p) noexcept {
    return static_cast<u32>(std::to_integer<u8>(p[0])) | (static_cast<u32>(std::to_integer<u8>(p[1])) << 8u) |
           (static_cast<u32>(std::to_integer<u8>(p[2])) << 16u) | (static_cast<u32>(std::to_integer<u8>(p[3])) << 24u);
}

[[nodiscard]] Str to_lower(StrView s) {
    Str out(s);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

[[nodiscard]] StrView trim_ascii(StrView s) noexcept {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1u);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1u);
    return s;
}

[[nodiscard]] Str normalize_rel_path(StrView s) {
    Str out = to_lower(s);
    std::ranges::replace(out, '\\', '/');
    while (!out.empty() && out.front() == '/') out.erase(out.begin());
    if (const usize semi = out.find(';'); semi != Str::npos) out.resize(semi);
    return out;
}

[[nodiscard]] bool read_iso_sector(std::ifstream& in, u32 lba, SectorLayout layout,
                                   byte out_sector[kIsoSectorDataSize]) {
    const u64 offset = static_cast<u64>(lba) * layout.stride + layout.data_offset;
    in.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!in) return false;
    in.read(reinterpret_cast<char*>(out_sector), static_cast<std::streamsize>(kIsoSectorDataSize));
    return std::cmp_equal(in.gcount(), kIsoSectorDataSize);
}

[[nodiscard]] Opt<SectorLayout> probe_image_layout(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) return std::nullopt;
    const u64 size = std::filesystem::file_size(path, ec);
    if (ec || size < 17u * kIsoSectorDataSize) return std::nullopt;

    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    byte pvd[kIsoSectorDataSize]{};
    for (const auto& layout : kSectorLayouts) {
        if (size % layout.stride != 0u || size / layout.stride <= 16u) continue;
        in.clear();
        if (!read_iso_sector(in, 16u, layout, pvd)) continue;
        if (std::to_integer<u8>(pvd[0]) == 0x01u && std::memcmp(pvd + 1, "CD001", 5u) == 0 &&
            std::to_integer<u8>(pvd[6]) == 0x01u) {
            return layout;
        }
    }
    return std::nullopt;
}

void walk_iso_directory(std::ifstream& in, SectorLayout layout, u32 dir_lba, u32 dir_size, const Str& prefix,
                        std::vector<DiscFileEntry>& out) {
    const u32 sector_count =
        static_cast<u32>((static_cast<u64>(dir_size) + kIsoSectorDataSize - 1u) / kIsoSectorDataSize);
    std::vector<byte> buf(static_cast<usize>(sector_count) * kIsoSectorDataSize);
    for (u32 s = 0; s < sector_count; ++s) {
        if (!read_iso_sector(in, dir_lba + s, layout, buf.data() + static_cast<usize>(s) * kIsoSectorDataSize)) {
            return;
        }
    }

    usize pos = 0;
    while (pos < buf.size()) {
        const u8 rec_len = std::to_integer<u8>(buf[pos]);
        if (rec_len == 0) {
            const usize next_sector = ((pos / kIsoSectorDataSize) + 1u) * kIsoSectorDataSize;
            pos = next_sector;
            continue;
        }
        if (pos + rec_len > buf.size() || rec_len < 34) break;

        const u32 extent_lba = read_le32(buf.data() + pos + 2);
        const u32 data_len = read_le32(buf.data() + pos + 10);
        const u8 flags = std::to_integer<u8>(buf[pos + 25]);
        const u8 name_len = std::to_integer<u8>(buf[pos + 32]);
        if (pos + 33u + name_len <= buf.size() && name_len > 0) {
            const u8 first_ch = std::to_integer<u8>(buf[pos + 33]);
            // Skip '.' (0x00) and '..' (0x01)
            if (first_ch != 0x00 && first_ch != 0x01) {
                Str name(reinterpret_cast<const char*>(buf.data() + pos + 33), name_len);
                const usize semi = name.find(';');
                if (semi != Str::npos) name.resize(semi);
                name = to_lower(name);
                Str full = prefix;
                if (!full.empty()) full.push_back('/');
                full += name;
                if ((flags & 0x02u) != 0) {
                    walk_iso_directory(in, layout, extent_lba, data_len, full, out);
                } else {
                    out.push_back(DiscFileEntry{full, extent_lba, data_len});
                }
            }
        }
        pos += rec_len;
    }
}

[[nodiscard]] Opt<Str> parse_cue_first_track(const std::filesystem::path& cue_path) {
    std::error_code ec;
    const u64 size = std::filesystem::file_size(cue_path, ec);
    if (ec || size == 0u || size > kMaxCueBytes) return std::nullopt;
    std::ifstream in(cue_path, std::ios::binary);
    if (!in) return std::nullopt;
    Str text(static_cast<usize>(size), '\0');
    if (!in.read(text.data(), static_cast<std::streamsize>(size))) return std::nullopt;
    if (text.find('\0') != Str::npos) return std::nullopt;

    std::istringstream lines(text);
    Str line;
    while (std::getline(lines, line)) {
        const StrView trimmed = trim_ascii(line);
        if (trimmed.size() < 5u || to_lower(trimmed.substr(0u, 4u)) != "file" ||
            !std::isspace(static_cast<unsigned char>(trimmed[4]))) {
            continue;
        }
        const StrView rest = trim_ascii(trimmed.substr(4u));
        if (rest.empty()) continue;
        if (rest.front() == '"') {
            const usize q2 = rest.find('"', 1u);
            if (q2 != StrView::npos && q2 > 1u) return Str(rest.substr(1u, q2 - 1u));
            continue;
        }
        usize end = 0u;
        while (end < rest.size() && !std::isspace(static_cast<unsigned char>(rest[end]))) ++end;
        if (end > 0u) return Str(rest.substr(0u, end));
    }
    return std::nullopt;
}

[[nodiscard]] Opt<std::filesystem::path> resolve_case_insensitive_file(const std::filesystem::path& dir,
                                                                       StrView rel_path) {
    Str normalized(rel_path);
    std::ranges::replace(normalized, '\\', '/');
    const std::filesystem::path rel(normalized);
    std::error_code ec;
    if (auto direct = dir / rel; std::filesystem::is_regular_file(direct, ec)) return direct;

    // Fallback to case-insensitive lookup in dir using either relative components or basename.
    std::filesystem::path current = dir;
    bool walked = true;
    for (const auto& part : rel) {
        if (part.empty() || part == ".") continue;
        if (const auto exact = current / part; std::filesystem::exists(exact, ec)) {
            current = exact;
            continue;
        }
        const Str want = to_lower(part.string());
        bool matched = false;
        for (std::filesystem::directory_iterator it(current, ec), end; !ec && it != end; it.increment(ec)) {
            if (to_lower(it->path().filename().string()) == want) {
                current = it->path();
                matched = true;
                break;
            }
        }
        if (!matched) {
            walked = false;
            break;
        }
    }
    if (walked && std::filesystem::is_regular_file(current, ec)) return current;

    const Str base_want = to_lower(rel.filename().string());
    if (base_want.empty()) return std::nullopt;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) && to_lower(it->path().filename().string()) == base_want) {
            return it->path();
        }
    }
    return std::nullopt;
}

[[nodiscard]] u64 logical_host_file_size(const std::filesystem::path& path, StrView normalized_path, u64 phys_size) {
    if (!normalized_path.ends_with(".str") && !normalized_path.ends_with(".xa")) return phys_size;
    std::ifstream in(path, std::ios::binary);
    std::array<byte, 12> hdr{};
    if (!in || !in.read(reinterpret_cast<char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()))) {
        return phys_size;
    }
    if (phys_size >= 2352u && phys_size % 2352u == 0u && std::memcmp(hdr.data(), kCdSync.data(), 12u) == 0) {
        return (phys_size / 2352u) * kIsoSectorDataSize;
    }
    if (phys_size >= 2336u && phys_size % 2336u == 0u && std::memcmp(hdr.data(), hdr.data() + 4u, 4u) == 0) {
        return (phys_size / 2336u) * kIsoSectorDataSize;
    }
    return phys_size;
}

struct FolderInfo {
    bool has_cnf = false;
    bool has_boot_exe = false;
    bool has_bin = false;
    bool has_logo = false;
    bool has_extract = false;
    bool complete = false;
    std::vector<std::filesystem::path> cues;
    std::vector<std::filesystem::path> images;
};

[[nodiscard]] FolderInfo inspect_folder(const std::filesystem::path& folder) {
    FolderInfo info{};
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const auto& p = it->path();
        const Str name = to_lower(p.filename().string());
        if (it->is_directory(ec)) {
            if (name == "bin") info.has_bin = true;
            if (name == "logo") info.has_logo = true;
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        if (name == "system.cnf") info.has_cnf = true;
        if (name == "slus_004.22") info.has_boot_exe = true;
        const Str ext = to_lower(p.extension().string());
        if (ext == ".cue") {
            info.cues.push_back(p);
        } else if (ext == ".iso" || ext == ".bin" || ext == ".img") {
            info.images.push_back(p);
        }
    }
    std::ranges::sort(info.cues);
    std::ranges::sort(info.images);
    info.has_extract = info.has_cnf || info.has_boot_exe || info.has_bin || info.has_logo;
    info.complete = info.has_cnf && info.has_boot_exe;
    return info;
}

void scan_extracted_tree(const std::filesystem::path& root,
                         ankerl::unordered_dense::map<Str, std::filesystem::path>& out_paths,
                         bool overlay_disc_paths_only) {
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const std::filesystem::path rel = it->path().lexically_relative(root);
        const Str key = normalize_rel_path(rel.generic_string());
        if (key.empty()) continue;
        if (overlay_disc_paths_only) {
            const bool is_disc_file =
                key == "system.cnf" || key == "slus_004.22" || key.starts_with("bin/") || key.starts_with("logo/");
            if (!is_disc_file) continue;
        }
        out_paths[key] = it->path();
    }
}

struct OpenedDiscState {
    std::filesystem::path bin_path;
    std::vector<DiscFileEntry> entries;
    ankerl::unordered_dense::map<Str, std::filesystem::path> host_paths;
    u64 sector_size = 0u;
    u64 sector_data_offset = 0u;
    bool is_directory = false;
    bool has_host_files = false;
};

[[nodiscard]] Expected<OpenedDiscState, Str> open_image_file(const std::filesystem::path& track_path) {
    const auto layout = probe_image_layout(track_path);
    if (!layout) {
        return std::unexpected(Str("invalid or unsupported disc image (expected ISO-9660 PVD): ") +
                               track_path.string());
    }
    std::ifstream bin_in(track_path, std::ios::binary);
    if (!bin_in) {
        return std::unexpected(Str("cannot open disc bin file: ") + track_path.string());
    }
    byte pvd[kIsoSectorDataSize]{};
    if (!read_iso_sector(bin_in, 16u, *layout, pvd)) {
        return std::unexpected(Str("failed to read ISO-9660 PVD at sector 16"));
    }
    if (!layout->raw_xa) {
        ENGINE_LOG_CH_WARN(
            engine::core::LogChannel::Engine,
            "disc image lacks raw XA sector headers; streamed XA audio and STR movies are unavailable: " +
                track_path.string());
    }
    const u32 root_lba = read_le32(pvd + 156 + 2);
    const u32 root_size = read_le32(pvd + 156 + 10);

    OpenedDiscState state{};
    state.bin_path = track_path;
    state.sector_size = layout->stride;
    state.sector_data_offset = layout->data_offset;
    walk_iso_directory(bin_in, *layout, root_lba, root_size, {}, state.entries);
    return state;
}

[[nodiscard]] Expected<OpenedDiscState, Str> open_regular_disc_file(const std::filesystem::path& file_path) {
    const Str ext = to_lower(file_path.extension().string());
    if (ext == ".chd") {
        return std::unexpected(Str(
            "compressed .chd images are not supported yet; pass a .cue, .bin, .iso, .img, or extracted disc folder"));
    }
    if (const auto track_name = parse_cue_first_track(file_path)) {
        const auto resolved = resolve_case_insensitive_file(file_path.parent_path(), *track_name);
        if (!resolved) {
            return std::unexpected(Str("cannot open disc bin file: ") +
                                   (file_path.parent_path() / *track_name).string());
        }
        return open_image_file(*resolved);
    }
    if (ext == ".cue") {
        return std::unexpected(Str("no Track 1 BINARY FILE entry in cue: ") + file_path.string());
    }
    return open_image_file(file_path);
}

// A loose tree has no ISO directory records. The loader numbers the sorted
// subfiles first, then the boot configuration and executable. Validate the
// complete layout before publishing any sectors to the media catalogs.
void bind_extracted_sectors(std::vector<DiscFileEntry>& entries, ByteSpan executable) {
    std::vector<DiscFileEntry*> slots;
    for (auto& entry : entries) {
        const StrView path = entry.path;
        if ((path.starts_with("bin/") && (path.ends_with(".emi") || path.ends_with(".str"))) ||
            (path.starts_with("logo/") && (path.ends_with(".str") || path.ends_with(".exe")))) {
            slots.push_back(&entry);
        }
    }
    // ISO names sort in uppercase. Lowercasing would place BMAG_XA before BMAGIC.
    std::ranges::sort(slots, [](const auto* a, const auto* b) {
        const auto upper = [](unsigned char ch) { return std::toupper(ch); };
        return std::ranges::lexicographical_compare(a->path, b->path, {}, upper, upper);
    });
    for (const StrView root : {"system.cnf", "slus_004.22"}) {
        const auto it = std::ranges::find(entries, root, &DiscFileEntry::path);
        if (it == entries.end()) return;
        slots.push_back(&*it);
    }
    auto start = disc_sector(executable, 0);
    if (!start || !*start) return;
    for (usize i = 0; i < slots.size(); ++i) {
        const auto end = disc_sector(executable, i + 1);
        if (!end || *end <= *start || slots[i]->size > (*end - *start) * kIsoSectorDataSize) return;
        start = end;
    }
    for (usize i = 0; i < slots.size(); ++i) slots[i]->lba = *disc_sector(executable, i);
}

[[nodiscard]] Expected<OpenedDiscState, Str> open_extracted_root(const std::filesystem::path& root) {
    OpenedDiscState state{};
    state.bin_path = root;
    state.is_directory = true;
    state.has_host_files = true;
    scan_extracted_tree(root, state.host_paths, false);
    state.entries.reserve(state.host_paths.size());
    std::error_code ec;
    for (const auto& [key, disk_path] : state.host_paths) {
        const u64 phys = std::filesystem::file_size(disk_path, ec);
        if (ec || phys > std::numeric_limits<u32>::max()) continue;
        const u64 logical = logical_host_file_size(disk_path, key, phys);
        if (logical > std::numeric_limits<u32>::max()) continue;
        state.entries.push_back(DiscFileEntry{key, 0u, static_cast<u32>(logical)});
    }
    std::ranges::sort(state.entries, {}, &DiscFileEntry::path);
    return state;
}

void overlay_loose_files(const std::filesystem::path& root, OpenedDiscState& state) {
    ankerl::unordered_dense::map<Str, std::filesystem::path> loose;
    scan_extracted_tree(root, loose, true);
    if (loose.empty()) return;

    ankerl::unordered_dense::map<Str, usize> index;
    index.reserve(state.entries.size());
    for (usize i = 0; i < state.entries.size(); ++i) index.emplace(state.entries[i].path, i);

    std::error_code ec;
    for (const auto& [key, disk_path] : loose) {
        const u64 phys = std::filesystem::file_size(disk_path, ec);
        if (ec || phys > std::numeric_limits<u32>::max()) continue;
        const u64 logical = logical_host_file_size(disk_path, key, phys);
        if (logical > std::numeric_limits<u32>::max()) continue;
        if (const auto it = index.find(key); it != index.end()) {
            state.entries[it->second].size = static_cast<u32>(logical);
        } else {
            index.emplace(key, state.entries.size());
            state.entries.push_back(DiscFileEntry{key, 0u, static_cast<u32>(logical)});
        }
        state.host_paths[key] = disk_path;
        state.has_host_files = true;
    }
}

void spu_synth_render(void* userdata, float* out_interleaved, uint32_t frames, uint32_t channels,
                      uint32_t sample_rate) {
    auto* st = static_cast<SpuSynthState*>(userdata);
    if (!st || !st->clip || !out_interleaved || channels == 0) return;
    const auto& clip = *st->clip;
    if (clip.channels != channels || clip.sample_rate != sample_rate) return;
    const usize available = clip.pcm_interleaved.size() / channels;
    if (st->rendered_frames >= available) return;
    const usize count = std::min<usize>(frames, available - st->rendered_frames);
    const auto* src = clip.pcm_interleaved.data() + st->rendered_frames * channels;
    for (usize i = 0; i < count * channels; ++i) out_interleaved[i] = src[i] * st->gain;
    st->rendered_frames += count;
}

} // namespace

struct DiscCueReader::CacheImpl {
    mutable std::mutex mtx;
    ankerl::unordered_dense::map<Str, usize> path_index;
    ankerl::unordered_dense::map<Str, std::filesystem::path> host_paths;
    engine::core::BoundedLruCache<Str, std::shared_ptr<const std::vector<byte>>> file_lru{128u,
                                                                                          usize{16} * 1024 * 1024};
};

DiscCueReader::DiscCueReader() : cache_(std::make_unique<CacheImpl>()) {}
DiscCueReader::~DiscCueReader() = default;
DiscCueReader::DiscCueReader(DiscCueReader&&) noexcept = default;
DiscCueReader& DiscCueReader::operator=(DiscCueReader&&) noexcept = default;

Expected<void, Str> DiscCueReader::open(StrView source_path) {
    std::filesystem::path input(source_path);
    if (!input.has_filename() && input.has_parent_path()) input = input.parent_path();

    std::error_code ec;
    if (!std::filesystem::exists(input, ec) || ec) {
        return std::unexpected(Str("cannot open disc source: ") + Str(source_path));
    }

    Expected<OpenedDiscState, Str> opened = std::unexpected(Str("unsupported disc source path: ") + Str(source_path));
    if (std::filesystem::is_regular_file(input, ec)) {
        opened = open_regular_disc_file(input);
    } else if (std::filesystem::is_directory(input, ec)) {
        const FolderInfo info = inspect_folder(input);
        if (info.cues.size() > 1u) {
            return std::unexpected(Str("multiple .cue files found in ") + input.string() +
                                   "; pass a specific .cue file");
        }
        if (info.cues.size() == 1u && info.has_extract) {
            opened = open_regular_disc_file(info.cues.front());
            if (opened) overlay_loose_files(input, *opened);
        } else if (info.complete) {
            opened = open_extracted_root(input);
        } else if (info.cues.size() == 1u) {
            opened = open_regular_disc_file(info.cues.front());
        } else if (to_lower(input.filename().string()) == "bin" && input.has_parent_path() &&
                   inspect_folder(input.parent_path()).complete) {
            opened = open_extracted_root(input.parent_path());
        } else {
            std::vector<std::filesystem::path> valid_images;
            for (const auto& img : info.images) {
                if (probe_image_layout(img)) valid_images.push_back(img);
            }
            if (valid_images.size() == 1u) {
                opened = open_image_file(valid_images.front());
            } else if (valid_images.size() > 1u) {
                return std::unexpected(Str("multiple disc images found in ") + input.string() +
                                       "; pass a specific .cue, .bin, or .iso file");
            } else if (info.has_bin) {
                return std::unexpected(Str("extracted disc folder is missing SYSTEM.CNF or SLUS_004.22: ") +
                                       input.string());
            } else {
                return std::unexpected(Str("no disc image (.cue/.bin/.iso/.img) or extracted disc folder found in: ") +
                                       input.string());
            }
        }
    }

    if (!opened) return std::unexpected(opened.error());

    bin_path_ = std::move(opened->bin_path);
    entries_ = std::move(opened->entries);
    sector_size_ = opened->sector_size;
    sector_data_offset_ = opened->sector_data_offset;
    is_directory_ = opened->is_directory;
    has_host_files_ = opened->has_host_files;
    if (!cache_) cache_ = std::make_unique<CacheImpl>();
    {
        std::scoped_lock lock(cache_->mtx);
        cache_->path_index.clear();
        cache_->path_index.reserve(entries_.size());
        for (usize i = 0; i < entries_.size(); ++i) {
            cache_->path_index.emplace(entries_[i].path, i);
        }
        cache_->host_paths = std::move(opened->host_paths);
        cache_->file_lru.clear();
    }
    if (is_directory_) {
        const auto executable = read_file("slus_004.22");
        if (!executable) return std::unexpected(executable.error());
        bind_extracted_sectors(entries_, *executable);
    }
    return {};
}

std::vector<DiscFileEntry> DiscCueReader::list_files(StrView suffix_filter) const {
    if (suffix_filter.empty()) return entries_;
    const Str lower_suffix = to_lower(suffix_filter);
    std::vector<DiscFileEntry> out;
    for (const auto& e : entries_) {
        if (e.path.ends_with(lower_suffix)) {
            out.push_back(e);
        }
    }
    return out;
}

Opt<DiscFileEntry> DiscCueReader::find_file(StrView normalized_path) const {
    const Str key = to_lower(normalized_path);
    if (cache_) {
        std::scoped_lock lock(cache_->mtx);
        if (const auto it = cache_->path_index.find(key); it != cache_->path_index.end()) {
            return entries_[it->second];
        }
        return std::nullopt;
    }
    for (const auto& e : entries_) {
        if (e.path == key) return e;
    }
    return std::nullopt;
}

Opt<std::filesystem::path> DiscCueReader::host_path(StrView normalized_path) const {
    if (!cache_ || !has_host_files_) return std::nullopt;
    const Str key = to_lower(normalized_path);
    std::scoped_lock lock(cache_->mtx);
    if (const auto it = cache_->host_paths.find(key); it != cache_->host_paths.end()) {
        return it->second;
    }
    return std::nullopt;
}

Expected<std::vector<byte>, Str> DiscCueReader::read_file_prefix(StrView normalized_path, usize max_bytes) const {
    if (!is_open()) return std::unexpected(Str("disc reader is not open"));
    const Str key = to_lower(normalized_path);
    if (cache_) {
        std::scoped_lock lock(cache_->mtx);
        if (auto* hit = cache_->file_lru.find(key); hit != nullptr && *hit != nullptr) {
            const auto& cached = **hit;
            const usize take = std::min(cached.size(), max_bytes);
            return std::vector<byte>(cached.begin(), cached.begin() + static_cast<std::ptrdiff_t>(take));
        }
    }

    const auto entry = find_file(key);
    if (!entry) return std::unexpected(Str("disc file not found: ") + Str(normalized_path));
    if (max_bytes == 0u) return std::vector<byte>{};

    if (const auto hp = host_path(key)) {
        std::error_code ec;
        const u64 phys_size = std::filesystem::file_size(*hp, ec);
        if (ec) return std::unexpected(Str("failed to stat extracted disc file: ") + hp->string());
        std::ifstream in(*hp, std::ios::binary);
        if (!in) return std::unexpected(Str("failed to open extracted disc file: ") + hp->string());
        const auto count = static_cast<usize>(std::min<u64>(phys_size, max_bytes));
        std::vector<byte> data(count);
        if (count > 0u && !in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(count))) {
            return std::unexpected(Str("failed to read extracted disc file: ") + hp->string());
        }
        return data;
    }

    if (!has_image()) return std::unexpected(Str("disc reader has no backing image"));
    std::ifstream in(bin_path_, std::ios::binary);
    if (!in) return std::unexpected(Str("failed to open disc bin for read"));

    const SectorLayout layout{sector_size_, sector_data_offset_, has_raw_xa_sectors()};
    const usize total = std::min<usize>(entry->size, max_bytes);
    std::vector<byte> data(total);
    usize remaining = total;
    u32 sector = entry->lba;
    usize dst_off = 0;
    byte tmp[kIsoSectorDataSize]{};
    while (remaining > 0u) {
        if (!read_iso_sector(in, sector, layout, tmp)) {
            return std::unexpected(Str("failed to read disc sector"));
        }
        const usize chunk = std::min<usize>(remaining, static_cast<usize>(kIsoSectorDataSize));
        std::memcpy(data.data() + dst_off, tmp, chunk);
        dst_off += chunk;
        remaining -= chunk;
        ++sector;
    }
    return data;
}

Expected<std::vector<byte>, Str> DiscCueReader::read_file(StrView normalized_path) const {
    if (!is_open()) return std::unexpected(Str("disc reader is not open"));
    const Str key = to_lower(normalized_path);
    if (cache_) {
        std::scoped_lock lock(cache_->mtx);
        if (auto* hit = cache_->file_lru.find(key); hit != nullptr && *hit != nullptr) {
            return **hit;
        }
    }

    auto data = read_file_prefix(key, std::numeric_limits<usize>::max());
    if (!data) return data;

    if (cache_) {
        auto shared = std::make_shared<const std::vector<byte>>(*data);
        const usize cost = shared->size();
        std::scoped_lock lock(cache_->mtx);
        (void)cache_->file_lru.put(key, std::move(shared), cost);
    }
    return data;
}

void DiscCueReader::read_file_async(StrView normalized_path, engine::core::JobSystem& jobs,
                                    std::function<void(Expected<std::vector<byte>, Str>)> on_done) const {
    Str path_copy(normalized_path);
    jobs.submit_async(
        [this, path_copy = std::move(path_copy), cb = std::move(on_done)](u32) { cb(read_file(path_copy)); });
}

void DiscCueReader::prefetch_files(Span<const StrView> normalized_paths, engine::core::JobSystem& jobs,
                                   bool enabled) const {
    if (!enabled || !is_open() || normalized_paths.empty()) return;
    for (const StrView p : normalized_paths) {
        if (p.empty()) continue;
        Str key = to_lower(p);
        if (cache_) {
            std::scoped_lock lock(cache_->mtx);
            if (cache_->file_lru.contains(key)) continue;
        }
        jobs.submit_async([this, key = std::move(key)](u32) {
            if (const auto prefetched = read_file(key); !prefetched) {
            }
        });
    }
}

void DiscCueReader::set_cache_budget(usize max_entries, usize max_bytes) const {
    if (!cache_) return;
    std::scoped_lock lock(cache_->mtx);
    cache_->file_lru.set_budget(max_entries, max_bytes);
}

engine::core::LruCacheStats DiscCueReader::cache_stats() const {
    if (!cache_) return {};
    std::scoped_lock lock(cache_->mtx);
    return cache_->file_lru.stats();
}

void DiscCueReader::clear_cache() const {
    if (!cache_) return;
    std::scoped_lock lock(cache_->mtx);
    cache_->file_lru.clear();
}

void register_retail_format_adapters(engine::core::FormatAdapterRegistry& registry) {
    using namespace engine::core;

    registry.register_adapter(kFormatBof3Emi, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3Emi;
            out.custom = std::make_shared<content::retail::EmiArchive>(content::retail::parse_emi(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3AreaMap, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3AreaMap;
            out.custom = std::make_shared<content::retail::AreaMap>(content::retail::parse_area(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Cells, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3Cells;
            out.custom = std::make_shared<content::retail::CellGrid>(content::retail::parse_cells(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Texture, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3Texture;
            out.custom = std::make_shared<content::retail::TimImage>(content::retail::decode_tim(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Sprite, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        if (raw.empty()) return std::unexpected(AssetError::DecodeFailed);
        try {
            AssetPayload out{};
            out.format = kFormatBof3Sprite;
            out.custom = std::make_shared<content::retail::SpriteData>(content::retail::parse_sprite(raw));
            return out;
        } catch (const std::exception& ignored) {
            // Fall through to LZ77-packed party sprite container decoder.
            (void)ignored;
        }
        try {
            AssetPayload out{};
            out.format = kFormatBof3Sprite;
            out.custom = std::make_shared<content::retail::PackedSprite>(content::retail::parse_packed_sprite(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Table, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        if (raw.empty()) return std::unexpected(AssetError::DecodeFailed);
        try {
            AssetPayload out{};
            out.format = kFormatBof3Table;
            out.custom = std::make_shared<content::retail::AbilityTable>(content::retail::parse_abilities(raw));
            return out;
        } catch (const std::exception& ignored) {
            // Try remaining retail table layouts (shops, encounters, area actors).
            (void)ignored;
        }
        try {
            AssetPayload out{};
            out.format = kFormatBof3Table;
            out.custom = std::make_shared<content::retail::ShopTable>(content::retail::parse_shops(raw));
            return out;
        } catch (const std::exception& ignored) {
            // Not a shop table payload; try area encounter block next.
            (void)ignored;
        }
        try {
            AssetPayload out{};
            out.format = kFormatBof3Table;
            out.custom = std::make_shared<content::retail::EncounterBlock>(content::retail::parse_encounters(raw));
            return out;
        } catch (const std::exception& ignored) {
            // Not an encounter block; try area actor table next.
            (void)ignored;
        }
        try {
            AssetPayload out{};
            out.format = kFormatBof3Table;
            out.custom = std::make_shared<content::retail::ActorTable>(content::retail::parse_actors(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Text, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        if (raw.empty()) return std::unexpected(AssetError::DecodeFailed);
        try {
            AssetPayload out{};
            out.format = kFormatBof3Text;
            out.custom = std::make_shared<content::retail::MessageTable>(content::retail::parse_messages(raw));
            return out;
        } catch (const std::exception& ignored) {
            // Fall through to standalone retail text string decoding.
            (void)ignored;
        }
        try {
            AssetPayload out{};
            out.format = kFormatBof3Text;
            out.custom = std::make_shared<content::localization::GameText>(
                content::localization::decode_text(content::localization::TextEncoding::message, raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Script, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3Script;
            out.custom = std::make_shared<content::retail::ScriptTable>(content::retail::parse_script(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Vab, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3Vab;
            out.custom = std::make_shared<content::retail::VabHeader>(content::retail::parse_vab_header(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Sep, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3Sep;
            out.custom = std::make_shared<content::retail::SequencePackage>(content::retail::parse_sep(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });

    registry.register_adapter(kFormatBof3Xa, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        try {
            AssetPayload out{};
            out.format = kFormatBof3Xa;
            out.custom = std::make_shared<content::retail::XaSector>(content::retail::parse_xa(raw));
            return out;
        } catch (const std::exception&) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    });
}

Expected<CookedAreaSummary, Str> stream_and_cook_area_async(const DiscCueReader& disc, StrView emi_path,
                                                            engine::core::JobSystem& jobs, StrView cache_dir) {
    // Check disk cache first if configured
    std::filesystem::path cache_file;
    if (!cache_dir.empty()) {
        Str safe_name(emi_path);
        for (char& ch : safe_name) {
            if (ch == '/' || ch == '\\') ch = '_';
        }
        cache_file = std::filesystem::path(cache_dir) / (safe_name + ".summary");
        if (std::filesystem::exists(cache_file)) {
            std::ifstream in(cache_file);
            CookedAreaSummary cached{};
            cached.emi_path = Str(emi_path);
            cached.from_disk_cache = true;
            u32 has_map = 0;
            if (in >> cached.emi_entry_count >> cached.map_width >> cached.map_height >> cached.tile_count >>
                cached.cell_count >> has_map) {
                cached.has_area_map = (has_map != 0);
                return cached;
            }
        }
    }

    std::promise<Expected<std::vector<byte>, Str>> prom;
    auto fut = prom.get_future();
    disc.read_file_async(emi_path, jobs, [&](Expected<std::vector<byte>, Str> res) { prom.set_value(std::move(res)); });

    auto raw_emi = fut.get();
    if (!raw_emi) return std::unexpected(raw_emi.error());

    CookedAreaSummary summary{};
    summary.emi_path = Str(emi_path);
    try {
        const auto archive = content::retail::parse_emi(*raw_emi);
        summary.emi_entry_count = archive.entries.size();
        for (const auto& entry : archive.entries) {
            if (entry.payload.size() < 64) continue;
            try {
                const auto map = content::retail::parse_area(entry.payload);
                const auto& layout = map.layout();
                summary.map_width = layout.width;
                summary.map_height = layout.height;
                summary.tile_count = layout.tiles.size();
                summary.cell_count = layout.cells.size();
                summary.has_area_map = true;
                break;
            } catch (const std::exception& ignored) {
                // Non-area entry (texture/script/etc.); continue scanning EMI entries.
                (void)ignored;
            }
        }
    } catch (const std::exception& e) {
        return std::unexpected(Str("parse_emi failed: ") + e.what());
    }

    if (!cache_file.empty()) {
        std::filesystem::create_directories(cache_file.parent_path());
        std::ofstream out(cache_file);
        out << summary.emi_entry_count << ' ' << summary.map_width << ' ' << summary.map_height << ' '
            << summary.tile_count << ' ' << summary.cell_count << ' ' << (summary.has_area_map ? 1u : 0u) << '\n';
    }
    return summary;
}

AudioSynthNode make_spu_synth_node(SpuSynthState* state) noexcept {
    AudioSynthNode node{};
    node.abi_version = ENGINE_AUDIO_SYNTH_ABI_VERSION;
    node.struct_size = static_cast<u32>(sizeof(AudioSynthNode));
    node.node_id = "bof3.spu_synth";
    node.userdata = state;
    node.render_fn = &spu_synth_render;
    return node;
}

} // namespace bof3::legacy
