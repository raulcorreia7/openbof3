#include <bof3/assets/formats/addresses.hpp>
#include <engine/core/bytes.hpp>

#include "disc_layout.hpp"
#include "sound_internal.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace bof3::assets::import {
namespace {

using bof3::assets::formats::ParseCues;
using core::AudioClip;
using sound::Bank;
using sound::IndexArchive;
using sound::RenderCue;
using sound::RenderEffect;
using sound::RenderMusic;

constexpr u16 kEmiTypeCues = 8u;
constexpr u16 kEmiTypeSeq = 9u;
constexpr u16 kEmiTypeSep = 10u;
constexpr usize kXaStreamSlot0Offset = 0xed230u;
constexpr usize kXaCueStream0Offset = 0xed9c4u;
constexpr usize kXaCueStream0MaxWords = 20u;
constexpr u16 kXaCueChannelBoundaryBit = 0x8000u;
constexpr u16 kXaCueOffsetMask = 0x7FFFu;
constexpr usize kRemoteScoresTableOffset = 0xebeb8u;
constexpr usize kRemoteScoreCount = 165u;
constexpr usize kRemoteScoreRowBytes = 4u;
constexpr usize kRemoteGameEncountersOffset = 0x37f8cu;
constexpr usize kRemoteGamePackagesOffset = 0x3806cu;
constexpr u32 kRemoteSuppressBattleMusicFlag = 64u;

std::vector<AudioClip> SoundBank(const DiscSource& disc) {
    std::vector<AudioClip> clips;
    clips.push_back(RenderMusic(disc, "bin/etc/demo.emi", 0u));
    // BATTLE includes both the common menu bank (1) and battle effects (2).
    const auto archive = ReadArchive(disc, "bin/battle/battle.emi");
    for (const u32 id : {1u, 2u}) {
        const Bank bank(archive, id);
        const auto cues = ParseCues(Entry(archive, id, kEmiTypeCues));
        for (const auto& cue : cues.records) clips.push_back(RenderCue(bank, cue));
    }
    return clips;
}

Str TrackName(const Track& track) {
    const auto file = std::filesystem::path(track.path).stem().string();
    const auto number = std::to_string(track.index);
    switch (track.kind) {
    case TrackKind::Music:
        return ScoreName(file, track.index);
    case TrackKind::Xa:
        return "XA  " + file + " / " + number;
    case TrackKind::Movie:
        return "Movie  " + file;
    case TrackKind::Sample:
        return "Sample  " + file + " / " + std::to_string(track.bank) + " / " + number;
    }
    throw std::runtime_error("unknown track type");
}

// Builds the remote on-demand track catalog using ONLY the ISO-9660 directory and cached
// SLUS_004.22 / game.emi tables, never scanning all ~800 EMI bodies or STR sectors at startup.
void BuildRemoteMediaTracks(const DiscSource& disc, std::vector<Track>& tracks) {
    const auto emi_files = disc.ListFiles(".emi");
    auto add_music_by_lba = [&](u32 lba, u32 seq_index) {
        if (lba == 0u) return;
        const auto it = std::ranges::find(emi_files, lba, &DiscFileEntry::lba);
        if (it != emi_files.end()) {
            tracks.push_back({it->path, 0u, seq_index, TrackKind::Music});
        }
    };
    auto add_music_by_path = [&](StrView path, u32 seq_index) {
        if (disc.FindFile(path).has_value()) {
            tracks.push_back({Str{path}, 0u, seq_index, TrackKind::Music});
        }
    };

    // Always index core startup & battle tracks so title/battle/victory scores work on demand.
    add_music_by_path("bin/etc/demo.emi", 0u);
    add_music_by_path("bin/battle/battle.emi", 0u);
    add_music_by_path("bin/battle/battle.emi", 1u);
    add_music_by_path("bin/battle/battle2.emi", 0u);
    add_music_by_path("bin/battle/battle2.emi", 1u);

    const auto exe = disc.ReadFileShared("slus_004.22");
    if (exe) {
        const ByteSpan exe_data{**exe};
        for (usize i = 0u; i < kRemoteScoreCount; ++i) {
            const usize row_off = kRemoteScoresTableOffset + i * kRemoteScoreRowBytes;
            if (row_off + kRemoteScoreRowBytes > exe_data.size()) break;
            const u16 file_slot = core::LoadLe<u16>(exe_data.data() + row_off);
            const u32 seq = std::to_integer<u32>(exe_data[row_off + 3u]);
            if (const auto lba = DiscSector(exe_data, file_slot); lba.has_value()) {
                add_music_by_lba(*lba, seq);
            }
        }
        try {
            const auto game_arc = ReadArchive(disc, "bin/etc/game.emi");
            const auto game_bin = FindEntry(game_arc, bof3::assets::formats::kUsaAddresses.game);
            if (game_bin.size() > kRemoteGamePackagesOffset) {
                for (usize i = kRemoteGameEncountersOffset; i + kRemoteScoreRowBytes <= kRemoteGamePackagesOffset;
                     i += kRemoteScoreRowBytes) {
                    const u32 flags = std::to_integer<u32>(game_bin[i]);
                    if ((flags & kRemoteSuppressBattleMusicFlag) != 0u) continue;
                    const u32 slot = std::to_integer<u32>(game_bin[i + 3u]);
                    const usize pkg_off = kRemoteGamePackagesOffset + static_cast<usize>(slot) * 2u;
                    if (pkg_off + 2u > game_bin.size()) continue;
                    const u16 file_slot = core::LoadLe<u16>(game_bin.data() + pkg_off);
                    if (const auto lba = DiscSector(exe_data, file_slot); lba.has_value()) {
                        add_music_by_lba(*lba, 0u);
                        add_music_by_lba(*lba, 1u);
                    }
                }
            }
        } catch (...) {
            // Keep g_BGMTracks scores even if game.emi battle table is unavailable.
        }
    }

    // Index STR streams from the directory table (plus scenario XA channel counts from SLUS_004.22).
    u32 scenario_xa_lba = 0u;
    u32 scenario_xa_channels = 1u;
    if (exe) {
        const ByteSpan exe_data{**exe};
        if (const auto slot = core::ReadLe<u32>(exe_data, kXaStreamSlot0Offset); slot.has_value()) {
            scenario_xa_lba = DiscSector(exe_data, *slot).value_or(0u);
            u32 ch = 0u;
            usize word_idx = 0u;
            while (word_idx + 1u < kXaCueStream0MaxWords) {
                const auto cur = core::ReadLe<u16>(exe_data, kXaCueStream0Offset + word_idx * 2u);
                const auto next = core::ReadLe<u16>(exe_data, kXaCueStream0Offset + (word_idx + 1u) * 2u);
                if (!cur || !next || ((*next & kXaCueOffsetMask) == 0u)) break;
                scenario_xa_channels = std::max(scenario_xa_channels, ch + 1u);
                if ((*cur & kXaCueChannelBoundaryBit) != 0u) {
                    ++ch;
                    word_idx += 2u;
                } else {
                    ++word_idx;
                }
            }
        }
    }

    for (const auto& file : disc.ListFiles(".str")) {
        const bool is_movie = file.path.find("logo/") != Str::npos || file.path.find("capcom") != Str::npos ||
                              file.path.find("movie") != Str::npos;
        if (is_movie) {
            tracks.push_back({file.path, 0u, 1u, TrackKind::Movie});
        } else if (scenario_xa_lba != 0u && file.lba == scenario_xa_lba) {
            for (u32 ch = 0u; ch < scenario_xa_channels; ++ch) {
                tracks.push_back({file.path, 0u, ch, TrackKind::Xa});
            }
        } else {
            tracks.push_back({file.path, 0u, 0u, TrackKind::Xa});
        }
    }

    std::ranges::sort(tracks, [](const Track& a, const Track& b) {
        return std::tie(a.kind, a.path, a.bank, a.index) < std::tie(b.kind, b.path, b.bank, b.index);
    });
    const auto dup = std::ranges::unique(tracks, [](const Track& a, const Track& b) {
        return std::tie(a.kind, a.path, a.bank, a.index) == std::tie(b.kind, b.path, b.bank, b.index);
    });
    tracks.erase(dup.begin(), dup.end());
}

struct MediaCatalog {
    DiscSource disc;
    std::vector<Track> tracks;

    std::vector<Str> Index() {
        if (disc.IsRemote()) {
            // Strict on-demand remote mode: never scan all ~800 EMIs or probe all STR movies at startup,
            // while still indexing all scores, battle music, movies, and scenario XA cues for lazy decode.
            BuildRemoteMediaTracks(disc, tracks);
        } else {
            for (const auto& file : disc.ListFiles(".emi")) IndexArchive(disc, file.path, tracks);
            IndexStreams(disc, tracks);
            std::ranges::sort(tracks, [](const Track& a, const Track& b) {
                return std::tie(a.kind, a.path, a.bank, a.index) < std::tie(b.kind, b.path, b.bank, b.index);
            });
        }
        std::vector<Str> names;
        names.reserve(tracks.size());
        for (const auto& track : tracks) names.push_back(TrackName(track));
        return names;
    }

    AudioClip Decode(const Track& track, std::vector<sim::RenderImage>& frames, f32& fps) const {
        if (track.kind == TrackKind::Music) return RenderMusic(disc, track.path, track.index);
        if (track.kind == TrackKind::Sample) {
            const Bank bank(ReadArchive(disc, track.path), track.bank);
            return RenderEffect(bank.samples.at(track.index));
        }
        return DecodeStream(disc, track, frames, fps);
    }
};

} // namespace

extern "C" bool engine_load_audio(const char* source, std::vector<AudioClip>* clips, Str* error) {
    return LoadCatalog(source, clips, error, SoundBank);
}

extern "C" void* engine_open_media(const char* source, std::vector<Str>* names, Str* error, u32* movie_id) {
    if (!source || !names || !error) return nullptr;
    error->clear();
    try {
        auto catalog = std::make_unique<MediaCatalog>();
        const auto opened = catalog->disc.Open(source);
        if (!opened) throw std::runtime_error(opened.error());
        *names = catalog->Index();
        if (movie_id) {
            const auto& tracks = catalog->tracks;
            const auto path = OpeningMovie(catalog->disc);
            const auto movie = std::ranges::find_if(
                tracks, [&](const Track& track) { return track.kind == TrackKind::Movie && track.path == path; });
            *movie_id = movie == tracks.end() ? 0u : static_cast<u32>(movie - tracks.begin()) + 1u;
        }
        return catalog.release();
    } catch (const std::exception& e) {
        *error = e.what();
        return nullptr;
    }
}

extern "C" void engine_close_media(void* catalog) {
    std::unique_ptr<MediaCatalog> owned{static_cast<MediaCatalog*>(catalog)};
    owned.reset();
}

extern "C" bool engine_select_media(void* catalog, u32 id, AudioClip* clip, std::vector<sim::RenderImage>* frames,
                                    f32* fps, bool* loop, Str* error) {
    if (!catalog || !clip || !frames || !fps || !loop || !error) return false;
    error->clear();
    try {
        const auto& library = *static_cast<const MediaCatalog*>(catalog);
        if (id == 0 || id > library.tracks.size()) throw std::runtime_error("invalid media selection");
        const auto& track = library.tracks[id - 1];
        std::vector<sim::RenderImage> decoded;
        f32 rate = 0;
        *clip = library.Decode(track, decoded, rate);
        *frames = std::move(decoded);
        *fps = rate;
        *loop = track.kind == TrackKind::Music;
        return true;
    } catch (const std::exception& e) {
        *error = e.what();
        return false;
    }
}

struct ResolvedMediaIds {
    std::vector<u32> score_media_ids;
    std::vector<u32> battle_media_ids;
    std::vector<u32> xa_media_ids;
};

namespace {

void ReadEntryRange(io::ByteSource& source, const bof3::assets::formats::EmiEntry& entry, std::vector<byte>& buf) {
    buf.resize(entry.size);
    if (entry.size > 0u && !io::ReadExact(source, entry.offset, buf)) {
        throw std::runtime_error("short EMI entry read");
    }
}

void IndexMusicTracksOnly(const DiscSource& disc, StrView path, std::vector<byte>& sep_buf,
                          std::vector<Track>& tracks) {
    using bof3::assets::formats::kEmiSectorSize;
    using bof3::assets::formats::ParseEmiToc;
    auto file = disc.OpenFile(path);
    if (!file) throw std::runtime_error(file.error());
    const u64 file_size = (*file)->size();
    if (file_size < kEmiSectorSize) throw std::runtime_error("invalid EMI archive: file is shorter than the header");
    std::array<byte, kEmiSectorSize> toc_sector{};
    if (!io::ReadExact(**file, 0u, toc_sector)) throw std::runtime_error("short disc file read: " + Str(path));
    const auto toc = ParseEmiToc(toc_sector, file_size);
    for (const auto& entry : toc.entries) {
        if (entry.file_type != kEmiTypeSep && entry.file_type != kEmiTypeSeq) continue;
        ReadEntryRange(**file, entry, sep_buf);
        if (entry.file_type == kEmiTypeSep) {
            const auto package = bof3::assets::formats::ParseSep(sep_buf);
            for (u32 i = 0u; i < package.sequences.size(); ++i) {
                if (sound::HasNotes(package.sequences[i]))
                    tracks.push_back({Str(path), entry.ram_ptr, i, TrackKind::Music});
            }
        } else if (!sep_buf.empty()) {
            try {
                const auto package = bof3::assets::formats::ParseSep(sep_buf);
                for (u32 i = 0u; i < package.sequences.size(); ++i) {
                    if (sound::HasNotes(package.sequences[i]))
                        tracks.push_back({Str(path), entry.ram_ptr, i, TrackKind::Music});
                }
            } catch (...) {
                // Skip non-SEP type-9 entries cleanly while preserving MediaCatalog track IDs.
            }
        }
    }
}

u32 FindMediaTrackId(Span<const Str> names, StrView target) noexcept {
    const auto it = std::ranges::find(names, target);
    return it == names.end() ? 0u : static_cast<u32>(it - names.begin()) + 1u;
}

// Resolves canonical scenario XA cue IDs (0..10 in g_SndXACueStream0) to their 1-based MediaCatalog track IDs
// by reading g_SndXAStreamSlots[0] and the high-bit channel-boundary cue table directly from the mounted disc.
void ResolveScenarioXaCueIds(const DiscSource& disc, Span<const Str> names, std::vector<u32>& out_xa_ids) {
    const auto exe = disc.ReadFileShared("slus_004.22");
    if (!exe) return;
    const ByteSpan data{**exe};
    const auto slot = core::ReadLe<u32>(data, kXaStreamSlot0Offset);
    if (!slot) return;
    const auto lba = DiscSector(data, *slot);
    if (!lba || *lba == 0u) return;

    Str stem{};
    for (const auto& file : disc.ListFiles(".str")) {
        if (file.lba == *lba) {
            stem = std::filesystem::path(file.path).stem().string();
            break;
        }
    }
    if (stem.empty()) return;

    std::vector<u32> cue_ids{};
    u32 channel = 0u;
    usize word_idx = 0u;
    while (word_idx + 1u < kXaCueStream0MaxWords) {
        const auto cur = core::ReadLe<u16>(data, kXaCueStream0Offset + word_idx * 2u);
        const auto next = core::ReadLe<u16>(data, kXaCueStream0Offset + (word_idx + 1u) * 2u);
        if (!cur || !next) break;
        const u16 end_val = static_cast<u16>(*next & kXaCueOffsetMask);
        if (end_val == 0u) break;
        const Str label = "XA  " + stem + " / " + std::to_string(channel);
        cue_ids.push_back(FindMediaTrackId(names, label));
        if ((*cur & kXaCueChannelBoundaryBit) != 0u) {
            ++channel;
            word_idx += 2u;
        } else {
            ++word_idx;
        }
    }
    if (!cue_ids.empty()) out_xa_ids = std::move(cue_ids);
}

} // namespace

// Resolves 1-based MediaCatalog track IDs matching scores, battle packages (slot 0), and scenario XA cues.
// Music and XA sort strictly ahead of Movie and Sample in MediaCatalog, so skipping VAB sample bodies preserves IDs.
ResolvedMediaIds ResolveMediaCatalogIds(const DiscSource& disc, Span<const Str> scores,
                                        Span<const Str> battle_packages) {
    std::vector<Track> tracks;
    if (disc.IsRemote()) {
        BuildRemoteMediaTracks(disc, tracks);
    } else {
        std::vector<byte> sep_buf;
        for (const auto& file : disc.ListFiles(".emi")) IndexMusicTracksOnly(disc, file.path, sep_buf, tracks);
        IndexStreams(disc, tracks);
        std::ranges::sort(tracks, [](const Track& a, const Track& b) {
            return std::tie(a.kind, a.path, a.bank, a.index) < std::tie(b.kind, b.path, b.bank, b.index);
        });
    }
    std::vector<Str> names;
    names.reserve(tracks.size());
    ResolvedMediaIds out{};
    std::vector<u32> raw_xa_ids{};
    for (usize i = 0u; i < tracks.size(); ++i) {
        names.push_back(TrackName(tracks[i]));
        if (tracks[i].kind == TrackKind::Xa) raw_xa_ids.push_back(static_cast<u32>(i) + 1u);
    }
    ResolveScenarioXaCueIds(disc, names, out.xa_media_ids);
    if (out.xa_media_ids.empty()) out.xa_media_ids = std::move(raw_xa_ids);
    out.score_media_ids.reserve(scores.size());
    for (const Str& score : scores) out.score_media_ids.push_back(FindMediaTrackId(names, score));
    out.battle_media_ids.reserve(battle_packages.size());
    for (const Str& pkg : battle_packages) {
        out.battle_media_ids.push_back(pkg.empty() ? 0u : FindMediaTrackId(names, ScoreName(pkg, 0u)));
    }
    return out;
}

} // namespace bof3::assets::import
